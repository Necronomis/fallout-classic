#ifndef FALLOUT_SFALL_HERO_APPEARANCE_H_
#define FALLOUT_SFALL_HERO_APPEARANCE_H_

#include "db.h"

namespace fallout {

// SFALL: EnableHeroAppearanceMod (HeroAppearance.cpp). The player's art comes
// from a set picked by race and style: `Appearance\h<M|F>R<race>S<style>`, a
// folder, a .dat file or both.

// The delay between turns of the figure, same as in the inventory (0x47066B).
constexpr unsigned int kHeroAppearanceRotationDelay = 166;

void heroAppearanceInit();
bool heroAppearanceIsEnabled();

// True when scripts are to see the player's fid as a fid of the regular
// critter list (EnableHeroAppearanceMod=1, not 2).
bool heroAppearanceHidesFid();

// Whether there are any sets for a second race or a second style.
bool heroAppearanceHasRaces();
bool heroAppearanceHasStyles();

int heroAppearanceGetRace();
int heroAppearanceGetStyle();
void heroAppearanceSetCurrent(int race, int style);

// Mounts the art of the given race and style for the player's sex. Returns
// -1 if there is no such set (nothing is mounted then).
int heroAppearanceLoadArt(int race, int style);

// The current race and style go into the saved game, and come back from it.
void heroAppearanceStore();
void heroAppearanceApply();

void heroAppearanceOnNewGame();

// Back to race 0, style 0 ("Create character", or the other sex picked).
void heroAppearanceReset();

// Race and style at the end of a .gcd file.
void heroAppearanceReadGcd(File* stream);
void heroAppearanceWriteGcd(File* stream);

// set_hero_race, set_hero_style, hero_select_win
void heroAppearanceSetRace(int race);
void heroAppearanceSetStyle(int style);
void heroAppearanceSelectWindow(bool isStyle);

enum HeroAppearanceText {
    HERO_APPEARANCE_TEXT_RACE,
    HERO_APPEARANCE_TEXT_STYLE,
    HERO_APPEARANCE_TEXT_DONE,
};

// Text of the buttons, at most `size` bytes.
void heroAppearanceGetText(HeroAppearanceText text, char* dest, size_t size);

// Draws the first frame of a critter fid, centred in a 70x102 box at x, y.
void heroAppearanceDrawBody(int fid, int rotation, unsigned char* dest, int x, int y, int pitch);

// Draws the 280x168 description of the current race or style at x, y of
// `dest`, over the same spot of `background`.
void heroAppearanceDrawNote(bool isStyle, unsigned char* dest, int pitch, int x, int y, const unsigned char* background, int backgroundPitch);

} // namespace fallout

#endif /* FALLOUT_SFALL_HERO_APPEARANCE_H_ */
