#include "sfall_memory.h"

#include <cstddef>
#include <cstring>
#include <vector>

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

bool sfallMemoryIsMapped(unsigned int address, int size)
{
    return resolve(address, size) != nullptr;
}

bool sfallMemoryRead(unsigned int address, int size, int* valuePtr)
{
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
