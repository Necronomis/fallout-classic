#ifndef FALLOUT_HAPTICS_H_
#define FALLOUT_HAPTICS_H_

namespace fallout {

enum HapticPulse {
    HAPTIC_PULSE_CLICK,
    HAPTIC_PULSE_HIT_TAKEN,
    HAPTIC_PULSE_HIT_LANDED,
    HAPTIC_PULSE_LEVEL_UP,
    HAPTIC_PULSE_LONG_PRESS,
    HAPTIC_PULSE_BUTTON,
    HAPTIC_PULSE_COUNT,
};

void hapticsPulse(HapticPulse pulse);

} // namespace fallout

#endif /* FALLOUT_HAPTICS_H_ */
