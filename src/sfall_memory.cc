#include "sfall_memory.h"

#include <cstddef>
#include <cstring>
#include <vector>

#include "combat_ai.h"
#include "inventory.h"
#include "proto.h"

namespace fallout {

namespace {

    struct Region {
        unsigned int address;
        size_t size;
        unsigned char* data;
    };

    const std::vector<Region>& regions()
    {
        static const std::vector<Region> table = [] {
            std::vector<Region> out;

            // 0x51C370 pc_proto. Resurrection's perks add skill points by
            // writing pc_proto.d.stat_points (0x51C4AC + 4 * skill).
            size_t dudeProtoSize;
            void* dudeProto = protoGetDudeProtoMemory(&dudeProtoSize);
            out.push_back({ 0x51C370, dudeProtoSize, static_cast<unsigned char*>(dudeProto) });

            return out;
        }();
        return table;
    }

    // Writes into the original code. Scripts patch the exe to switch a
    // behaviour off; each known patch is that switch here.
    struct CodePatch {
        unsigned int address;
        int size;
        unsigned int value;
        void (*apply)();
    };

    const CodePatch kCodePatches[] = {
        // Sonora's gl_partyai: four NOPs over the store at the end of
        // ai_set_disposition_ (0x428354), "disable disposition switching".
        { 0x428389, 4, 0x90909090, [] { aiSetDispositionSwitchingEnabled(false); } },
    };

    // Instruction bytes scripts rewrite, kept as the bytes the original has
    // there so a script that saves and restores them gets back what it read.
    unsigned short gQuickSaveSoundCode = 0x74B8; // mov eax, "ib1p1xx1" (EB 08 jumps over the call)
    unsigned char gDrugHitPointsAnimate = 1;
    unsigned int gEggSkipFlags = 0xFC000;
    int gFireDeathWeaponPid = 159; // cmp dword [ebx + 0x64], 159

    // Single variables that are not plain memory here.
    struct Variable {
        unsigned int address;
        int (*get)();
        void (*set)(int);
        int size = 4;
    };

    const Variable kVariables[] = {
        { 0x443B0D, [] { return static_cast<int>(gQuickSaveSoundCode); }, [](int value) { gQuickSaveSoundCode = static_cast<unsigned short>(value); }, 2 },
        { 0x479D39, [] { return static_cast<int>(gDrugHitPointsAnimate); }, [](int value) { gDrugHitPointsAnimate = static_cast<unsigned char>(value); }, 1 },
        { 0x48F404, [] { return static_cast<int>(gEggSkipFlags & 0xFFFF); }, [](int value) { gEggSkipFlags = (gEggSkipFlags & ~0xFFFFu) | (static_cast<unsigned int>(value) & 0xFFFF); }, 2 },
        { 0x410646, [] { return gFireDeathWeaponPid; }, [](int value) { gFireDeathWeaponPid = value; } },
        // The inventory screen, for Nevada's inventory filter.
        { 0x59E96C, inventoryGetCurrentStack, nullptr }, // curr_stack
        { 0x59E948, inventoryGetTargetCurrentStack, nullptr }, // target_curr_stack
        { 0x59E95C, inventoryGetDudeFid, inventorySetDudeFid }, // i_fid
        { 0x5190F8, inventoryGetDudeRotation, [](int value) {
             if (rotationIsValid(value)) {
                 inventorySetDudeRotation(value);
             }
         } }, // curr_rot
    };

    unsigned char* resolve(unsigned int address, int size)
    {
        if (size != 1 && size != 2 && size != 4) {
            return nullptr;
        }

        for (const Region& region : regions()) {
            if (address >= region.address && address - region.address + size <= region.size) {
                return region.data + (address - region.address);
            }
        }

        return nullptr;
    }

} // namespace

bool sfallMemoryQuickSaveSound()
{
    return gQuickSaveSoundCode == 0x74B8;
}

bool sfallMemoryDrugHitPointsAnimate()
{
    return gDrugHitPointsAnimate != 0;
}

unsigned int sfallMemoryEggSkipFlags()
{
    return gEggSkipFlags;
}

int sfallMemoryFireDeathWeaponPid()
{
    return gFireDeathWeaponPid;
}

bool sfallMemoryIsMapped(unsigned int address, int size)
{
    return resolve(address, size) != nullptr;
}

bool sfallMemoryRead(unsigned int address, int size, int* valuePtr)
{
    for (const Variable& variable : kVariables) {
        if (variable.address == address && variable.size == size) {
            *valuePtr = variable.get();
            return true;
        }
    }

    unsigned char* data = resolve(address, size);
    if (data == nullptr) {
        return false;
    }

    unsigned int value = 0;
    for (int index = 0; index < size; index++) {
        value |= static_cast<unsigned int>(data[index]) << (8 * index);
    }

    *valuePtr = static_cast<int>(value);
    return true;
}

bool sfallMemoryWrite(unsigned int address, int size, int value)
{
    for (const CodePatch& patch : kCodePatches) {
        if (patch.address == address && patch.size == size && patch.value == static_cast<unsigned int>(value)) {
            patch.apply();
            return true;
        }
    }

    for (const Variable& variable : kVariables) {
        if (variable.address == address && variable.size == size && variable.set != nullptr) {
            variable.set(value);
            return true;
        }
    }

    unsigned char* data = resolve(address, size);
    if (data == nullptr) {
        return false;
    }

    for (int index = 0; index < size; index++) {
        data[index] = static_cast<unsigned char>(static_cast<unsigned int>(value) >> (8 * index));
    }

    return true;
}

} // namespace fallout
