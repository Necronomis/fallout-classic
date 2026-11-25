#ifndef COMBAT_AI_TACTICS_H
#define COMBAT_AI_TACTICS_H

#include "combat_defs.h"
#include "obj_types.h"

// Combat tactics no Fallout engine or sfall build had, on top of sfall-E's
// improved AI (combat_ai_smart.cc) and switched on by the content settings
// [combat_ai] enemy_tactics and companion_tactics, which both need
// smart_behavior. What each rule does is told in AI_TACTICS.md.
//
// Nothing here gives a critter action points: every move is a walk that costs
// what walking costs, and a critter acts only on critters it is fighting or
// can see.

namespace fallout {

// What a party member does about a shot that would pass through the player.
enum AiTacticsClearShot {
    // The shot is clear.
    AI_TACTICS_CLEAR_SHOT_NONE,
    // It moved to a hex with a clear line.
    AI_TACTICS_CLEAR_SHOT_MOVED,
    // It takes another target.
    AI_TACTICS_CLEAR_SHOT_NEW_TARGET,
    // It doesn't attack.
    AI_TACTICS_CLEAR_SHOT_HOLD,
};

bool aiEnemyTactics(Object* critter);
bool aiCompanionTactics(Object* critter);

void aiTacticsForgetCombat();
void aiTacticsDeleteCritter(Object* critter);
void aiTacticsBeginTurn(Object* critter);

int aiTacticsCoverTile(Object* source, Object* target, int moveSteps, int* farTilePtr, int* farDistancePtr);
bool aiTacticsWantsCoverFirst(Object* source, Object* target);
bool aiTacticsMoveToFlankTile(Object* attacker, Object* defender, Object* weapon, HitMode hitMode);
bool aiTacticsMoveToShootTile(Object* attacker, Object* defender, HitMode hitMode);
bool aiTacticsSpreadOut(Object* attacker, Object* defender, HitMode hitMode);

bool aiTacticsCompanionMoveEnd(Object* critter, Object* target, int* tilePtr, int actionPoints);
void aiTacticsCompanionStepOffLine(Object* critter);
int aiTacticsCompanionClearShot(Object* attacker, Object** defenderPtr, HitMode hitMode);
bool aiTacticsHealPlayer(Object* critter);

} // namespace fallout

#endif /* COMBAT_AI_TACTICS_H */
