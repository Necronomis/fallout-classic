#include "sfall_ext.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "db.h"
#include "debug.h"
#include "file_find.h"
#include "item.h"
#include "platform_compat.h"
#include "scripts.h"
#include "sfall_config.h"
#include "sfall_arrays.h"
#include "sfall_global_vars.h"

namespace fallout {

static bool sfallLoadMod(const char* modsPath, const std::string& mod)
{
    char path[COMPAT_MAX_PATH];
    compat_makepath(path, nullptr, modsPath, mod.c_str(), nullptr);

    if (compat_access(path, 0) != 0) {
        debugPrint("Skipping invalid mod entry %s\n", path);
        return false;
    }

    debugPrint("Loading mod %s\n", path);
    if (dbOpen(path, nullptr) == -1) {
        debugPrint("Error opening mod %s\n", path);
        return false;
    }

    return true;
}

// The .dat files and folders of the mods folder (sfall loads folders named
// *.dat too), sorted.
static std::vector<std::string> sfallFindMods(const char* modsPath)
{
    std::vector<std::string> mods;
    char pattern[COMPAT_MAX_PATH];
    compat_makepath(pattern, nullptr, modsPath, "*.dat", nullptr);
    compat_windows_path_to_native(pattern);
    DirectoryFileFindData findData;
    if (fileFindFirst(pattern, &findData)) {
        do {
            std::string name = fileFindGetName(&findData);
            // A longer extension the pattern lets through (Windows
            // matches "*.dat" with short names of "*.data").
            size_t dot = name.find_last_of('.');
            if (dot != std::string::npos && name.length() - dot <= 4) {
                mods.push_back(name);
            }
        } while (fileFindNext(&findData));
        findFindClose(&findData);
    }
    std::sort(mods.begin(), mods.end());
    return mods;
}

static std::string sfallTrim(const std::string& text)
{
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

// SFALL: sfall 5 keeps the mods in mods_order.ini, one "name=1" or "name=0"
// per line: the mods set to 1 are loaded from top to bottom, so a lower one
// wins over an upper one, and the ones set to 0 are left out. With
// AutoloadingMods (on unless ddraw.ini says 0) the mods of the folder the file
// does not name are loaded as well; here they go under the named ones.
static bool sfallLoadModsFromIni(const char* modsPath)
{
    char loadOrderFilepath[COMPAT_MAX_PATH];
    compat_makepath(loadOrderFilepath, nullptr, modsPath, "mods_order.ini", nullptr);

    File* stream = fileOpen(loadOrderFilepath, "r");
    if (stream == nullptr) {
        return false;
    }

    std::vector<std::pair<std::string, bool>> entries;
    char line[COMPAT_MAX_PATH];
    while (fileReadString(line, COMPAT_MAX_PATH, stream)) {
        std::string entry = sfallTrim(line);
        if (entry.empty() || entry[0] == ';' || entry[0] == '#' || entry[0] == '[') {
            continue;
        }

        size_t separator = entry.find('=');
        std::string name = sfallTrim(entry.substr(0, separator));
        bool enabled = separator == std::string::npos || atoi(entry.c_str() + separator + 1) != 0;
        if (!name.empty()) {
            entries.emplace_back(name, enabled);
        }
    }
    fileClose(stream);

    int numMods = 0;

    bool autoload = true;
    configGetBool(&gSfallConfig, "ExtraPatches", "AutoloadingMods", &autoload);
    if (autoload) {
        for (const std::string& mod : sfallFindMods(modsPath)) {
            bool named = std::any_of(entries.begin(), entries.end(), [&](const std::pair<std::string, bool>& entry) {
                return compat_stricmp(entry.first.c_str(), mod.c_str()) == 0;
            });
            if (!named && sfallLoadMod(modsPath, mod)) {
                numMods++;
            }
        }
    }

    for (const auto& entry : entries) {
        if (entry.second && sfallLoadMod(modsPath, entry.first)) {
            numMods++;
        }
    }

    debugPrint("Loaded %d mods from %s\n", numMods, loadOrderFilepath);
    return true;
}

/**
 * Load mods from the mod directory
 */
void sfallLoadMods()
{
    // SFALL: additional mods from the mods directory / mods_order.txt
    const char* modsPath = "mods";
    const char* loadOrderFilename = "mods_order.txt";

    char loadOrderFilepath[COMPAT_MAX_PATH];
    compat_makepath(loadOrderFilepath, nullptr, modsPath, loadOrderFilename, nullptr);

    // If the mods folder does not exist, create it.
    compat_mkdir(modsPath);

    if (sfallLoadModsFromIni(modsPath)) {
        return;
    }

    // If load order file does not exist, initialize it automatically with mods already in the mods folder.
    if (compat_access(loadOrderFilepath, 0) != 0) {
        debugPrint("Generating Mods Order file based on the contents of Mods folder: %s\n", loadOrderFilepath);

        File* stream = fileOpen(loadOrderFilepath, "wt");
        if (stream != nullptr) {
            for (const std::string& mod : sfallFindMods(modsPath)) {
                fileWriteString(mod.c_str(), stream);
                fileWriteString("\n", stream);
            }
            fileClose(stream);
        }
    }

    // Add mods from load order file.
    File* stream = fileOpen(loadOrderFilepath, "r");
    if (stream != nullptr) {
        int numMods = 0;
        char mod[COMPAT_MAX_PATH];
        while (fileReadString(mod, COMPAT_MAX_PATH, stream)) {
            std::string modPath { mod };

            if (modPath.find_first_of(";#") != std::string::npos)
                continue; // skip comments

            modPath = sfallTrim(modPath);

            if (modPath.empty())
                continue; // skip empty lines

            if (sfallLoadMod(modsPath, modPath)) {
                numMods++;
            }
        }
        fileClose(stream);
        debugPrint("Loaded %d mods from %s\n", numMods, loadOrderFilepath);
    } else {
        debugPrint("Error opening %s for read\n", loadOrderFilepath);
    }
}

// SFALL: sfall writes the drug pids with raw 4-byte writes, so they are
// little-endian (unlike `fileWriteInt32`).
static bool sfallWriteInt32LE(File* stream, int32_t value)
{
    uint32_t bits = static_cast<uint32_t>(value);
    unsigned char bytes[4] = {
        static_cast<unsigned char>(bits & 0xFF),
        static_cast<unsigned char>((bits >> 8) & 0xFF),
        static_cast<unsigned char>((bits >> 16) & 0xFF),
        static_cast<unsigned char>((bits >> 24) & 0xFF),
    };
    return fileWrite(bytes, sizeof(bytes), 1, stream) == 1;
}

static bool sfallReadInt32LE(File* stream, int32_t* valuePtr)
{
    unsigned char bytes[4];
    if (fileRead(bytes, sizeof(bytes), 1, stream) != 1) {
        return false;
    }

    *valuePtr = static_cast<int32_t>(static_cast<uint32_t>(bytes[0])
        | (static_cast<uint32_t>(bytes[1]) << 8)
        | (static_cast<uint32_t>(bytes[2]) << 16)
        | (static_cast<uint32_t>(bytes[3]) << 24));
    return true;
}

// Binary layout of sfallgv.sav (must match sfall's SaveGame2 / LoadGame_Before order):
//   global vars | nextObjectId(4) | addedYears(4) | fakeTraitsCount(4) |
//   fakePerksCount(4) | fakeSelectablePerksCount(4) | arrays | drugPidsCount(4)
//
// Sections that CE doesn't implement are written/read as zero.

bool sfallSaveGameData(File* stream)
{
    if (!sfall_gl_vars_save(stream)) {
        debugPrint("LOADSAVE (SFALL): ** Error saving global vars **\n");
        return false;
    }

    if (fileWriteInt32(stream, scriptsGetUniqueObjectIdCounter()) == -1) {
        debugPrint("LOADSAVE (SFALL): ** Error saving next object id **\n");
        return false;
    }

    if (!sfallWriteInt32LE(stream, gameTimeGetAddedYears())) {
        debugPrint("LOADSAVE (SFALL): ** Error saving added years **\n");
        return false;
    }

    // Write zeros for CE-unimplemented fields: fakeTraitsCount,
    // fakePerksCount, fakeSelectablePerksCount
    int32_t zero = 0;
    for (int32_t i = 0; i < 3; i++) {
        if (fileWrite(&zero, sizeof(zero), 1, stream) != 1) {
            debugPrint("LOADSAVE (SFALL): ** Error saving stub fields **\n");
            return false;
        }
    }

    if (!sfallArraysSave(stream)) {
        debugPrint("LOADSAVE (SFALL): ** Error saving arrays **\n");
        return false;
    }

    // SFALL: The drug pids of the drug effect events (see
    // `drugEffectEventsRestorePids`).
    std::vector<int> drugPids = drugEffectEventsGetPids();
    if (!sfallWriteInt32LE(stream, static_cast<int32_t>(drugPids.size()))) {
        debugPrint("LOADSAVE (SFALL): ** Error saving drug pids **\n");
        return false;
    }

    for (int drugPid : drugPids) {
        if (!sfallWriteInt32LE(stream, drugPid)) {
            debugPrint("LOADSAVE (SFALL): ** Error saving drug pids **\n");
            return false;
        }
    }

    return true;
}

bool sfallLoadGameData(File* stream)
{
    gameTimeSetAddedYears(0);

    if (!sfall_gl_vars_load(stream)) {
        debugPrint("LOADSAVE (SFALL): ** Error loading global vars **\n");
        return false;
    }

    int32_t nextObjectId;
    if (fileReadInt32(stream, &nextObjectId) == -1) {
        scriptsRestoreUniqueObjectIdCounter(OBJECT_ID_UNIQUE_START);
        return true; // old save, stop gracefully
    }

    int32_t addedYears = 0;
    if (fileRead(&addedYears, sizeof(addedYears), 1, stream) != 1) {
        scriptsRestoreUniqueObjectIdCounter(nextObjectId);
        return true; // old save, stop gracefully
    }
    gameTimeSetAddedYears(addedYears);

    // Skip sections CE doesn't implement: fakeTraitsCount,
    // fakePerksCount, fakeSelectablePerksCount
    int32_t ignored;
    for (int32_t i = 0; i < 3; i++) {
        if (fileRead(&ignored, sizeof(ignored), 1, stream) != 1) {
            scriptsRestoreUniqueObjectIdCounter(nextObjectId);
            return true; // old save, stop gracefully
        }
    }

    if (!sfallArraysLoad(stream)) {
        // Corrupted save.
        debugPrint("LOADSAVE (SFALL): ** Error loading arrays **\n");
        return false;
    }

    scriptsRestoreUniqueObjectIdCounter(nextObjectId);

    // SFALL: The drug pids of the drug effect events (see
    // `drugEffectEventsRestorePids`). Older saves don't have them. A list
    // cut short is dropped as a whole: the pids are matched to the events by
    // their order.
    int32_t drugPidsCount;
    if (sfallReadInt32LE(stream, &drugPidsCount) && drugPidsCount > 0) {
        std::vector<int> drugPids;
        for (int32_t i = 0; i < drugPidsCount; i++) {
            int32_t drugPid;
            if (!sfallReadInt32LE(stream, &drugPid)) {
                debugPrint("LOADSAVE (SFALL): ** Drug pids cut short (%d of %d), ignored **\n", i, drugPidsCount);
                drugPids.clear();
                break;
            }
            drugPids.push_back(drugPid);
        }
        drugEffectEventsSetLoadedPids(drugPids);
    }

    return true;
}

} // namespace fallout
