#ifndef SFALL_FILESYSTEM_H
#define SFALL_FILESYSTEM_H

#include "db.h"

namespace fallout {

// sfall's FileSystem: files scripts make in memory (fs_create, fs_copy) and
// edit, which the game reads in place of the file at the same path.
int sfallFileSystemCreate(const char* path, int size);
int sfallFileSystemCopy(const char* path, const char* source);
int sfallFileSystemFind(const char* path);
void sfallFileSystemWriteByte(int id, int value);
void sfallFileSystemWriteShort(int id, int value);
void sfallFileSystemWriteInt(int id, int value);
void sfallFileSystemWriteString(int id, const char* string);
void sfallFileSystemWriteBString(int id, const char* string);
int sfallFileSystemReadByte(int id);
int sfallFileSystemReadShort(int id);
int sfallFileSystemReadInt(int id);
void sfallFileSystemDelete(int id);
int sfallFileSystemSize(int id);
int sfallFileSystemPos(int id);
void sfallFileSystemSeek(int id, int pos);
void sfallFileSystemResize(int id, int size);
void sfallFileSystemReset();

// A stream over the script file at [path], or nullptr when there is none or
// the game is not to read script files.
File* sfallFileSystemOpen(const char* path);

// The files a script marked with fs_resize(id, -1), kept in a save as
// sfall's sfallfs.sav.
bool sfallFileSystemHasSaveData();
bool sfallFileSystemSave(File* stream);
bool sfallFileSystemLoad(File* stream);

} // namespace fallout

#endif // SFALL_FILESYSTEM_H
