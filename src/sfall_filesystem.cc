#include "sfall_filesystem.h"

#include <string.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "art.h"
#include "content_config.h"
#include "debug.h"
#include "xfile.h"

namespace fallout {

// sfall: MAX_FILE_SIZE, the limit of fs_create and fs_resize.
static constexpr int kMaxFileSize = 0xA00000;

// sfall keeps the name in a char[128] and a longer one overran it; such a
// path is refused here.
static constexpr size_t kNameSize = 128;

typedef struct SfallFile {
    // nullptr is a free id (sfall: data == 0), reused by the next fs_create
    // or fs_copy.
    std::shared_ptr<std::vector<unsigned char>> data;
    std::string name;
    std::string normalizedName;
    // The position of fs_read_*, fs_write_* and fs_seek. The game's own
    // reads have a position of their own in each stream.
    size_t position;
    // Set by fs_resize(id, -1): saved with the game.
    bool persistent;
} SfallFile;

// Ids are indexes, as in sfall.
static std::vector<SfallFile> gSfallFiles;

static std::string normalizePath(const char* path)
{
    std::string normalized = path != nullptr ? path : "";
    for (char& ch : normalized) {
        if (ch == '/') {
            ch = '\\';
        } else if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return normalized;
}

// The sound effects list takes every file's size once at startup, so a
// script file there would be read with the size of the file it covers.
static bool isSoundEffectsPath(const std::string& normalizedPath)
{
    return normalizedPath.rfind("sound\\sfx\\", 0) == 0;
}

static SfallFile* fileForId(int id)
{
    if (id < 0 || id >= static_cast<int>(gSfallFiles.size()) || gSfallFiles[id].data == nullptr) {
        return nullptr;
    }
    return &gSfallFiles[id];
}

static int addFile(const char* path, std::vector<unsigned char>&& data, bool persistent)
{
    size_t index = 0;
    while (index < gSfallFiles.size() && gSfallFiles[index].data != nullptr) {
        index++;
    }
    if (index == gSfallFiles.size()) {
        gSfallFiles.emplace_back();
    }

    SfallFile& file = gSfallFiles[index];
    file.data = std::make_shared<std::vector<unsigned char>>(std::move(data));
    file.name = path;
    file.normalizedName = normalizePath(path);
    file.position = 0;
    file.persistent = persistent;

    artCacheFlush();

    return static_cast<int>(index);
}

// Writes [count] bytes, highest first, or nothing when they do not all fit
// before the end (sfall's FSwrite_short and FSwrite_int).
static void writeBigEndian(int id, unsigned int value, int count)
{
    SfallFile* file = fileForId(id);
    if (file == nullptr || file->position + count > file->data->size()) {
        return;
    }

    for (int index = count - 1; index >= 0; index--) {
        (*file->data)[file->position++] = static_cast<unsigned char>(value >> (index * 8));
    }
}

static bool readBigEndian(int id, int count, unsigned int* valuePtr)
{
    SfallFile* file = fileForId(id);
    if (file == nullptr || file->position + count > file->data->size()) {
        return false;
    }

    unsigned int value = 0;
    for (int index = 0; index < count; index++) {
        value = (value << 8) | (*file->data)[file->position++];
    }
    *valuePtr = value;
    return true;
}

static void writeBytes(int id, const char* string, size_t length)
{
    SfallFile* file = fileForId(id);
    if (file == nullptr || file->position + length > file->data->size()) {
        return;
    }

    memcpy(file->data->data() + file->position, string, length);
    file->position += length;
}

// The file has uninitialised contents in sfall; zeros here.
int sfallFileSystemCreate(const char* path, int size)
{
    if (path == nullptr || strlen(path) >= kNameSize || size < 0 || size > kMaxFileSize) {
        return -1;
    }

    // A reused id took on the deleted file's save mark in sfall; a new file
    // is never marked.
    return addFile(path, std::vector<unsigned char>(size), false);
}

// An existing file of that name is returned as it is, even when [source]
// differs. Scripts use the -1 for a missing [source] to test whether a file
// exists, and leave the copy behind.
int sfallFileSystemCopy(const char* path, const char* source)
{
    if (path == nullptr || source == nullptr || strlen(path) >= kNameSize) {
        return -1;
    }

    int existing = sfallFileSystemFind(path);
    if (existing != -1) {
        return existing;
    }

    int size;
    if (dbGetFileSize(source, &size) != 0 || size < 0) {
        return -1;
    }

    std::vector<unsigned char> data(size);
    if (size != 0 && dbGetFileContents(source, data.data()) != 0) {
        return -1;
    }

    return addFile(path, std::move(data), false);
}

int sfallFileSystemFind(const char* path)
{
    if (path == nullptr || path[0] == '\0') {
        return -1;
    }

    std::string normalized = normalizePath(path);
    for (size_t index = 0; index < gSfallFiles.size(); index++) {
        if (gSfallFiles[index].data != nullptr && gSfallFiles[index].normalizedName == normalized) {
            return static_cast<int>(index);
        }
    }

    return -1;
}

void sfallFileSystemWriteByte(int id, int value)
{
    writeBigEndian(id, static_cast<unsigned int>(value), 1);
}

void sfallFileSystemWriteShort(int id, int value)
{
    writeBigEndian(id, static_cast<unsigned int>(value), 2);
}

void sfallFileSystemWriteInt(int id, int value)
{
    writeBigEndian(id, static_cast<unsigned int>(value), 4);
}

// With its terminating zero.
void sfallFileSystemWriteString(int id, const char* string)
{
    writeBytes(id, string, strlen(string) + 1);
}

void sfallFileSystemWriteBString(int id, const char* string)
{
    writeBytes(id, string, strlen(string));
}

// 0 for a bad id or at the end, as in sfall: a 0 read cannot be told from
// one past the end.
int sfallFileSystemReadByte(int id)
{
    unsigned int value;
    return readBigEndian(id, 1, &value) ? static_cast<int>(value) : 0;
}

int sfallFileSystemReadShort(int id)
{
    unsigned int value;
    return readBigEndian(id, 2, &value) ? static_cast<int>(static_cast<short>(value)) : 0;
}

int sfallFileSystemReadInt(int id)
{
    unsigned int value;
    return readBigEndian(id, 4, &value) ? static_cast<int>(value) : 0;
}

void sfallFileSystemDelete(int id)
{
    SfallFile* file = fileForId(id);
    if (file == nullptr) {
        return;
    }

    file->data.reset();
    file->name.clear();
    file->normalizedName.clear();
    file->position = 0;
    file->persistent = false;

    artCacheFlush();
}

int sfallFileSystemSize(int id)
{
    SfallFile* file = fileForId(id);
    return file != nullptr ? static_cast<int>(file->data->size()) : 0;
}

int sfallFileSystemPos(int id)
{
    SfallFile* file = fileForId(id);
    return file != nullptr ? static_cast<int>(file->position) : 0;
}

// The end itself is a valid position; past it the call does nothing.
void sfallFileSystemSeek(int id, int pos)
{
    SfallFile* file = fileForId(id);
    if (file == nullptr || pos < 0 || static_cast<size_t>(pos) > file->data->size()) {
        return;
    }

    file->position = pos;
}

// -1 marks the file to be saved with the game and leaves it as it is. Any
// other size keeps the contents up to it, zero-fills the rest (uninitialised
// in sfall) and moves the position to the start.
void sfallFileSystemResize(int id, int size)
{
    SfallFile* file = fileForId(id);
    if (file == nullptr) {
        return;
    }

    if (size == -1) {
        file->persistent = true;
        return;
    }

    if (size < 0 || size > kMaxFileSize) {
        return;
    }

    file->data->resize(size);
    file->position = 0;

    artCacheFlush();
}

// sfall: FileSystemReset on a new game, a load and the return to the main
// menu.
void sfallFileSystemReset()
{
    if (gSfallFiles.empty()) {
        return;
    }

    gSfallFiles.clear();
    artCacheFlush();
}

File* sfallFileSystemOpen(const char* path)
{
    if (gSfallFiles.empty() || path == nullptr) {
        return nullptr;
    }

    // sfall: UseFileSystemOverride. Without it the files are the scripts'
    // own and the game never sees them.
    bool overrideFiles;
    configGetBool(&gContentConfig, CONTENT_CONFIG_MISC_SECTION, "file_system_override", &overrideFiles, true);
    if (!overrideFiles) {
        return nullptr;
    }

    std::string normalized = normalizePath(path);
    if (isSoundEffectsPath(normalized)) {
        return nullptr;
    }

    int id = sfallFileSystemFind(path);
    if (id == -1) {
        return nullptr;
    }

    return xfileOpenMemory(gSfallFiles[id].data);
}

bool sfallFileSystemHasSaveData()
{
    for (const SfallFile& file : gSfallFiles) {
        if (file.data != nullptr && file.persistent) {
            return true;
        }
    }
    return false;
}

static bool writeUInt32(File* stream, unsigned int value)
{
    unsigned char bytes[4] = {
        static_cast<unsigned char>(value),
        static_cast<unsigned char>(value >> 8),
        static_cast<unsigned char>(value >> 16),
        static_cast<unsigned char>(value >> 24),
    };
    return fileWrite(bytes, 1, sizeof(bytes), stream) == sizeof(bytes);
}

static bool readUInt32(File* stream, unsigned int* valuePtr)
{
    unsigned char bytes[4];
    if (fileRead(bytes, 1, sizeof(bytes), stream) != sizeof(bytes)) {
        return false;
    }
    *valuePtr = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (static_cast<unsigned int>(bytes[3]) << 24);
    return true;
}

// sfall's layout (little-endian): the count, then per file its size, its
// name in 128 bytes, its position and its contents.
bool sfallFileSystemSave(File* stream)
{
    unsigned int count = 0;
    for (const SfallFile& file : gSfallFiles) {
        if (file.data != nullptr && file.persistent) {
            count++;
        }
    }

    if (!writeUInt32(stream, count)) {
        return false;
    }

    for (const SfallFile& file : gSfallFiles) {
        if (file.data == nullptr || !file.persistent) {
            continue;
        }

        char name[kNameSize] = { 0 };
        memcpy(name, file.name.c_str(), std::min(file.name.size(), kNameSize - 1));

        if (!writeUInt32(stream, static_cast<unsigned int>(file.data->size()))
            || fileWrite(name, 1, sizeof(name), stream) != sizeof(name)
            || !writeUInt32(stream, static_cast<unsigned int>(file.position))
            || (!file.data->empty() && fileWrite(file.data->data(), 1, file.data->size(), stream) != file.data->size())) {
            return false;
        }
    }

    return true;
}

// The saved files come after the ones scripts have made since the reset, all
// marked to be saved again. A damaged entry (sfall read it regardless) ends
// the reading; the files read before it stay.
bool sfallFileSystemLoad(File* stream)
{
    unsigned int count;
    if (!readUInt32(stream, &count)) {
        return true;
    }

    // The sizes come from the file; a size no script could have made, or more
    // than is left in the file, is damage.
    long fileSize = fileGetSize(stream);
    for (unsigned int index = 0; index < count; index++) {
        unsigned int size;
        char name[kNameSize];
        unsigned int position;
        if (!readUInt32(stream, &size)
            || fileRead(name, 1, sizeof(name), stream) != sizeof(name)
            || !readUInt32(stream, &position)
            || size > static_cast<unsigned int>(kMaxFileSize)
            || fileSize < fileTell(stream)
            || size > static_cast<unsigned long>(fileSize - fileTell(stream))) {
            debugPrint("sfallfs.sav: file %u of %u is damaged\n", index + 1, count);
            return false;
        }
        name[kNameSize - 1] = '\0';

        std::vector<unsigned char> data(size);
        if (size != 0 && fileRead(data.data(), 1, size, stream) != size) {
            debugPrint("sfallfs.sav: file %u of %u is damaged\n", index + 1, count);
            return false;
        }

        // Ids are given out as in sfall: appended, never in a free slot.
        gSfallFiles.emplace_back();
        SfallFile& file = gSfallFiles.back();
        file.data = std::make_shared<std::vector<unsigned char>>(std::move(data));
        file.name = name;
        file.normalizedName = normalizePath(name);
        file.position = std::min(static_cast<size_t>(position), file.data->size());
        file.persistent = true;
    }

    artCacheFlush();

    return true;
}

} // namespace fallout
