#ifndef FALLOUT_SFALL_MEMORY_H_
#define FALLOUT_SFALL_MEMORY_H_

namespace fallout {

// Scripts written for sfall read and write the original fallout2.exe (1.02d US)
// directly, by address. The address space is gone, the data is not: every
// address a supported game uses is mapped here to the variable that took its
// place, so read_int/write_int keep their meaning.

// Reads |size| bytes (1, 2 or 4, little-endian) at an original address.
// Returns false when nothing is mapped there.
bool sfallMemoryRead(unsigned int address, int size, int* valuePtr);

// Writes |size| bytes at an original address. Returns false when nothing is
// mapped there.
bool sfallMemoryWrite(unsigned int address, int size, int value);

// Whether |size| bytes at |address| are mapped.
bool sfallMemoryIsMapped(unsigned int address, int size);

} // namespace fallout

#endif /* FALLOUT_SFALL_MEMORY_H_ */
