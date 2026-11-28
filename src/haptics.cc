#include "haptics.h"

#include <SDL.h>

#include "controller.h"
#include "debug.h"
#include "input.h"
#include "settings.h"

namespace fallout {

// Fallout Classic: short vibrations for what the player does and what
// happens to him ([input] haptics), on the controller while one is in use,
// else on Android the phone's vibrator: SDL's haptic device
// "VIBRATOR_SERVICE" (VibrationEffect with an amplitude on Android 8 and
// later). Elsewhere there is no device haptic.

struct HapticPulseDescription {
    const char* name;
    // Strength at haptics=100, 0 to 1.
    float strength;
    unsigned int length;
};

static const HapticPulseDescription kHapticPulses[HAPTIC_PULSE_COUNT] = {
    { "click", 0.35f, 15 },
    { "hit taken", 0.9f, 70 },
    { "hit landed", 0.3f, 20 },
    { "level up", 0.8f, 160 },
    { "long press", 0.5f, 30 },
    { "button", 0.4f, 18 },
};

// Pulses closer together than this (a burst's hits) are felt as one.
static constexpr unsigned int kHapticMinimumInterval = 40;

static SDL_Haptic* gHaptic = nullptr;
static bool gHapticsInitialized = false;
static unsigned int gHapticLastPulseTimestamp = 0;

static void hapticsInit()
{
    gHapticsInitialized = true;

#if __ANDROID__
    if (SDL_InitSubSystem(SDL_INIT_HAPTIC) != 0) {
        debugPrint("Haptics: %s\n", SDL_GetError());
        return;
    }

    for (int index = 0; index < SDL_NumHaptics(); index++) {
        const char* name = SDL_HapticName(index);
        if (name != nullptr && SDL_strcmp(name, "VIBRATOR_SERVICE") == 0) {
            gHaptic = SDL_HapticOpen(index);
            break;
        }
    }

    if (gHaptic != nullptr && SDL_HapticRumbleInit(gHaptic) != 0) {
        SDL_HapticClose(gHaptic);
        gHaptic = nullptr;
    }

    debugPrint("Haptics: %s\n", gHaptic != nullptr ? "the phone's vibrator" : "no vibrator");
#endif
}

void hapticsPulse(HapticPulse pulse)
{
    if (settings.input.haptics <= 0 || pulse < 0 || pulse >= HAPTIC_PULSE_COUNT) {
        return;
    }

    unsigned int now = getTicks();
    if (gHapticLastPulseTimestamp != 0 && now - gHapticLastPulseTimestamp < kHapticMinimumInterval) {
        return;
    }

    if (!gHapticsInitialized) {
        hapticsInit();
    }

    const HapticPulseDescription& description = kHapticPulses[pulse];
    float strength = description.strength * settings.input.haptics / 100.0f;

    // The controller in the player's hands, else the phone.
    bool played = controllerRumble(strength, description.length);
    if (!played && gHaptic != nullptr) {
        played = SDL_HapticRumblePlay(gHaptic, strength, description.length) == 0;
    }

    if (played) {
        gHapticLastPulseTimestamp = now;
        debugPrint("Haptics: %s, %d%% for %u ms\n", description.name, static_cast<int>(strength * 100.0f), description.length);
    }
}

} // namespace fallout
