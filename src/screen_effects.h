#ifndef FALLOUT_SCREEN_EFFECTS_H_
#define FALLOUT_SCREEN_EFFECTS_H_

namespace fallout {

// Olympus 2207's Direct3D 9 effects, drawn by the engine (settings.ui.map_blur,
// settings.ui.radiation_warning_icon).
void screenEffectsGameModeChanged(unsigned int previousGameMode, unsigned int gameMode);
void screenEffectsRadiationGained();
void screenEffectsReset();

} // namespace fallout

#endif /* FALLOUT_SCREEN_EFFECTS_H_ */
