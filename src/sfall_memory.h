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

// Pieces of original code that scripts rewrite while the game runs. Each is
// a value the engine reads where that code used to be.

// 0x443B0D in game_handle_input_: the button sound of the quick save key.
// Nevada's autosave jumps over it (writes EB 08) and puts it back.
bool sfallMemoryQuickSaveSound();

// 0x479D39 in perform_drug_effect_: the argument of intface_update_hit_points_,
// whether the hit point counter rolls to its new value.
bool sfallMemoryDrugHitPointsAnimate();

// 0x48F404 in obj_render_object_: the object flags that keep scenery and walls
// out of the see-through circle around the player (0xFC000, the transparency
// flags). Nevada's highlighting changes the low half while it is on.
unsigned int sfallMemoryEggSkipFlags();

// 0x410646 in pick_death_: the item whose kills burn like a fire weapon's, the
// Molotov cocktail (pid 159). Olympus uses that pid for another item and
// writes -1 here.
int sfallMemoryFireDeathWeaponPid();

// Whether |size| bytes at |address| are mapped.
bool sfallMemoryIsMapped(unsigned int address, int size);

} // namespace fallout

#endif /* FALLOUT_SFALL_MEMORY_H_ */
