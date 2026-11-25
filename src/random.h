#ifndef RANDOM_H
#define RANDOM_H

#include "db.h"

namespace fallout {

enum class Roll : int {
    CriticalFailure,
    Failure,
    Success,
    CriticalSuccess,
};

constexpr inline bool rollIsValid(int roll)
{
    return roll >= static_cast<int>(Roll::CriticalFailure) && roll <= static_cast<int>(Roll::CriticalSuccess);
}

constexpr inline int rollIsFailure(Roll roll)
{
    return roll == Roll::Failure || roll == Roll::CriticalFailure;
}

constexpr inline int rollIsSuccess(Roll roll)
{
    return roll == Roll::Success || roll == Roll::CriticalSuccess;
}

void randomInit();
void randomReset();
void randomExit();
int randomSave(File* stream);
int randomLoad(File* stream);
// The kind of roll, as HOOK_ROLLCHECK reports it. Rolls of no listed kind do
// not run the hook.
enum RollCheckEvent {
    ROLL_CHECK_EVENT_NONE = 0,
    ROLL_CHECK_EVENT_ATTACK = 1,
    ROLL_CHECK_EVENT_BURST_BULLET = 2,
    ROLL_CHECK_EVENT_SKILL = 3,
    ROLL_CHECK_EVENT_REPAIR = 4,
    ROLL_CHECK_EVENT_DOCTOR = 5,
    ROLL_CHECK_EVENT_STEAL = 6,
    ROLL_CHECK_EVENT_STEAL_CATCH = 7,
};

Roll randomRoll(int difficulty, int criticalSuccessModifier, int* howMuchPtr, RollCheckEvent event = ROLL_CHECK_EVENT_NONE);
int randomBetween(int min, int max);
void randomSeedPrerandom(int seed);

} // namespace fallout

#endif /* RANDOM_H */
