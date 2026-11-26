#ifndef COMBAT_AI_SMART_H
#define COMBAT_AI_SMART_H

#include "combat_defs.h"
#include "obj_types.h"
#include "proto_types.h"

// sfall-E's improved combat AI (its AI.Behavior, AI.Combat, AI.Inventory,
// AI.SearchTarget and AI.FuncHelpers modules), switched on by the content
// settings [combat_ai] smart_behavior and looting_corpses. combat_ai.cc calls
// in here at the places sfall-E hooks the original functions.

namespace fallout {

// What `_ai_try_attack` gives back to the improved `combat_ai`, besides
// Fallout 2's 0 and -1.
enum AiSmartAttackResult {
    AI_SMART_ATTACK_DEFAULT = -1,
    AI_SMART_ATTACK_TARGET_DEAD = 4,
    AI_SMART_ATTACK_NO_ACTION_POINTS = 8,
    AI_SMART_ATTACK_LOST_WEAPON = 9,
    AI_SMART_ATTACK_RETRY = 10,
};

// What to do about a target the attacker can hardly hit.
enum AiSmartBadToHit {
    AI_SMART_BAD_TO_HIT_FLEE,
    AI_SMART_BAD_TO_HIT_ATTACK,
    AI_SMART_BAD_TO_HIT_NEW_TARGET,
};

bool aiSmartBehavior();
bool aiLootingCorpses();

bool aiIsDead(Object* critter);
bool aiIsActive(Object* critter);
int aiMoveCost(Object* critter, int steps);
int aiMoveSteps(Object* critter, int actionPoints);

void aiSmartForgetCombat();
void aiSmartDeleteCritter(Object* critter);
void aiSmartNoteAttack(Object* attacker, Object* defender);
int aiSmartAttackerBonusAp();
Object* aiSmartLastTarget(Object* critter);

void aiSmartCombatAi(Object* critter, Object* target);
Object* aiSmartDangerSource(Object* critter, int type);

int aiSmartCheckAttack(Object* attacker, Object* defender, Object** weaponPtr, HitMode* hitModePtr, int attempt, int safeDistance, bool weaponSwitched);
int aiSmartCheckAttackResult(Object* attacker, Object* defender, Object** weaponPtr, HitMode* hitModePtr);
int aiSmartBadToHit(Object* attacker, Object* defender, HitMode hitMode, Object** newDefenderPtr);
bool aiSmartMoveToAttackTile(Object* attacker, Object* defender, HitMode* hitModePtr);
bool aiSmartMoveToShootTile(Object* attacker, Object* defender, HitMode* hitModePtr);
bool aiSmartCalledShotUpClose(Object* attacker, Object* defender, int calledFreq);
bool aiSmartWeaponHasAmmoAround(Object* weapon, Object* critter);
Object* aiSmartClearMovePath(Object* critter, Object* target, Object* nearCritter);

int aiLootCorpseWeapon(Object* critter, Object* target, Object** weaponPtr, HitMode* hitModePtr, Object* groundItem);
int aiLootCorpseAmmo(Object* critter, Object* weapon, Object* groundItem);
int aiLootCorpseDrug(Object* critter, ItemType itemType, bool healingNeeded, Object** itemPtr);

} // namespace fallout

#endif /* COMBAT_AI_SMART_H */
