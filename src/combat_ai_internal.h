#ifndef COMBAT_AI_INTERNAL_H
#define COMBAT_AI_INTERNAL_H

#include "combat_ai.h"
#include "item.h"

// The functions of combat_ai.cc that combat_ai_smart.cc builds on.

namespace fallout {

// Which of the AI packet's distance rules `_ai_move_steps_closer` leaves out.
enum AiMoveCloserIgnore {
    AI_MOVE_CLOSER_IGNORE_NONE,
    AI_MOVE_CLOSER_IGNORE_STAY_CLOSE,
    AI_MOVE_CLOSER_IGNORE_STAY,
};

extern const AttackType _weapPrefOrderings[BEST_WEAPON_COUNT + 1][ATTACK_TYPE_COUNT];

int aiContentSetting(const char* key, int defaultValue);
int _ai_magic_hands(Object* a1, Object* a2, int num);
int _ai_check_drugs(Object* critter);
void aiFinishMovement(Object* critter);
void _ai_run_away(Object* a1, Object* a2);
int _ai_move_away(Object* a1, Object* a2, int a3);
bool _ai_find_friend(Object* a1, int a2, int a3);
void _ai_sort_list_distance(Object** critterList, int length, Object* origin);
void _ai_sort_list_strength(Object** critterList, int length);
void _ai_sort_list_weakness(Object** critterList, int length);
Object* _ai_find_nearest_team(Object* a1, Object* a2, int flags);
Object* _ai_find_nearest_team_in_combat(Object* a1, Object* a2, int flags);
int aiFindAttackers(Object* critter, Object* (&targets)[4]);
bool aiHaveAmmo(Object* critter, Object* weapon, Object** ammoPtr);
int aiGetWeaponRangeForHitMode(Object* critter, Object* weapon, HitMode hitMode);
bool aiWeaponAttackInRange(Object* critter, Object* weapon, Object* target);
Object* _ai_best_weapon(Object* a1, Object* a2, Object* a3, Object* a4);
bool _ai_can_use_weapon(Object* critter, Object* weapon, HitMode hitMode);
bool aiCanUseItem(Object* obj, Object* a2);
Object* _ai_search_environ(Object* critter, ItemType itemType);
Object* _ai_retrieve_object(Object* critter, Object* item);
HitMode _ai_pick_hit_mode(Object* attacker, Object* weapon, Object* defender);
int _ai_move_steps_closer(Object* a1, Object* a2, int actionPoints, bool taunt, int ignore = AI_MOVE_CLOSER_IGNORE_NONE);
int _cai_retargetTileFromFriendlyFire(Object* source, Object* target, int* tilePtr);
int _ai_switch_weapons(Object* a1, HitMode* hitMode, Object** weapon, Object* a4);
int _ai_try_attack(Object* a1, Object* a2);
int _cai_get_min_hp(AiPacket* ai);
int _combatai_rating(Object* obj);

} // namespace fallout

#endif /* COMBAT_AI_INTERNAL_H */
