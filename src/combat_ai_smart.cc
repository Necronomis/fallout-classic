#include "combat_ai_smart.h"

#include <stdlib.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "actions.h"
#include "animation.h"
#include "art.h"
#include "combat.h"
#include "combat_ai.h"
#include "combat_ai_internal.h"
#include "combat_ai_tactics.h"
#include "critter.h"
#include "debug.h"
#include "game_sound.h"
#include "inventory.h"
#include "item.h"
#include "object.h"
#include "party_member.h"
#include "proto.h"
#include "random.h"
#include "settings.h"
#include "sfall_script_hooks.h"
#include "skill.h"
#include "stat.h"
#include "tile.h"

namespace fallout {

// Action points an NPC pays to pick an item up (the engine's cost).
static constexpr int kPickupActionPoints = 3;

// The disposition as the AI packet holds it: one less than `Disposition`.
static constexpr int kPacketDispositionCoward = DISPOSITION_COWARD - 1;
static constexpr int kPacketDispositionDefensive = DISPOSITION_DEFENSIVE - 1;
static constexpr int kPacketDispositionAggressive = DISPOSITION_AGGRESSIVE - 1;
static constexpr int kPacketDispositionBerserk = DISPOSITION_BERKSERK - 1;

// Result of the target checks below that the original bad shot check doesn't
// have.
static constexpr int kBadShotNoActionPoints = AI_SMART_ATTACK_NO_ACTION_POINTS;

// How the target search treats a candidate (sfall-E's `type` bits).
enum AiTargetCheck {
    // A target out of the weapon's range is still good.
    AI_TARGET_CHECK_ALLOW_OUT_OF_RANGE = 1,
    // The first target out of range or blocked is remembered.
    AI_TARGET_CHECK_REMEMBER = 2,
    // Looking for a better target than the current one.
    AI_TARGET_CHECK_RETARGET = 4,
    // Looking for a target the attacker can hit.
    AI_TARGET_CHECK_BAD_TO_HIT = 8,
};

// The critter whose turn it is (sfall-E's `attacker`).
static struct AiSmartAttacker {
    AiPacket* ai;
    KillType killType;
    BodyType bodyType;
    bool inDudeParty;
    // Action points at the start of the turn, without the bonuses.
    int maxAp;
    int totalBonusAp;
    int moveBonusAp;
    HitMode hitMode;
    // The nearest cover found that is too far for this turn.
    int coverTile;
    int coverDistance;

    bool isHumanoid() const
    {
        return bodyType == BODY_TYPE_BIPED && killType != KILL_TYPE_GECKO;
    }
} gAttacker;

// Who each critter attacked last and who attacked it last in this combat.
static std::unordered_map<Object*, Object*> gLastTargets;
static std::unordered_map<Object*, Object*> gLastAttackers;

// The first target of a search that was out of range or blocked.
static Object* gRememberTarget = nullptr;

// Critters the path search of `aiSmartClearMovePath` walks through, and the
// last critter that stopped it.
static std::vector<Object*> gWalkThruCritters;
static Object* gMoveBlockCritter = nullptr;

static Object* aiSmartFindTarget(Object* source, int type);
static int aiSearchCorpses(Object* source, ItemType itemType, Object** itemPtr, Object* weapon);
static Object* aiSearchAmmoAround(Object* critter, Object* weapon);

bool aiSmartBehavior()
{
    return aiContentSetting("smart_behavior", 0) > 0;
}

bool aiLootingCorpses()
{
    return aiContentSetting("looting_corpses", 0) > 0;
}

// What the AI remembers of a combat goes when it begins, when it is over and
// when the game is reset.
void aiSmartForgetCombat()
{
    gLastTargets.clear();
    gLastAttackers.clear();
    gRememberTarget = nullptr;
    gAttacker.totalBonusAp = 0;
    gAttacker.moveBonusAp = 0;

    aiTacticsForgetCombat();
}

void aiSmartDeleteCritter(Object* critter)
{
    aiTacticsDeleteCritter(critter);

    gLastTargets.erase(critter);
    gLastAttackers.erase(critter);

    for (auto it = gLastTargets.begin(); it != gLastTargets.end();) {
        it = it->second == critter ? gLastTargets.erase(it) : std::next(it);
    }

    for (auto it = gLastAttackers.begin(); it != gLastAttackers.end();) {
        it = it->second == critter ? gLastAttackers.erase(it) : std::next(it);
    }

    if (gRememberTarget == critter) {
        gRememberTarget = nullptr;
    }
}

// sfall-E: `combat_attack_hook` (0x426A95, 0x42A796).
void aiSmartNoteAttack(Object* attacker, Object* defender)
{
    if (!isInCombat()) {
        return;
    }

    gLastAttackers[defender] = attacker;
    gLastTargets[attacker] = defender;
}

int aiSmartAttackerBonusAp()
{
    return gAttacker.totalBonusAp;
}

static Object* aiLastAttacker(Object* critter)
{
    auto it = gLastAttackers.find(critter);
    return it != gLastAttackers.end() ? it->second : nullptr;
}

static Object* aiLastTarget(Object* critter)
{
    auto it = gLastTargets.find(critter);
    return it != gLastTargets.end() ? it->second : nullptr;
}

Object* aiSmartLastTarget(Object* critter)
{
    return aiLastTarget(critter);
}

static bool aiIsDead(Object* critter)
{
    return (critter->data.critter.combat.results & DAM_DEAD) != DAM_NONE;
}

static bool aiIsActive(Object* critter)
{
    return (critter->data.critter.combat.results & (DAM_DEAD | DAM_KNOCKED_OUT | DAM_LOSE_TURN)) == DAM_NONE;
}

// Action points left after walking [distance] hexes, with crippled legs
// counted.
static int aiApAfterMove(Object* critter, int distance)
{
    int actionPoints = critter->data.critter.combat.ap;
    if (distance <= 0) {
        return actionPoints;
    }

    Dam results = critter->data.critter.combat.results;
    if ((results & DAM_CRIP_LEG_LEFT) != DAM_NONE && (results & DAM_CRIP_LEG_RIGHT) != DAM_NONE) {
        distance *= 8;
    } else if ((results & DAM_CRIP_LEG_ANY) != DAM_NONE) {
        distance *= 4;
    }

    return std::max(actionPoints - distance, 0);
}

// Hexes the critter can walk with its action points.
static int aiMoveAp(Object* critter)
{
    int actionPoints = critter->data.critter.combat.ap;
    Dam results = critter->data.critter.combat.results;
    if ((results & DAM_CRIP_LEG_LEFT) != DAM_NONE && (results & DAM_CRIP_LEG_RIGHT) != DAM_NONE) {
        return actionPoints / 8;
    } else if ((results & DAM_CRIP_LEG_ANY) != DAM_NONE) {
        return actionPoints / 4;
    }
    return actionPoints;
}

// Action points [critter] pays to use [weapon] in [hitMode], whether or not
// it holds the weapon (sfall's `item_weapon_mp_cost`).
static int aiWeaponApCost(Object* critter, Object* weapon, HitMode hitMode)
{
    if (weapon == critterGetWeaponForHitMode(critter, hitMode)) {
        return weaponGetActionPointCost(critter, hitMode, false);
    }

    int actionPoints = 0;
    switch (hitMode) {
    case HIT_MODE_LEFT_WEAPON_PRIMARY:
    case HIT_MODE_RIGHT_WEAPON_PRIMARY:
        actionPoints = weaponGetPrimaryActionPointCost(weapon);
        break;
    case HIT_MODE_LEFT_WEAPON_SECONDARY:
    case HIT_MODE_RIGHT_WEAPON_SECONDARY:
        actionPoints = weaponGetSecondaryActionPointCost(weapon);
        break;
    case HIT_MODE_LEFT_WEAPON_RELOAD:
    case HIT_MODE_RIGHT_WEAPON_RELOAD:
        if (weapon != nullptr && ProtoId(weapon) != ItemProtoTypeId::SolarScorcher) {
            actionPoints = weaponGetPerk(weapon) == PERK_WEAPON_FAST_RELOAD ? 1 : 2;
        }
        return scriptHooks_CalcApCost(critter, hitMode, false, actionPoints, weapon);
    default:
        return weaponGetActionPointCost(critter, hitMode, false);
    }

    if (actionPoints < 1) {
        actionPoints = 1;
    }

    return scriptHooks_CalcApCost(critter, hitMode, false, actionPoints, weapon);
}

static bool aiWeaponTakesAmmo(Object* weapon)
{
    return weapon->data.item.weapon.ammoTypePid != -1;
}

static bool aiIsGunOrThrowingWeapon(Object* item)
{
    return weaponGetAttackTypeForHitMode(item, HIT_MODE_RIGHT_WEAPON_PRIMARY) >= ATTACK_TYPE_THROW
        || weaponGetAttackTypeForHitMode(item, HIT_MODE_RIGHT_WEAPON_SECONDARY) >= ATTACK_TYPE_THROW;
}

// The first ammo in [critter]'s inventory that fits [weapon].
static Object* aiInventoryAmmo(Object* critter, Object* weapon)
{
    int index = -1;
    while (true) {
        Object* ammo = inventoryFindByType(critter, ITEM_TYPE_AMMO, &index);
        if (ammo == nullptr) {
            return nullptr;
        }

        if (weaponCanBeReloadedWith(weapon, ammo)) {
            return ammo;
        }
    }
}

// Rounds in the first ammo [critter] carries for [weapon].
static int aiCritterHasAmmo(Object* critter, Object* weapon)
{
    if (ProtoId(weapon) == ItemProtoTypeId::SolarScorcher) {
        return -1;
    }

    Object* ammo = aiInventoryAmmo(critter, weapon);
    return ammo != nullptr ? ammoGetQuantity(ammo) : 0;
}

// Whether there is ammo for [weapon] in it, on the critter, in a corpse or on
// the ground near by.
static bool aiCheckAmmo(Object* weapon, Object* critter)
{
    if (ammoGetQuantity(weapon) > 0 || !aiWeaponTakesAmmo(weapon)) {
        return true;
    }

    if (aiCritterHasAmmo(critter, weapon) != 0) {
        return true;
    }

    Object* ammo = nullptr;
    aiSearchCorpses(critter, ITEM_TYPE_AMMO, &ammo, weapon);
    if (ammo == nullptr) {
        ammo = aiSearchAmmoAround(critter, weapon);
    }

    return ammo != nullptr;
}

// sfall-E: `ai_search_environ_hook_weapon` (0x429CF2). A weapon with an empty
// magazine and no ammo for it anywhere is not worth picking up.
bool aiSmartWeaponHasAmmoAround(Object* weapon, Object* critter)
{
    return aiCheckAmmo(weapon, critter);
}

// The nearest critter of another team that is after one of [source]'s team.
static Object* aiNearestEnemy(Object* source)
{
    Object* enemy = _ai_find_nearest_team_in_combat(source, source, 2);
    if (enemy != nullptr && enemy->data.critter.combat.whoHitMe->data.critter.combat.team == source->data.critter.combat.team) {
        return enemy;
    }
    return nullptr;
}

static void aiAfterMove(Object* critter)
{
    _combat_turn_run();

    if (!aiIsActive(critter)) {
        critter->data.critter.combat.ap = 0;
    }
}

static int aiMoveToTile(Object* critter, int tile, int distance)
{
    // TACTICS (companion_tactics): not to a hex in the player's line of fire.
    if (!aiTacticsCompanionMoveEnd(critter, nullptr, &tile, distance)) {
        return -1;
    }

    reg_anim_begin(ANIMATION_REQUEST_RESERVED);
    animationRegisterMoveToTile(critter, tile, critter->elevation, distance, -1);
    int rc = reg_anim_end();
    if (rc == 0) {
        aiAfterMove(critter);
    }
    return rc;
}

static int aiRunToTile(Object* critter, int tile, int distance)
{
    // TACTICS (companion_tactics): not to a hex in the player's line of fire.
    if (!aiTacticsCompanionMoveEnd(critter, nullptr, &tile, distance)) {
        return -1;
    }

    reg_anim_begin(ANIMATION_REQUEST_RESERVED);
    animationRegisterRunToTile(critter, tile, critter->elevation, distance, -1);
    int rc = reg_anim_end();
    if (rc == 0) {
        aiAfterMove(critter);
    }
    return rc;
}

// Of the weapon in hand and another one, the one the critter is better
// with. With skills ten points apart or less a firearm wins.
static Object* aiCheckWeaponSkill(Object* critter, Object* handWeapon, Object* otherWeapon)
{
    if (handWeapon == nullptr) {
        return otherWeapon;
    }

    if (otherWeapon == nullptr) {
        return handWeapon;
    }

    Skill handSkill = weaponGetSkillForHitMode(handWeapon, HIT_MODE_RIGHT_WEAPON_PRIMARY);
    Skill otherSkill = weaponGetSkillForHitMode(otherWeapon, HIT_MODE_RIGHT_WEAPON_PRIMARY);
    if (handSkill == otherSkill) {
        return otherWeapon;
    }

    int handLevel = skillGetValue(critter, handSkill);
    int otherLevel = skillGetValue(critter, otherSkill);

    if (abs(handLevel - otherLevel) <= 10) {
        if (otherSkill >= SKILL_SMALL_GUNS && otherSkill <= SKILL_ENERGY_WEAPONS) {
            return otherWeapon;
        }

        if (handSkill >= SKILL_SMALL_GUNS && handSkill <= SKILL_ENERGY_WEAPONS) {
            return handWeapon;
        }
    }

    return handLevel > otherLevel + 10 ? handWeapon : otherWeapon;
}

// Action points of a shot with the weapon in hand, -1 without one.
static int aiCurrentShootApCost(Object* critter, HitMode hitMode)
{
    Object* item = critterGetItem2(critter);
    if (item == nullptr || itemGetType(item) != ITEM_TYPE_WEAPON) {
        return -1;
    }
    return aiWeaponApCost(critter, item, hitMode);
}

static int aiCurrentShootApCostAt(Object* critter, Object* target)
{
    Object* item = critterGetItem2(critter);
    if (item == nullptr || itemGetType(item) != ITEM_TYPE_WEAPON) {
        return -1;
    }
    return aiWeaponApCost(critter, item, _ai_pick_hit_mode(critter, item, target));
}

// A free hex beside [tile], towards [rotation] or one of its neighbours.
static int aiFreeTileBeside(Object* critter, int tile, int rotation)
{
    int turn = randomBetween(1, 2) == 2 ? 5 : 1;
    int near0 = (rotation + turn) % ROTATION_COUNT;
    int near1 = (rotation + (turn == 1 ? 5 : 1)) % ROTATION_COUNT;

    for (int candidateRotation : { near0, near1, rotation }) {
        int candidate = tileGetTileInDirection(tile, static_cast<Rotation>(candidateRotation), 1);
        if (_obj_blocking_at(critter, candidate, critter->elevation) == nullptr) {
            return candidate;
        }
    }

    return -1;
}

static int aiRandomTile(int sourceTile, int minDistance, int maxDistance)
{
    int distance = maxDistance > minDistance ? randomBetween(minDistance, maxDistance) : minDistance;
    if (distance <= 0) {
        return -1;
    }

    int dx = randomBetween(-distance, distance) * 32;
    int dy = randomBetween(-distance, distance) * 16;

    int x;
    int y;
    tileToScreenXY(sourceTile, &x, &y);

    int tile = tileFromScreenXY(x + dx + 16, y + dy + 8);
    if (tile == sourceTile) {
        tile++;
    }
    return tile;
}

// A random hex [minDistance] to [maxDistance] away that the critter can walk
// to.
static int aiRandomTileToMove(Object* critter, int minDistance, int maxDistance)
{
    for (int attempts = (maxDistance + minDistance) * 10; attempts > 0; attempts--) {
        int tile = aiRandomTile(critter->tile, minDistance, maxDistance);
        if (!tileIsValid(tile)) {
            break;
        }

        if (_make_path(critter, critter->tile, tile, nullptr, 1) != 0) {
            return tile;
        }
    }
    return -1;
}

// A random hex up to [maxDistance] from [tile] with nothing between the
// critter and it.
static int aiRandomTileAround(Object* critter, int tile, int maxDistance)
{
    for (; maxDistance > 0; maxDistance--) {
        int distance = randomBetween(1, maxDistance);
        int candidate = tileGetTileInDirection(tile, static_cast<Rotation>(randomBetween(0, 5)), distance);
        Object* obstacle = nullptr;
        _make_straight_path_func(critter, critter->tile, candidate, nullptr, &obstacle, 0, _obj_blocking_at);
        if (obstacle == nullptr) {
            return candidate;
        }
    }
    return -1;
}

// The friend of [attacker], or the object, in the line of fire from [tile] to
// [target]; critters of other teams are shot through.
static Object* aiFriendlyFireFromTile(Object* target, Object* attacker, int tile)
{
    Object* obstacle = nullptr;
    _make_straight_path_func(attacker, tile, target->tile, nullptr, &obstacle, 32, _obj_shoot_blocking_at);
    if (obstacle == nullptr) {
        return nullptr;
    }
    return combatShootAndFriendlyInLineOfFire(obstacle, target->tile, attacker->data.critter.combat.team);
}

// The friend of [attacker] standing in its line of fire to [target].
static Object* aiFriendlyFire(Object* target, Object* attacker)
{
    Object* obstacle = aiFriendlyFireFromTile(target, attacker, attacker->tile);
    if (obstacle != nullptr && ProtoId(obstacle).objectType() == OBJ_TYPE_CRITTER) {
        return obstacle;
    }
    return nullptr;
}

static bool aiIgnoreCritters(Object* object)
{
    return FrmId(object).objectType() == OBJ_TYPE_CRITTER;
}

// Only scenery and walls block (sfall-E's `obj_path_blocking_at`).
static Object* aiPathBlockingAt(Object* excludeObj, int tile, MapElevation elevation)
{
    return objectBlockingAtExcept(excludeObj, tile, elevation, aiIgnoreCritters);
}

// --- weapons and items ---

static int aiWeaponScore(Object* weapon, AiPacket* ai, int* orderPtr)
{
    int score = 0;
    AttackType attackType = ATTACK_TYPE_UNARMED;
    if (weapon != nullptr) {
        if (itemIsHidden(weapon)) {
            return -1;
        }

        attackType = weaponGetAttackTypeForHitMode(weapon, HIT_MODE_RIGHT_WEAPON_PRIMARY);

        int minDamage;
        int maxDamage;
        if (weaponGetDamageMinMax(weapon, &minDamage, &maxDamage) == -1) {
            return 0;
        }

        score = (maxDamage + minDamage) / 4;

        int radius = weaponGetDamageRadius(weapon, HIT_MODE_RIGHT_WEAPON_PRIMARY);
        if (radius > 1) {
            score += 2 * radius;
        }

        if (weaponGetPerk(weapon) != PERK_INVALID) {
            score *= 2;
        }
    }

    int order = 0;
    while (order < ATTACK_TYPE_COUNT && _weapPrefOrderings[ai->best_weapon + 1][order] != attackType) {
        order++;
    }
    *orderPtr = order;

    return score;
}

// `_ai_best_weapon` without a target (sfall-E's `BestWeaponLite`).
static Object* aiBestWeaponLite(Object* critter, Object* weapon1, Object* weapon2)
{
    AiPacket* ai = aiGetPacket(critter);
    if (ai->best_weapon == BEST_WEAPON_RANDOM) {
        return randomBetween(1, 100) <= 50 ? weapon1 : weapon2;
    }

    int order1;
    int score1 = aiWeaponScore(weapon1, ai, &order1);
    if (score1 == -1) {
        return weapon1;
    }

    int order2;
    int score2 = aiWeaponScore(weapon2, ai, &order2);
    if (score2 == -1) {
        return weapon2;
    }

    if (order1 == order2) {
        if (abs(score2 - score1) <= 5) {
            return itemGetCost(weapon2) > itemGetCost(weapon1) ? weapon2 : weapon1;
        }

        if (score2 > score1) {
            return weapon2;
        }
    } else {
        if (weapon1 != nullptr && ProtoId(weapon1) == ItemProtoTypeId::Flare && weapon2 != nullptr) {
            return weapon2;
        }

        if (weapon2 != nullptr && ProtoId(weapon2) == ItemProtoTypeId::Flare && weapon1 != nullptr) {
            return weapon1;
        }

        if ((ai->best_weapon < BEST_WEAPON_NO_PREF || ai->best_weapon > BEST_WEAPON_UNARMED) && abs(score2 - score1) > 5) {
            return score1 < score2 ? weapon2 : weapon1;
        }

        if (order1 > order2) {
            return weapon2;
        }
    }

    return weapon1;
}

// The best weapon in the inventory, chosen without a target (sfall-E's
// `GetInventoryWeapon`).
static Object* aiInventoryWeapon(Object* critter, bool checkActionPoints, bool useHand)
{
    if (critterGetBodyType(critter) == BODY_TYPE_QUADRUPED && ProtoId(critter) != CritterProtoTypeId::Goris) {
        return nullptr;
    }

    Object* bestWeapon = useHand ? critterGetItem2(critter) : nullptr;

    int index = -1;
    while (true) {
        Object* item = inventoryFindByType(critter, ITEM_TYPE_WEAPON, &index);
        if (item == nullptr) {
            break;
        }

        if (bestWeapon != nullptr && item->pid == bestWeapon->pid) {
            continue;
        }

        if (checkActionPoints && aiWeaponApCost(critter, item, HIT_MODE_RIGHT_WEAPON_PRIMARY) > critter->data.critter.combat.ap) {
            continue;
        }

        if (!_ai_can_use_weapon(critter, item, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
            continue;
        }

        if (!aiWeaponTakesAmmo(item)
            || weaponGetAttackTypeForHitMode(item, HIT_MODE_RIGHT_WEAPON_PRIMARY) != ATTACK_TYPE_RANGED
            || ammoGetQuantity(item) != 0
            || aiHaveAmmo(critter, item, nullptr)) {
            bestWeapon = aiBestWeaponLite(critter, bestWeapon, item);
        }
    }

    return bestWeapon;
}

// Another weapon of the inventory that can attack [target] from here with
// the action points left, and the mode to use it in.
static Object* aiFindSafeWeaponAttack(Object* critter, Object* target, Object* handWeapon, HitMode* hitModePtr)
{
    Object* pickWeapon = nullptr;

    int index = -1;
    while (true) {
        Object* item = inventoryFindByType(critter, ITEM_TYPE_WEAPON, &index);
        if (item == nullptr) {
            break;
        }

        if (handWeapon != nullptr && handWeapon->pid == item->pid) {
            continue;
        }

        if (!aiWeaponAttackInRange(critter, item, target)) {
            continue;
        }

        HitMode hitMode = _ai_pick_hit_mode(critter, item, target);
        if (aiWeaponApCost(critter, item, hitMode) > critter->data.critter.combat.ap
            || !_ai_can_use_weapon(critter, item, hitMode)) {
            continue;
        }

        if ((!aiWeaponTakesAmmo(item) || weaponHasAmmoForAttack(item, hitMode))
            && !_combat_safety_invalidate_weapon(critter, item, hitMode, target, nullptr)) {
            if (_ai_best_weapon(critter, pickWeapon, item, target) == item) {
                pickWeapon = item;
                *hitModePtr = hitMode;
            }
        }
    }

    return pickWeapon;
}

// sfall-E: `AITryReloadWeapon`. Reloads [weapon] with [ammo], or, when it is
// empty or less than half full, with ammo from the inventory.
static bool aiTryReloadWeapon(Object* critter, Object* weapon, Object* ammo)
{
    if (weapon == nullptr || itemGetType(weapon) != ITEM_TYPE_WEAPON) {
        return false;
    }

    int reloadCost = aiWeaponApCost(critter, weapon, HIT_MODE_RIGHT_WEAPON_RELOAD);
    if (reloadCost > critter->data.critter.combat.ap) {
        return false;
    }

    bool reloadFree = ProtoId(weapon) == ItemProtoTypeId::SolarScorcher;

    if ((ammo == nullptr && aiWeaponTakesAmmo(weapon)) || reloadFree) {
        int quantity = ammoGetQuantity(weapon);
        if (quantity <= 0 || quantity < ammoGetCapacity(weapon) / 2) {
            if (!reloadFree) {
                ammo = aiInventoryAmmo(critter, weapon);
            }
        } else {
            reloadFree = false;
        }
    }

    if (!reloadFree && ammo == nullptr) {
        return false;
    }

    int rc = weaponReload(weapon, ammo);
    if (rc == -1) {
        return false;
    }

    if (rc == 0 && ammo != nullptr) {
        objectDestroy(ammo);
    }

    int volume = _gsound_compute_relative_volume(critter);
    const char* sfx = sfxBuildWeaponName(WeaponSoundEffect::Ready, weapon, HIT_MODE_RIGHT_WEAPON_RELOAD, nullptr);
    _gsound_play_sfx_file_volume(sfx, volume);

    _ai_magic_hands(critter, weapon, 5002);

    critter->data.critter.combat.ap = std::max(critter->data.critter.combat.ap - reloadCost, 0);

    return true;
}

// The nearest ammo for [weapon] lying within sight that can be walked to.
static Object* aiSearchAmmoAround(Object* critter, Object* weapon)
{
    if (weapon == nullptr) {
        weapon = critterGetItem2(critter);
        if (weapon == nullptr) {
            return nullptr;
        }
    }

    Object** objects;
    int count = objectListCreate(-1, critter->elevation, OBJ_TYPE_ITEM, &objects);
    if (count <= 0) {
        return nullptr;
    }

    _ai_sort_list_distance(objects, count, critter);

    int maxDistance = critterGetStat(critter, STAT_PERCEPTION) + 5;

    Object* ammo = nullptr;
    for (int index = 0; index < count; index++) {
        Object* item = objects[index];
        if (objectGetDistanceBetween(critter, item) > maxDistance) {
            break;
        }

        if (itemGetType(item) != ITEM_TYPE_AMMO) {
            continue;
        }

        if (critter->tile != item->tile && _make_path(critter, critter->tile, item->tile, nullptr, 0) == 0) {
            continue;
        }

        if (weaponCanBeReloadedWith(weapon, item)) {
            ammo = item;
            break;
        }
    }

    objectListFree(objects);

    return ammo;
}

// The first item of [itemType] in [corpse] that [source] has a use for.
static Object* aiSearchInventoryItemType(Object* source, ItemType itemType, Object* corpse, Object* weapon)
{
    int index = -1;
    while (true) {
        Object* item = inventoryFindByType(corpse, itemType, &index);
        if (item == nullptr) {
            return nullptr;
        }

        switch (itemType) {
        case ITEM_TYPE_WEAPON:
            if (!_ai_can_use_weapon(source, item, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
                continue;
            }

            if (aiWeaponTakesAmmo(item) && !aiCheckAmmo(item, source) && !weaponHasAmmoForAttack(item, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
                continue;
            }
            break;
        case ITEM_TYPE_AMMO:
            if (!weaponCanBeReloadedWith(weapon, item)) {
                continue;
            }
            break;
        case ITEM_TYPE_DRUG:
        case ITEM_TYPE_MISC:
            if (!aiCanUseItem(source, item)) {
                continue;
            }
            break;
        default:
            continue;
        }

        return item;
    }
}

// sfall-E: `ai_search_environ_corpse`, the corpses' share of
// `_ai_search_environ`. [itemPtr] comes in with the item found on the ground,
// if any, and goes out with an item from a nearer corpse; the corpse is its
// owner. Returns the length of the path to the item, -1 without one.
static int aiSearchCorpses(Object* source, ItemType itemType, Object** itemPtr, Object* weapon)
{
    if (weapon == nullptr && itemType == ITEM_TYPE_AMMO) {
        weapon = critterGetItem2(source);
        if (weapon == nullptr) {
            return -1;
        }
    }

    int pathLength = -1;
    if (*itemPtr != nullptr) {
        pathLength = source->tile != (*itemPtr)->tile
            ? _make_path(source, source->tile, (*itemPtr)->tile, nullptr, 0)
            : 0;
    }

    Object** objects;
    int count = objectListCreate(-1, source->elevation, OBJ_TYPE_CRITTER, &objects);
    if (count <= 0) {
        return pathLength;
    }

    _ai_sort_list_distance(objects, count, source);

    int maxDistance = critterGetStat(source, STAT_PERCEPTION) + 5;

    for (int index = 0; index < count; index++) {
        Object* corpse = objects[index];
        if (!aiIsDead(corpse) || corpse->data.inventory.length <= 0) {
            continue;
        }

        if (objectGetDistanceBetween(source, corpse) > maxDistance) {
            break;
        }

        if (critterFlagCheck(ProtoId(corpse), CRITTER_NO_STEAL)) {
            continue;
        }

        int corpsePathLength = 0;
        if (source->tile != corpse->tile) {
            corpsePathLength = _make_path(source, source->tile, corpse->tile, nullptr, 0);
            if (corpsePathLength == 0 || (pathLength > -1 && pathLength < corpsePathLength)) {
                continue;
            }
        }

        Object* item = aiSearchInventoryItemType(source, itemType, corpse, weapon);
        if (item != nullptr) {
            item->owner = corpse;
            *itemPtr = item;
            pathLength = corpsePathLength;
            break;
        }
    }

    objectListFree(objects);

    return pathLength;
}

static int aiCheckCorpseReach(Object* critter, Object* corpse)
{
    return critter->data.critter.combat.ap >= kPickupActionPoints && objectGetDistanceBetween(critter, corpse) <= 1 ? 0 : -1;
}

// Takes [item] out of its corpse; for ammo, enough boxes to fill the weapon
// in hand.
static int aiTakeCorpseItem(Object* critter, Object* item)
{
    Object* corpse = item->owner;
    int quantity = 1;

    if (itemGetType(item) == ITEM_TYPE_AMMO) {
        Object* weapon = critterGetItem2(critter);
        if (weapon != nullptr && itemGetType(weapon) == ITEM_TYPE_WEAPON) {
            int boxSize = ammoGetCapacity(item);
            if (boxSize > 0) {
                quantity += ammoGetCapacity(weapon) / boxSize;
            }

            quantity = std::min(quantity, itemGetQuantity(corpse, item));
        }
    }

    int rc = itemMoveForce(corpse, critter, item, quantity);
    if (rc != 0) {
        debugPrint("\n[AI] Error pickup item (%s).", objectGetName(item));
    }
    return rc;
}

static Object* aiInventoryItemByPid(Object* owner, int pid)
{
    Inventory* inventory = &(owner->data.inventory);
    for (int index = 0; index < inventory->length; index++) {
        if (inventory->items[index].item->pid == pid) {
            return inventory->items[index].item;
        }
    }
    return nullptr;
}

// sfall-E: `AIRetrieveCorpseItem`. The critter walks to the corpse that owns
// [item] and takes it, for the action points of picking an item up.
static Object* aiRetrieveCorpseItem(Object* critter, Object* item)
{
    Object* corpse = item->owner;

    reg_anim_begin(ANIMATION_REQUEST_RESERVED);
    animationRegisterMoveToObject(critter, corpse, critter->data.critter.combat.ap, 0);
    animationRegisterCallback(critter, corpse, (AnimationCallback*)aiCheckCorpseReach, -1);
    animationRegisterAnimate(critter, ANIM_MAGIC_HANDS_GROUND, 0);

    int actionFrame = -1;
    CacheEntry* cacheEntry;
    Art* art = artLock(FrmId(critter, ANIM_MAGIC_HANDS_GROUND, critter->rotation + 1), &cacheEntry);
    if (art != nullptr) {
        actionFrame = artGetActionFrame(art);
        artUnlock(cacheEntry);
    }

    char sfx[16];
    if (artCopyFileName(FrmId(item), sfx) == 0) {
        animationRegisterPlaySoundEffect(item, sfx, actionFrame);
        actionFrame = 0;
    }

    animationRegisterCallback(critter, item, (AnimationCallback*)aiTakeCorpseItem, actionFrame);

    if (reg_anim_end() == 0) {
        _combat_turn_run();

        if (aiInventoryItemByPid(critter, item->pid) == item) {
            critter->data.critter.combat.ap = std::max(critter->data.critter.combat.ap - kPickupActionPoints, 0);
            return item;
        }
    }

    return nullptr;
}

// sfall-E: `ai_switch_weapons_hook_search` (0x42A5F6). A weapon in a corpse
// nearer than [groundItem] is taken and wielded. Returns 1 to go on with the
// weapon on the ground, 0 when the corpse's weapon is in hand and can be
// used this turn, -1 when it can't.
int aiLootCorpseWeapon(Object* critter, Object* target, Object** weaponPtr, HitMode* hitModePtr, Object* groundItem)
{
    Object* item = groundItem;
    if (aiSearchCorpses(critter, ITEM_TYPE_WEAPON, &item, *weaponPtr) < 0 || item == groundItem) {
        return 1;
    }

    item = aiRetrieveCorpseItem(critter, item);
    if (item != nullptr) {
        inventoryEquip(critter, item, HAND_RIGHT);
        _combat_turn_run();

        *weaponPtr = item;
        *hitModePtr = _ai_pick_hit_mode(critter, item, target);

        if (weaponGetActionPointCost(critter, *hitModePtr, false) <= critter->data.critter.combat.ap) {
            return 0;
        }
    }

    return -1;
}

// sfall-E: `ai_try_attack_hook_search_ammo` (0x42AA25). Ammo in a corpse
// nearer than [groundItem] is taken and loaded. Returns 0 to go on with the
// ammo on the ground, 1 when the weapon is loaded, -1 when that failed.
int aiLootCorpseAmmo(Object* critter, Object* weapon, Object* groundItem)
{
    Object* item = groundItem;
    if (aiSearchCorpses(critter, ITEM_TYPE_AMMO, &item, weapon) < 0 || item == groundItem) {
        return 0;
    }

    item = aiRetrieveCorpseItem(critter, item);
    if (item != nullptr) {
        return aiTryReloadWeapon(critter, weapon, item) ? 1 : -1;
    }

    return -1;
}

// sfall-E: `ai_check_drugs_hook_search_drug` (0x4287B2, 0x4287C8). [itemPtr]
// holds the drug found on the ground. Returns 0 to go on with it (it is
// cleared when nothing can be reached and picked up this turn), otherwise
// [itemPtr] is the drug taken from a corpse, to be used now, or null.
int aiLootCorpseDrug(Object* critter, ItemType itemType, bool healingNeeded, Object** itemPtr)
{
    Object* item = *itemPtr;
    int pathLength = aiSearchCorpses(critter, itemType, &item, nullptr);
    if (pathLength > 0 && !healingNeeded) {
        if (aiMoveAp(critter) - kPickupActionPoints < pathLength) {
            *itemPtr = nullptr;
            item = nullptr;
        }
    }

    if (item == nullptr || item == *itemPtr || pathLength < 0) {
        return 0;
    }

    // A stimpak is fetched but kept for later when hardly hurt.
    bool keep = false;
    if (!healingNeeded) {
        ProtoId protoId(item);
        if (protoId == ItemProtoTypeId::Stimpak || protoId == ItemProtoTypeId::SuperStimpak || protoId == ItemProtoTypeId::HealingPowder) {
            keep = critterGetHitPoints(critter) + 10 >= critterGetStat(critter, STAT_MAXIMUM_HIT_POINTS);
        }
    }

    item = aiRetrieveCorpseItem(critter, item);

    *itemPtr = keep ? nullptr : item;
    return item != nullptr ? 1 : -1;
}

// The best weapon in the corpses the critter can reach this turn, against
// [groundItem], the best one lying on the ground (sfall-E's
// `AISearchBestWeaponInCorpses`).
static Object* aiSearchBestWeaponInCorpses(Object* source, Object* groundItem, Object* target, bool* inCorpsePtr, int* distancePtr)
{
    *inCorpsePtr = false;

    Object** objects;
    int count = objectListCreate(-1, source->elevation, OBJ_TYPE_CRITTER, &objects);
    if (count <= 0) {
        return groundItem;
    }

    _ai_sort_list_distance(objects, count, source);

    Object* owner = nullptr;
    Object* item = nullptr;
    int distance = 0;

    for (int index = 0; index < count; index++) {
        Object* corpse = objects[index];
        if (!aiIsDead(corpse) || corpse->data.inventory.length <= 0) {
            continue;
        }

        if (objectGetDistanceBetween(source, corpse) > source->data.critter.combat.ap + 1) {
            break;
        }

        if (critterFlagCheck(ProtoId(corpse), CRITTER_NO_STEAL)) {
            continue;
        }

        int pathLength = 0;
        if (source->tile != corpse->tile) {
            pathLength = _make_path(source, source->tile, corpse->tile, nullptr, 0);
            if (pathLength == 0 || pathLength > aiMoveAp(source) + 1) {
                continue;
            }
        }

        int inventoryIndex = -1;
        while (true) {
            Object* candidate = inventoryFindByType(corpse, ITEM_TYPE_WEAPON, &inventoryIndex);
            if (candidate == nullptr) {
                break;
            }

            if (groundItem != nullptr && groundItem->pid == candidate->pid) {
                if (objectGetDistanceBetween(source, corpse) >= objectGetDistanceBetween(source, groundItem)) {
                    continue;
                }
                groundItem = nullptr;
            }

            if (item != nullptr && item->pid == candidate->pid) {
                continue;
            }

            if (!_ai_can_use_weapon(source, candidate, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
                continue;
            }

            if (aiWeaponTakesAmmo(candidate) && !aiCheckAmmo(candidate, source) && !weaponHasAmmoForAttack(candidate, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
                continue;
            }

            if (_ai_best_weapon(source, item, candidate, target) == candidate) {
                item = candidate;
                owner = corpse;
                distance = pathLength;
            }
        }
    }

    objectListFree(objects);

    if (owner == nullptr) {
        return groundItem;
    }

    if (groundItem != nullptr && _ai_best_weapon(source, groundItem, item, target) == groundItem) {
        return groundItem;
    }

    item->owner = owner;
    *inCorpsePtr = true;
    *distancePtr = distance;
    return item;
}

// A weapon better than [item] lying where the critter can walk to this turn
// (sfall-E's `AISearchBestWeaponOnGround`), or in a corpse with
// LootingCorpses.
static Object* aiSearchBestWeaponOnGround(Object* source, Object* item, Object* target, bool* inCorpsePtr, int* distancePtr)
{
    Object** objects;
    int count = objectListCreate(-1, source->elevation, OBJ_TYPE_ITEM, &objects);
    if (count > 0) {
        _ai_sort_list_distance(objects, count, source);

        for (int index = 0; index < count; index++) {
            Object* candidate = objects[index];
            if (item != nullptr && item->pid == candidate->pid) {
                continue;
            }

            if (itemGetType(candidate) != ITEM_TYPE_WEAPON) {
                continue;
            }

            if (objectGetDistanceBetween(source, candidate) > aiMoveAp(source) + 1) {
                break;
            }

            int pathLength = 0;
            if (source->tile != candidate->tile) {
                pathLength = _make_path(source, source->tile, candidate->tile, nullptr, 0);
                if (pathLength == 0 || pathLength > aiMoveAp(source) + 1) {
                    continue;
                }
            }

            if (_ai_can_use_weapon(source, candidate, HIT_MODE_RIGHT_WEAPON_PRIMARY)
                && (!aiWeaponTakesAmmo(candidate)
                    || (aiCheckAmmo(candidate, source) && weaponHasAmmoForAttack(candidate, HIT_MODE_RIGHT_WEAPON_PRIMARY)))) {
                if (_ai_best_weapon(source, item, candidate, target) == candidate) {
                    item = candidate;
                    *distancePtr = pathLength;
                }
            }
        }

        objectListFree(objects);
    }

    if (aiLootingCorpses()) {
        return aiSearchBestWeaponInCorpses(source, item, target, inCorpsePtr, distancePtr);
    }

    return item;
}

// Whether the attacker can still attack from where it stands when it puts a
// gun or a throwing weapon away for a hand-to-hand [bestWeapon].
static bool aiCanAttackTargetWith(Object* bestWeapon, Object* handWeapon, Object* source, Object* target)
{
    if (weaponGetAttackTypeForHitMode(bestWeapon, HIT_MODE_RIGHT_WEAPON_PRIMARY) <= ATTACK_TYPE_MELEE) {
        if (weaponGetAttackTypeForHitMode(handWeapon, HIT_MODE_RIGHT_WEAPON_PRIMARY) >= ATTACK_TYPE_THROW) {
            if (!aiWeaponAttackInRange(source, bestWeapon, target)) {
                return false;
            }
        }
    }
    return true;
}

// sfall-E: `AISearchBestWeaponOnBeginAttack`. Once, as the NPC begins its
// attack, it takes the best weapon of its inventory in hand, or one lying
// beside it; with TakeBetterWeapons one anywhere it can walk to.
static HitMode aiSearchBestWeaponOnBeginAttack(Object* source, Object* target, Object** weaponPtr, HitMode hitMode)
{
    Object* handWeapon = *weaponPtr;
    Object* bestWeapon = handWeapon;

    int index = -1;
    while (true) {
        Object* item = inventoryFindByType(source, ITEM_TYPE_WEAPON, &index);
        if (item == nullptr) {
            break;
        }

        if (handWeapon != nullptr && handWeapon->pid == item->pid) {
            continue;
        }

        if (source->data.critter.combat.ap < aiWeaponApCost(source, item, HIT_MODE_RIGHT_WEAPON_PRIMARY)
            || !_ai_can_use_weapon(source, item, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
            continue;
        }

        if (!aiWeaponTakesAmmo(item)
            || weaponGetAttackTypeForHitMode(item, HIT_MODE_RIGHT_WEAPON_PRIMARY) == ATTACK_TYPE_THROW
            || weaponHasAmmoForAttack(item, HIT_MODE_RIGHT_WEAPON_PRIMARY)
            || aiCritterHasAmmo(source, item) != 0) {
            if (!_combat_safety_invalidate_weapon(source, item, HIT_MODE_RIGHT_WEAPON_PRIMARY, target, nullptr)) {
                bestWeapon = _ai_best_weapon(source, bestWeapon, item, target);
            }
        }
    }

    if (handWeapon != bestWeapon) {
        bestWeapon = aiCheckWeaponSkill(source, handWeapon, bestWeapon);
        if (handWeapon != nullptr && handWeapon != bestWeapon && !aiCanAttackTargetWith(bestWeapon, handWeapon, source, target)) {
            bestWeapon = handWeapon;
        }
    }

    if (source->data.critter.combat.ap >= kPickupActionPoints
        && critterGetBodyType(source) == BODY_TYPE_BIPED
        && !critterIsEncumbered(source)) {
        AttackType handAttackType = handWeapon != nullptr ? weaponGetAttackTypeForHitMode(handWeapon, hitMode) : ATTACK_TYPE_NONE;

        // Hand-to-hand: nothing is picked up when the target can be reached
        // and hit this turn.
        bool search = true;
        if (handWeapon != nullptr && handAttackType <= ATTACK_TYPE_MELEE) {
            int pathLength = _make_path(source, source->tile, target->tile, nullptr, 0);
            if (pathLength != 0 && aiApAfterMove(source, pathLength) >= weaponGetActionPointCost(source, hitMode, false)) {
                search = false;
            }
        }

        if (search) {
            bool inCorpse = false;
            int distance = -1;
            Object* groundWeapon = aiSearchBestWeaponOnGround(source, bestWeapon, target, &inCorpse, &distance);

            bool retrieve = groundWeapon != bestWeapon
                && (aiContentSetting("take_better_weapons", 0) > 0 || distance <= 1)
                && groundWeapon != nullptr
                && (bestWeapon == nullptr || groundWeapon->pid != bestWeapon->pid);

            // With a gun in hand: only when a shot can still follow.
            if (retrieve && handAttackType == ATTACK_TYPE_RANGED) {
                int actionPoints = aiApAfterMove(source, distance) - kPickupActionPoints;
                if (actionPoints <= 0 || actionPoints < aiWeaponApCost(source, handWeapon, hitMode)) {
                    retrieve = false;
                }
            }

            if (retrieve && aiCheckWeaponSkill(source, bestWeapon, groundWeapon) != groundWeapon) {
                retrieve = false;
            }

            if (retrieve) {
                debugPrint("\n[AI] Try pickup item pid: %d AP: %d", groundWeapon->pid, source->data.critter.combat.ap);

                Object* retrieved = inCorpse
                    ? aiRetrieveCorpseItem(source, groundWeapon)
                    : _ai_retrieve_object(source, groundWeapon);
                if (retrieved != nullptr && retrieved->pid == groundWeapon->pid) {
                    // Without the action points to use it, it is only picked up.
                    if (handWeapon == nullptr || source->data.critter.combat.ap >= aiWeaponApCost(source, retrieved, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
                        bestWeapon = retrieved;
                    } else {
                        bestWeapon = nullptr;
                    }
                }
            }
        }
    }

    if (bestWeapon != nullptr && (handWeapon == nullptr || handWeapon->pid != bestWeapon->pid)) {
        debugPrint("\n[AI] Wield best weapon pid: %d AP: %d", bestWeapon->pid, source->data.critter.combat.ap);
        inventoryEquip(source, bestWeapon, HAND_RIGHT);
        _combat_turn_run();
        if (critterGetItem2(source) == bestWeapon) {
            *weaponPtr = bestWeapon;
            hitMode = _ai_pick_hit_mode(source, bestWeapon, target);
        }
    }

    return hitMode;
}

// --- the attack ---

// sfall-E: `AICombat::combat_check_bad_shot`. The original check in another
// order: no ammo comes before out of range, out of range before not enough
// action points; and an attacker without action points is told apart.
static int aiCheckBadShot(Object* source, Object* target, HitMode hitMode)
{
    if (source->data.critter.combat.ap <= 0) {
        return kBadShotNoActionPoints;
    }

    if (target != nullptr && aiIsDead(target)) {
        return COMBAT_BAD_SHOT_ALREADY_DEAD;
    }

    Object* weapon = critterGetWeaponForHitMode(source, hitMode);
    if (weapon != nullptr) {
        Dam results = source->data.critter.combat.results;
        if ((results & DAM_CRIP_ARM_ANY) != DAM_NONE && weaponIsTwoHanded(weapon)) {
            return COMBAT_BAD_SHOT_ARM_CRIPPLED;
        }

        if ((results & DAM_CRIP_ARM_LEFT) != DAM_NONE && (results & DAM_CRIP_ARM_RIGHT) != DAM_NONE) {
            return COMBAT_BAD_SHOT_BOTH_ARMS_CRIPPLED;
        }

        if (ammoGetCapacity(weapon) > 0 && !weaponHasAmmoForAttack(weapon, hitMode)) {
            return COMBAT_BAD_SHOT_NO_AMMO;
        }
    }

    int distance = target != nullptr ? objectGetDistanceBetween(source, target) : 1;
    int range = weaponGetRange(source, hitMode);
    if (distance > range) {
        return COMBAT_BAD_SHOT_OUT_OF_RANGE;
    }

    if (weaponGetActionPointCost(source, hitMode, false) > source->data.critter.combat.ap) {
        return COMBAT_BAD_SHOT_NOT_ENOUGH_AP;
    }

    if (target != nullptr && range > 1 && _combat_is_shot_blocked(source, source->tile, target->tile, target, nullptr)) {
        return COMBAT_BAD_SHOT_AIM_BLOCKED;
    }

    return COMBAT_BAD_SHOT_OK;
}

// Whether the attacker could shoot at once, action points aside.
static bool aiCanShootFromHere(Object* source, Object* target, HitMode hitMode)
{
    Object* weapon = critterGetWeaponForHitMode(source, hitMode);
    if (weapon != nullptr) {
        Dam results = source->data.critter.combat.results;
        if ((results & DAM_CRIP_ARM_ANY) != DAM_NONE && weaponIsTwoHanded(weapon)) {
            return false;
        }

        if ((results & DAM_CRIP_ARM_LEFT) != DAM_NONE && (results & DAM_CRIP_ARM_RIGHT) != DAM_NONE) {
            return false;
        }

        if (ammoGetCapacity(weapon) > 0 && !weaponHasAmmoForAttack(weapon, hitMode)) {
            return false;
        }
    }

    int range = weaponGetRange(source, hitMode);
    if (objectGetDistanceBetween(source, target) > range) {
        return false;
    }

    return range <= 1 || !_combat_is_shot_blocked(source, source->tile, target->tile, target, nullptr);
}

// sfall-E: `AICheckAttack` (0x42A92F), in place of the bad shot check of
// `_ai_try_attack`. On the first try the attacker takes its best weapon;
// close to the target it bursts if that is safe, far from it it saves a
// burst it has little ammo for; and bursting from a few hexes it first steps
// up to the target.
int aiSmartCheckAttack(Object* attacker, Object* defender, Object** weaponPtr, HitMode* hitModePtr, int attempt, int safeDistance, bool weaponSwitched)
{
    if (attempt == 0 && safeDistance == 0 && !weaponSwitched) {
        *hitModePtr = aiSearchBestWeaponOnBeginAttack(attacker, defender, weaponPtr, *hitModePtr);
    }

    Object* weapon = *weaponPtr;
    int distance = objectGetDistanceBetween(attacker, defender) - 1;
    int intelligence = critterGetStat(attacker, STAT_INTELLIGENCE);
    bool easy = settings.preferences.combat_difficulty == COMBAT_DIFFICULTY_EASY;
    bool hasBurst = weapon != nullptr && weaponGetAnimationForHitMode(weapon, HIT_MODE_RIGHT_WEAPON_SECONDARY) == ANIM_FIRE_BURST;

    bool forceBurst = false;
    if (attempt == 0 && !easy && *hitModePtr == HIT_MODE_RIGHT_WEAPON_PRIMARY && distance <= 3) {
        if (hasBurst && !aiIsBurstDisabled(attacker)) {
            if (intelligence <= 3 || !_combat_safety_invalidate_weapon(attacker, weapon, HIT_MODE_RIGHT_WEAPON_SECONDARY, defender, nullptr)) {
                forceBurst = true;
                *hitModePtr = HIT_MODE_RIGHT_WEAPON_SECONDARY;
            }
        }
    }

    if (!forceBurst && *hitModePtr == HIT_MODE_RIGHT_WEAPON_SECONDARY && distance >= 10 && intelligence > 5 && hasBurst) {
        if (ammoGetQuantity(weapon) - weaponGetBurstRounds(weapon) <= 5 || aiCritterHasAmmo(attacker, weapon) <= 5) {
            *hitModePtr = HIT_MODE_RIGHT_WEAPON_PRIMARY;
        }
    }

    int reason = aiCheckBadShot(attacker, defender, *hitModePtr);

    if (reason == COMBAT_BAD_SHOT_OK && *hitModePtr == HIT_MODE_RIGHT_WEAPON_SECONDARY && !easy && safeDistance == 0) {
        if (intelligence > 5 && distance > 0 && distance <= 5 && aiGetPacket(attacker)->distance != DISTANCE_SNIPE && hasBurst) {
            int cost = aiWeaponApCost(attacker, weapon, *hitModePtr);
            int moveDistance = aiMoveAp(attacker) - cost;
            if (moveDistance > 0) {
                // With a good chance to hit, action points are kept for more
                // attacks.
                if (moveDistance >= cost && _determine_to_hit(attacker, defender, HIT_LOCATION_UNCALLED, *hitModePtr) >= 70) {
                    moveDistance %= cost;
                }

                if (moveDistance > 0) {
                    _ai_move_steps_closer(attacker, defender, moveDistance, false, AI_MOVE_CLOSER_IGNORE_STAY_CLOSE);
                }
            }
        }
    }

    return reason;
}

// sfall-E: `AICheckResultAfterAttack` (0x42AE40, 0x42AE7F), after an attack
// that left too few action points for another one like it: the attacker
// changes the attack mode, takes another weapon, or steps up and punches.
int aiSmartCheckAttackResult(Object* attacker, Object* defender, Object** weaponPtr, HitMode* hitModePtr)
{
    if (attacker->data.critter.combat.ap <= 0) {
        return AI_SMART_ATTACK_NO_ACTION_POINTS;
    }

    if (aiIsDead(defender)) {
        return AI_SMART_ATTACK_TARGET_DEAD;
    }

    if (*hitModePtr >= HIT_MODE_PUNCH) {
        return AI_SMART_ATTACK_DEFAULT;
    }

    if (critterGetBodyType(attacker) == BODY_TYPE_QUADRUPED && ProtoId(attacker) != CritterProtoTypeId::Goris) {
        return AI_SMART_ATTACK_DEFAULT;
    }

    int distance = std::max(objectGetDistanceBetween(attacker, defender) - 1, 0);
    int punchCost = weaponGetActionPointCost(attacker, HIT_MODE_PUNCH, false);
    Object* handItem = critterGetItem2(attacker);

    // The weapon was lost in the attack.
    if (*weaponPtr != nullptr && handItem == nullptr) {
        if (distance >= 3 || punchCost > aiApAfterMove(attacker, distance)) {
            return AI_SMART_ATTACK_LOST_WEAPON;
        }
    }

    if (handItem != nullptr) {
        HitMode hitMode = _ai_pick_hit_mode(attacker, handItem, defender);
        if (hitMode != *hitModePtr) {
            *hitModePtr = hitMode;
            return AI_SMART_ATTACK_RETRY;
        }

        Object* otherWeapon = aiFindSafeWeaponAttack(attacker, defender, handItem, &hitMode);
        if (otherWeapon != nullptr) {
            inventoryEquip(attacker, otherWeapon, HAND_RIGHT);
            *hitModePtr = hitMode;
            *weaponPtr = otherWeapon;
            _combat_turn_run();
            return AI_SMART_ATTACK_RETRY;
        }
    }

    if (distance > 0 && distance <= 2 && aiApAfterMove(attacker, distance) >= punchCost) {
        if (_ai_move_steps_closer(attacker, defender, distance, false, AI_MOVE_CLOSER_IGNORE_STAY) == -1) {
            return AI_SMART_ATTACK_DEFAULT;
        }

        *hitModePtr = HIT_MODE_PUNCH;
        *weaponPtr = nullptr;
        return AI_SMART_ATTACK_RETRY;
    }

    return AI_SMART_ATTACK_DEFAULT;
}

// sfall-E: `AIBadToHit` (0x42ABA8, 0x42ACE5), when the chance to hit the
// target is under the packet's `min_to_hit` at any range. Fallout 2 runs
// away; here the attacker looks for a target it can hit, runs only from a
// much stronger one that is after it, and else attacks anyway.
int aiSmartBadToHit(Object* attacker, Object* defender, HitMode hitMode, Object** newDefenderPtr)
{
    gAttacker.hitMode = hitMode;

    Object* newTarget = aiSmartFindTarget(attacker, AI_TARGET_CHECK_BAD_TO_HIT);
    if (newTarget != nullptr && newTarget != defender) {
        *newDefenderPtr = newTarget;
        return AI_SMART_BAD_TO_HIT_NEW_TARGET;
    }

    if (aiInfoGetLastTarget(defender) == attacker && _combatai_rating(defender) > _combatai_rating(attacker) * 2) {
        attacker->data.critter.combat.maneuver |= CRITTER_MANEUVER_RETARGET;
        return AI_SMART_BAD_TO_HIT_FLEE;
    }

    return AI_SMART_BAD_TO_HIT_ATTACK;
}

// sfall-E: `AIMoveStepToAttackTile` (0x42ABD7), for a target out of the
// weapon's range: the attacker goes only as near as it has to, keeping
// action points for the attack, and nearer when its chance from there is
// under 50%. False leaves it to `_ai_move_steps_closer`.
bool aiSmartMoveToAttackTile(Object* attacker, Object* defender, HitMode* hitModePtr)
{
    if (aiGetPacket(attacker)->distance == DISTANCE_STAY) {
        return false;
    }

    Object* handItem = critterGetItem2(attacker);
    if (handItem == nullptr) {
        return false;
    }

    HitMode hitMode = *hitModePtr;

    int range = weaponGetRange(attacker, hitMode);
    if (range <= 1) {
        return false;
    }

    int cost = weaponGetActionPointCost(attacker, hitMode, false);
    int distanceToMove = objectGetDistanceBetween(attacker, defender) - range;
    int actionPoints = aiApAfterMove(attacker, distanceToMove);
    if (cost > actionPoints) {
        return false;
    }

    int remainingAp = actionPoints % cost;

    unsigned char rotations[kPathfinderMaxPathLength];
    int pathLength = _make_path(attacker, attacker->tile, defender->tile, rotations, 0);

    int tile;
    if (pathLength > 0) {
        tile = attacker->tile;
        for (int index = 0; index < distanceToMove; index++) {
            tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);
        }

        if (_determine_to_hit_from_tile(attacker, tile, defender, HIT_LOCATION_UNCALLED, hitMode) < 50) {
            int start = distanceToMove;
            distanceToMove = std::min(distanceToMove + remainingAp, pathLength);
            for (int index = start; index < distanceToMove; index++) {
                tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);
            }
        }
    } else {
        // No way to the target itself: a hex at shooting distance on the
        // line to it, or beside that.
        int rotation = tileGetRotationTo(attacker->tile, defender->tile);
        tile = tileGetTileInDirection(attacker->tile, static_cast<Rotation>(rotation), distanceToMove);

        int candidate = tile;
        int candidateRotation = rotation;
        for (int attempt = 0; _obj_blocking_at(attacker, candidate, attacker->elevation) != nullptr; attempt++) {
            if (attempt == 2) {
                return false;
            }

            candidateRotation = attempt == 0 ? (rotation + 1) % ROTATION_COUNT : (rotation + 5) % ROTATION_COUNT;
            if (remainingAp <= 0) {
                candidateRotation = (candidateRotation + 3) % ROTATION_COUNT;
            }
            candidate = tileGetTileInDirection(tile, static_cast<Rotation>(candidateRotation), 1);
        }
        tile = candidate;

        pathLength = _make_path(attacker, attacker->tile, tile, nullptr, 0);
        if (pathLength == 0) {
            return false;
        }

        if (pathLength - distanceToMove > remainingAp) {
            return false;
        }

        distanceToMove = pathLength;
    }

    if (tileDistanceBetween(defender->tile, tile) > 1) {
        if (objectGetDistanceBetweenTiles(attacker, tile, defender, defender->tile) > range
            || _combat_is_shot_blocked(attacker, tile, defender->tile, defender, nullptr)) {
            return false;
        }
    }

    debugPrint("\n[AI] %s: Attack out of range. Move to tile for attack.", critterGetName(attacker));

    if (aiMoveToTile(attacker, tile, distanceToMove) != 0) {
        return false;
    }

    *hitModePtr = _ai_pick_hit_mode(attacker, handItem, defender);
    return true;
}

// The object in the way of a shot from [tile] at [target], no friend of
// [source] counted as cover: null when the hex is good to shoot from.
static Object* aiShotObstacleFromTile(Object* source, Object* target, int tile)
{
    Object* obstacle = nullptr;
    _make_straight_path_func(target, target->tile, tile, nullptr, &obstacle, 32, _obj_shoot_blocking_at);
    return combatShootAndFriendlyInLineOfFire(obstacle, tile, source->data.critter.combat.team);
}

// sfall-E: `AISearchTileForShoot` (0x42AC55), for a blocked shot: the
// attacker walks along its path to the target to the first hex it can shoot
// from, and on from there while its chance is poor. False leaves it to
// `_ai_move_steps_closer`.
bool aiSmartMoveToShootTile(Object* attacker, Object* defender, HitMode* hitModePtr)
{
    AiPacket* ai = aiGetPacket(attacker);
    if (ai->distance == DISTANCE_STAY) {
        return false;
    }

    Object* handItem = critterGetItem2(attacker);
    if (handItem == nullptr || weaponGetAttackTypeForHitMode(handItem, *hitModePtr) <= ATTACK_TYPE_MELEE) {
        return false;
    }

    int shotCost = weaponGetActionPointCost(attacker, *hitModePtr, false);
    int moveAp = aiMoveAp(attacker) - shotCost;
    if (moveAp <= 0) {
        return false;
    }

    unsigned char rotations[kPathfinderMaxPathLength];
    int pathLength = _make_path(attacker, attacker->tile, defender->tile, rotations, 0);
    if (pathLength == 0) {
        return false;
    }

    pathLength = std::min(pathLength, moveAp);
    moveAp = pathLength;

    int shotTile = -1;
    int distance = 0;

    int tile = attacker->tile;
    for (int index = 0; index < pathLength; index++) {
        tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);

        Object* obstacle = aiShotObstacleFromTile(attacker, defender, tile);
        if (obstacle == nullptr) {
            shotTile = tile;
            distance = index + 1;
            break;
        }

        // A friend in the line of fire: the hex will do if nothing better
        // follows and the shot gets past the friend.
        if (FrmId(obstacle).objectType() == OBJ_TYPE_CRITTER
            && !_combat_is_shot_blocked(obstacle, obstacle->tile, tile, nullptr, nullptr)) {
            shotTile = tile;
            distance = index + 1;
        }
    }

    if (shotTile == -1) {
        return false;
    }

    if (moveAp > distance
        && ai->distance != DISTANCE_SNIPE
        && ai->disposition != kPacketDispositionCoward
        && _determine_to_hit_from_tile(attacker, shotTile, defender, HIT_LOCATION_UNCALLED, *hitModePtr) < 50) {
        int spareAp = moveAp - distance;
        int attacks = spareAp / shotCost;
        int stepAp = spareAp % shotCost;

        int newTile = shotTile;
        int newDistance = distance;
        tile = shotTile;
        for (int index = distance; stepAp > 0 && index < pathLength; index++, stepAp--) {
            tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);

            if (aiShotObstacleFromTile(attacker, defender, tile) == nullptr) {
                newTile = tile;
                newDistance = index + 1;

                // Still a poor chance: an attack is given up for more steps.
                if (attacks > 0 && _determine_to_hit_from_tile(attacker, newTile, defender, HIT_LOCATION_UNCALLED, *hitModePtr) < 25) {
                    attacks--;
                    stepAp += shotCost;
                }
            }
        }

        shotTile = newTile;
        distance = newDistance;
    }

    debugPrint("\n[AI] %s: Move to tile for shot.", critterGetName(attacker));

    if (aiMoveToTile(attacker, shotTile, distance) != 0) {
        return false;
    }

    *hitModePtr = _ai_pick_hit_mode(attacker, handItem, defender);
    return true;
}

// sfall-E: `ai_called_shot_hook` (0x42A6BF). Within five hexes of the target
// an attacker whose `called_freq` is 100 or less also aims every other time.
bool aiSmartCalledShotUpClose(Object* attacker, Object* defender, int calledFreq)
{
    if (calledFreq > 100) {
        return false;
    }

    if (objectGetDistanceBetween(attacker, defender) > 5) {
        return false;
    }

    return randomBetween(1, 2) == 1;
}

// --- targets ---

// sfall-E: `RevertTarget`. With no target found, or a worse one, the
// attacker takes the one remembered by the search, or the one it had.
static Object* aiRevertTarget(Object* source, Object* target)
{
    if (gRememberTarget != nullptr) {
        if (target != nullptr && target != gRememberTarget) {
            int hit1 = _determine_to_hit_no_range(source, target, HIT_LOCATION_UNCALLED, HIT_MODE_RIGHT_WEAPON_PRIMARY, nullptr);
            int hit2 = _determine_to_hit_no_range(source, gRememberTarget, HIT_LOCATION_UNCALLED, HIT_MODE_RIGHT_WEAPON_PRIMARY, nullptr);
            int distance1 = objectGetDistanceBetween(source, target);
            int distance2 = objectGetDistanceBetween(source, gRememberTarget);
            if (hit1 < hit2 && distance1 > distance2) {
                target = gRememberTarget;
            }
        } else {
            target = gRememberTarget;
        }
        gRememberTarget = nullptr;
    } else if (target == nullptr) {
        target = source->data.critter.combat.whoHitMe;
    }

    return target;
}

// sfall-E: `CheckAttackerTarget` (TryToFindTargets). Whether the attacker
// does badly against its current target and should look for another.
static bool aiShouldChangeTarget(Object* source, Object* target)
{
    int distance = objectGetDistanceBetween(source, target);
    if (distance <= 1) {
        if (_determine_to_hit(source, target, HIT_LOCATION_UNCALLED, HIT_MODE_RIGHT_WEAPON_PRIMARY) >= 50) {
            return false;
        }
    }

    bool shotBlocked = _combat_is_shot_blocked(source, source->tile, target->tile, target, nullptr);
    int pathToTarget = _make_path(source, source->tile, target->tile, nullptr, 0);
    if (shotBlocked && pathToTarget == 0) {
        return true;
    }

    AiPacket* ai = aiGetPacket(source);
    if (shotBlocked && pathToTarget >= 5) {
        int dispositionDistance = distance;
        if (ai->disposition == kPacketDispositionDefensive) {
            pathToTarget += 5;
            dispositionDistance += 5;
        } else if (ai->disposition == kPacketDispositionAggressive) {
            // The aggressive never give up a target they can walk to.
            pathToTarget = 1;
        } else if (ai->disposition == kPacketDispositionBerserk) {
            pathToTarget /= 2;
            dispositionDistance -= 5;
        }

        Object* enemy = _ai_find_nearest_team(source, target, 1);
        if (enemy != nullptr && enemy != target) {
            if (objectGetDistanceBetween(source, enemy) <= 1) {
                return true;
            }

            int path = _make_path(source, source->tile, enemy->tile, nullptr, 0);
            if (path > 0 && path < pathToTarget) {
                return true;
            }
        }

        if (dispositionDistance >= 10 && pathToTarget >= aiMoveAp(source) * 2) {
            return true;
        }
    } else if (!shotBlocked) {
        Object* handItem = critterGetItem2(source);
        if (handItem == nullptr) {
            return pathToTarget == 0;
        }

        if (itemGetType(handItem) == ITEM_TYPE_WEAPON) {
            HitMode hitMode = _ai_pick_hit_mode(source, handItem, target);
            int range = weaponGetRange(source, hitMode);
            if (range == 1 && pathToTarget == 0) {
                return true;
            }

            int shortBy = distance - range;
            if (shortBy > 0) {
                if (ai->disposition == kPacketDispositionCoward && shortBy > randomBetween(8, 12)) {
                    return true;
                }

                if (aiApAfterMove(source, shortBy) < weaponGetActionPointCost(source, hitMode, false)) {
                    return true;
                }
            }
        }
    }

    return _determine_to_hit(source, target, HIT_LOCATION_UNCALLED, HIT_MODE_RIGHT_WEAPON_PRIMARY) <= 30;
}

// sfall-E: `CombatCheckBadShotLite`. Whether [target] can be attacked from
// here, leaving action points and ammo aside.
static int aiCheckBadShotLite(Object* source, Object* target)
{
    if (aiIsDead(target)) {
        return COMBAT_BAD_SHOT_ALREADY_DEAD;
    }

    Object* item = critterGetItem2(source);
    if (item == nullptr) {
        return COMBAT_BAD_SHOT_OK;
    }

    Dam results = source->data.critter.combat.results;
    if ((results & DAM_CRIP_ARM_LEFT) != DAM_NONE && (results & DAM_CRIP_ARM_RIGHT) != DAM_NONE) {
        return COMBAT_BAD_SHOT_BOTH_ARMS_CRIPPLED;
    }

    HitMode hitMode = _ai_pick_hit_mode(source, item, target);
    int range = weaponGetRange(source, hitMode);
    if (range > 1) {
        if (weaponGetAttackTypeForHitMode(item, hitMode) < ATTACK_TYPE_THROW) {
            return COMBAT_BAD_SHOT_OK;
        }

        if (_combat_is_shot_blocked(source, source->tile, target->tile, target, nullptr)) {
            return COMBAT_BAD_SHOT_AIM_BLOCKED;
        }
    }

    return range >= objectGetDistanceBetween(source, target) ? COMBAT_BAD_SHOT_OK : COMBAT_BAD_SHOT_OUT_OF_RANGE;
}

// sfall-E: `AICombatCheckBadShot`. Nonzero rejects [target].
static int aiTargetBadShot(Object* source, Object* target, int type)
{
    if (type == 0) {
        return _combat_check_bad_shot(source, target, HIT_MODE_RIGHT_WEAPON_PRIMARY, false);
    }

    int reason = aiCheckBadShotLite(source, target);

    if ((type & AI_TARGET_CHECK_ALLOW_OUT_OF_RANGE) != 0 && reason == COMBAT_BAD_SHOT_OUT_OF_RANGE) {
        return COMBAT_BAD_SHOT_OK;
    }

    if ((type & AI_TARGET_CHECK_REMEMBER) != 0
        && gRememberTarget == nullptr
        && (reason == COMBAT_BAD_SHOT_OUT_OF_RANGE || reason == COMBAT_BAD_SHOT_AIM_BLOCKED)) {
        gRememberTarget = target;
    }

    if (reason == COMBAT_BAD_SHOT_OK) {
        if ((type & AI_TARGET_CHECK_RETARGET) != 0) {
            if (_determine_to_hit_no_range(source, target, HIT_LOCATION_UNCALLED, HIT_MODE_RIGHT_WEAPON_PRIMARY, nullptr) <= 30) {
                return 1;
            }
        } else if ((type & AI_TARGET_CHECK_BAD_TO_HIT) != 0) {
            if (_determine_to_hit_no_range(source, target, HIT_LOCATION_UNCALLED, gAttacker.hitMode, nullptr) < aiGetPacket(source)->min_to_hit) {
                return 1;
            }
        }
    }

    return reason;
}

// sfall-E: `AISearchTarget::AIDangerSource`, its `ai_danger_source`.
static Object* aiSmartFindTarget(Object* source, int type)
{
    Object* targets[4] = { nullptr, nullptr, nullptr, nullptr };

    bool ignoreFleeing = false;
    bool isPartyMember = objectIsPartyMember(source);

    AiPacket* ai = aiGetPacket(source);
    AttackWho attackWho = isPartyMember || aiContentSetting("npc_attack_who_fix", 0) != 0
        ? ai->attack_who
        : ATTACK_WHO_INVALID;

    bool findNewTargets = false;

    if (isPartyMember) {
        if (ai->distance != DISTANCE_CHARGE) {
            ignoreFleeing = ai->disposition >= 0 && ai->disposition <= kPacketDispositionAggressive;
        }

        switch (attackWho) {
        case ATTACK_WHO_WHOMEVER_ATTACKING_ME: {
            Object* lastTarget = aiInfoGetLastTarget(gDude);
            if (lastTarget == nullptr) {
                lastTarget = gDude->data.critter.combat.whoHitMe;
            }

            if (lastTarget != nullptr
                && lastTarget->data.critter.combat.team != source->data.critter.combat.team
                && !(ignoreFleeing && critterIsFleeing(lastTarget))
                && _make_path(source, source->tile, lastTarget->tile, nullptr, 0) != 0
                && aiTargetBadShot(source, lastTarget, type) == 0) {
                return lastTarget;
            }

            debugPrint("\nai_danger_source: %s couldn't attack at target!  Picking alternate!", critterGetName(source));
            break;
        }
        case ATTACK_WHO_STRONGEST:
        case ATTACK_WHO_WEAKEST:
        case ATTACK_WHO_CLOSEST: {
            // The current target stays a candidate among the new ones.
            Object* whoHitMe = source->data.critter.combat.whoHitMe;
            targets[0] = whoHitMe != nullptr && !aiIsDead(whoHitMe) ? whoHitMe : aiNearestEnemy(source);
            findNewTargets = true;
            break;
        }
        default:
            break;
        }
    }

    if (!findNewTargets) {
        Object* whoHitMe = source->data.critter.combat.whoHitMe;
        if (whoHitMe != nullptr && whoHitMe != source) {
            bool refind = aiIsDead(whoHitMe);
            if (!refind && (attackWho == ATTACK_WHO_WHOMEVER || attackWho == ATTACK_WHO_INVALID)) {
                // NPCs, and party members set to whomever, keep their target;
                // TryToFindTargets looks at how they do against it,
                // ReFindTargets always looks again.
                if (aiContentSetting("try_to_find_targets", 1) > 0) {
                    if (!aiShouldChangeTarget(source, whoHitMe)) {
                        return whoHitMe;
                    }

                    debugPrint("\n[AI] I can't get at my target. Try picking alternate.");
                    if ((type & AI_TARGET_CHECK_BAD_TO_HIT) == 0) {
                        type |= AI_TARGET_CHECK_RETARGET;
                    }
                } else if (aiContentSetting("refind_targets", 0) == 0) {
                    return whoHitMe;
                }
                refind = true;
            }

            if (refind && whoHitMe->data.critter.combat.team != source->data.critter.combat.team) {
                targets[0] = _ai_find_nearest_team(source, whoHitMe, 1);
            }
        } else {
            targets[0] = aiNearestEnemy(source);
        }
    }

    Object* found[4] = { targets[0], nullptr, nullptr, nullptr };
    aiFindAttackers(source, found);
    for (int index = 1; index < 4; index++) {
        targets[index] = found[index];
    }

    if (ignoreFleeing) {
        for (int index = 0; index < 4; index++) {
            if (targets[index] != nullptr && critterIsFleeing(targets[index])) {
                targets[index] = nullptr;
            }
        }
    }

    switch (attackWho) {
    case ATTACK_WHO_STRONGEST:
        _ai_sort_list_strength(targets, 4);
        break;
    case ATTACK_WHO_WEAKEST:
        _ai_sort_list_weakness(targets, 4);
        break;
    default:
        _ai_sort_list_distance(targets, 4, source);
        break;
    }

    if ((type & AI_TARGET_CHECK_ALLOW_OUT_OF_RANGE) != 0) {
        type ^= AI_TARGET_CHECK_ALLOW_OUT_OF_RANGE | AI_TARGET_CHECK_REMEMBER;
    }

    for (int index = 0; index < 4; index++) {
        Object* candidate = targets[index];
        if (candidate == nullptr) {
            continue;
        }

        if (isWithinPerceptionDetailed(source, candidate, PERCEPTION_AI_TARGET) == PERCEPTION_OUT_OF_RANGE) {
            debugPrint("\n[AI] ai_danger_source: I don't see (%s) target! Picking alternate!", critterGetName(candidate));
            targets[index] = nullptr;
            continue;
        }

        if (_make_path(source, source->tile, candidate->tile, nullptr, 0) == 0
            || aiTargetBadShot(source, candidate, type) != 0) {
            debugPrint("\n[AI] ai_danger_source: I couldn't get (%s) target!", critterGetName(candidate));
            continue;
        }

        return candidate;
    }

    // None chosen: one the attacker could walk to but for the critters in
    // the way.
    for (int index = 0; index < 4; index++) {
        Object* candidate = targets[index];
        if (candidate != nullptr && pathfinderFindPath(source, source->tile, candidate->tile, nullptr, 0, aiPathBlockingAt) != 0) {
            debugPrint("\n[AI] ai_danger_source: I get block target (%s).", critterGetName(candidate));
            return candidate;
        }
    }

    return nullptr;
}

// sfall-E: `AIDangerSource_Extended`, in place of `_ai_danger_source`. An
// unarmed critter is judged with the best weapon of its inventory in hand.
Object* aiSmartDangerSource(Object* source, int type)
{
    if (source == nullptr) {
        return nullptr;
    }

    Object* weapon = nullptr;
    if (critterGetItem2(source) == nullptr) {
        weapon = aiInventoryWeapon(source, true, false);
        if (weapon != nullptr) {
            weapon->flags |= OBJECT_IN_RIGHT_HAND;
        }
    }

    Object* target = aiSmartFindTarget(source, type);

    if (weapon != nullptr) {
        weapon->flags &= ~OBJECT_IN_RIGHT_HAND;
    }

    return target;
}

// --- the turn ---

// Whether anybody still fighting is after one of [source]'s team.
static bool aiEnemiesAreAfterTeam(Object* source)
{
    Object** combatants;
    int count = combatGetCombatants(&combatants);
    for (int index = 0; index < count; index++) {
        Object* critter = combatants[index];
        CritterCombatData* combatData = &(critter->data.critter.combat);

        if (aiIsDead(critter) || (combatData->maneuver & CRITTER_MANEUVER_DISENGAGING) != CRITTER_MANEUVER_NONE) {
            continue;
        }

        if ((combatData->maneuver & CRITTER_MANUEVER_FLEEING) != CRITTER_MANEUVER_NONE
            && (combatData->maneuver & CRITTER_MANEUVER_RETARGET) == CRITTER_MANEUVER_NONE) {
            continue;
        }

        Object* target = combatData->whoHitMe;
        if (target != nullptr && target->data.critter.combat.team == source->data.critter.combat.team) {
            return true;
        }
    }
    return false;
}

// The distance to the nearer of the target and the last critter that
// attacked [source], which takes the target's place when it is the nearer.
// -1 with neither within two hexes.
static int aiTargetDistance(Object* source, Object** targetPtr)
{
    constexpr int kFar = 9999;

    int lastAttackerDistance = kFar;
    Object* lastAttacker = aiLastAttacker(source);
    if (lastAttacker != nullptr && lastAttacker != *targetPtr && aiIsActive(lastAttacker)) {
        lastAttackerDistance = objectGetDistanceBetween(source, lastAttacker);
    }

    int distance = *targetPtr != nullptr && aiIsActive(*targetPtr)
        ? objectGetDistanceBetween(source, *targetPtr)
        : kFar;

    if (distance >= 3 && lastAttackerDistance >= 3) {
        return -1;
    }

    if (distance >= lastAttackerDistance) {
        *targetPtr = lastAttacker;
        return lastAttackerDistance;
    }

    return distance;
}

// sfall-E: `GetMoveAwayDistaceFromTarget`. How far a man or a woman with a
// gun steps back at the end of the turn from a target that fights hand to
// hand; a coward goes as far as its action points take it.
static int aiMoveAwayDistance(Object* source, Object** targetPtr)
{
    AiPacket* ai = gAttacker.ai;
    if (gAttacker.killType > KILL_TYPE_WOMAN
        || ai->disposition == kPacketDispositionBerserk
        || ai->distance == DISTANCE_CHARGE) {
        return 0;
    }

    if (ai->disposition == kPacketDispositionCoward) {
        int distance = aiTargetDistance(source, targetPtr);
        if (distance == -1 || distance > 5) {
            return 0;
        }
        return source->data.critter.combat.ap;
    }

    if (source->data.critter.combat.ap >= 3) {
        return 0;
    }

    int distance = aiTargetDistance(source, targetPtr);
    if (distance == -1) {
        return 0;
    }

    Object* target = *targetPtr;
    Object* sourceWeapon = critterGetItem2(source);
    AttackType rightType = weaponGetAttackTypeForHitMode(sourceWeapon, _ai_pick_hit_mode(source, sourceWeapon, target));
    if (rightType <= ATTACK_TYPE_MELEE) {
        return 0;
    }

    Object* rightItem = critterGetItem2(target);
    Object* leftItem = nullptr;
    AttackType rightSecondaryType = ATTACK_TYPE_NONE;
    AttackType leftType = ATTACK_TYPE_NONE;
    AttackType leftSecondaryType = ATTACK_TYPE_NONE;

    if (rightItem == nullptr && target != gDude) {
        // An unarmed target that hits weakly isn't stepped away from.
        if (critterGetStat(target, STAT_MELEE_DAMAGE) * 2 < critterGetHitPoints(source) / 2) {
            return 0;
        }
    } else {
        if (rightItem != nullptr) {
            rightType = weaponGetAttackTypeForHitMode(rightItem, HIT_MODE_RIGHT_WEAPON_PRIMARY);
            if (rightType == ATTACK_TYPE_RANGED) {
                return 0;
            }
            rightSecondaryType = weaponGetAttackTypeForHitMode(rightItem, HIT_MODE_RIGHT_WEAPON_SECONDARY);
        }

        if (target == gDude) {
            leftItem = critterGetItem1(target);
            if (leftItem != nullptr) {
                leftType = weaponGetAttackTypeForHitMode(leftItem, HIT_MODE_LEFT_WEAPON_PRIMARY);
                if (leftType == ATTACK_TYPE_RANGED) {
                    return 0;
                }
                leftSecondaryType = weaponGetAttackTypeForHitMode(leftItem, HIT_MODE_LEFT_WEAPON_SECONDARY);
            } else if (rightItem == nullptr) {
                if (critterGetStat(target, STAT_MELEE_DAMAGE) * 4 < critterGetHitPoints(source) / 2) {
                    return 0;
                }
            }
        }
    }

    // As in sfall-E, with no weapon in the target's right hand the type left
    // in `rightType` is that of the attacker's own weapon.
    if (ai->disposition == kPacketDispositionAggressive) {
        // The aggressive don't step away from anything thrown.
        if (rightSecondaryType == ATTACK_TYPE_THROW || leftSecondaryType == ATTACK_TYPE_THROW
            || rightType == ATTACK_TYPE_THROW || leftType == ATTACK_TYPE_THROW) {
            return 0;
        }
    } else {
        // Nobody steps away from a grenade.
        if (rightItem != nullptr && rightType == ATTACK_TYPE_THROW && weaponGetDamageType(nullptr, rightItem) != DAMAGE_TYPE_NORMAL) {
            return 0;
        }

        if (leftItem != nullptr && leftType == ATTACK_TYPE_THROW && weaponGetDamageType(nullptr, leftItem) != DAMAGE_TYPE_NORMAL) {
            return 0;
        }
    }

    return 3 - distance;
}

// A hex behind scenery or a wall near [source] that [target] can't shoot
// at and [source] can walk to with [moveDistance] (sfall-E's
// `GetCoverBehindObjectTile`). The nearest such hex that is too far is kept
// in `gAttacker`.
static int aiCoverTileBehindObject(Object* source, Object* target, int radius, int moveDistance)
{
    struct Cover {
        int distance;
        Object* object;
    };
    std::vector<Cover> covers;

    for (int tile = std::max(source->tile - 200 * (radius + 1), 0); tile < std::min(source->tile + 200 * (radius + 1), 40000); tile++) {
        int distance = tileDistanceBetween(source->tile, tile);
        if (distance > radius + 1) {
            continue;
        }

        for (Object* object = objectFindFirstAtLocation(source->elevation, tile); object != nullptr; object = objectFindNextAtLocation()) {
            ObjectType objectType = ProtoId(object).objectType();
            if (objectType != OBJ_TYPE_WALL && objectType != OBJ_TYPE_SCENERY) {
                continue;
            }

            if (distance <= radius + ((object->flags & OBJECT_MULTIHEX) != OBJECT_NONE ? 1 : 0)) {
                covers.push_back({ distance, object });
            }
        }
    }

    std::stable_sort(covers.begin(), covers.end(), [](const Cover& a, const Cover& b) { return a.distance < b.distance; });

    std::vector<int> rejectedTiles;
    auto rejected = [&rejectedTiles](int tile) {
        return std::find(rejectedTiles.begin(), rejectedTiles.end(), tile) != rejectedTiles.end();
    };

    // With the target close, cover well away from it is looked for first.
    for (int extraDistance : { objectGetDistanceBetween(source, target) <= 3 ? 3 : 0, 0 }) {
        int objectTile = -1;
        for (const Cover& cover : covers) {
            Object* object = cover.object;
            if (object->tile == objectTile) {
                continue;
            }
            objectTile = object->tile;

            // The hex behind the object as the target sees it, or one beside
            // that.
            int centre = tileGetRotationTo(target->tile, object->tile);
            int turn = randomBetween(1, 2) == 2 ? 5 : 1;
            int near0 = (centre + turn) % ROTATION_COUNT;
            int near1 = (centre + (turn == 1 ? 5 : 1)) % ROTATION_COUNT;

            for (int step = 1; step < 3; step++) {
                int tile = -1;
                for (int rotation : { centre, near0, near1 }) {
                    int candidate = tileGetTileInDirection(object->tile, static_cast<Rotation>(rotation), step);
                    if (_obj_blocking_at(nullptr, candidate, object->elevation) == nullptr) {
                        tile = candidate;
                        break;
                    }
                }

                if (tile == -1 || rejected(tile)) {
                    continue;
                }

                // Nearer to the attacker than to the target.
                if (tileDistanceBetween(source->tile, tile) + extraDistance >= tileDistanceBetween(target->tile, tile)) {
                    if (extraDistance == 0) {
                        rejectedTiles.push_back(tile);
                    }
                    continue;
                }

                if (!_combat_is_shot_blocked(target, target->tile, tile, nullptr, nullptr)) {
                    rejectedTiles.push_back(tile);
                    continue;
                }

                int pathLength = _make_path(source, source->tile, tile, nullptr, 0);
                if (pathLength > 0) {
                    if (moveDistance >= pathLength) {
                        debugPrint("\n[AI] Cover: %s move to tile %d\n", objectGetName(object), tile);
                        gAttacker.coverTile = -1;
                        return tile;
                    }

                    if (gAttacker.coverTile == -1) {
                        gAttacker.coverTile = tile;
                        gAttacker.coverDistance = pathLength;
                    }
                }
                rejectedTiles.push_back(tile);
            }
        }

        if (extraDistance == 0) {
            break;
        }
    }

    return -1;
}

// sfall-E: `CheckCoverConditionAndGetTile`. An attacker with a gun takes
// cover from a target with a gun or a throwing weapon that can shoot at it.
static int aiCoverTile(Object* source, Object* target)
{
    if ((target->data.critter.combat.results & (DAM_KNOCKED_OUT | DAM_LOSE_TURN)) != DAM_NONE) {
        return -1;
    }

    Object* item = critterGetItem2(source);
    if (item == nullptr || weaponGetAttackTypeForHitMode(item, HIT_MODE_RIGHT_WEAPON_PRIMARY) != ATTACK_TYPE_RANGED) {
        return -1;
    }

    bool rangedTarget = false;
    if (target == gDude) {
        Object* leftItem = critterGetItem1(target);
        rangedTarget = leftItem != nullptr && aiIsGunOrThrowingWeapon(leftItem);
    }

    if (!rangedTarget) {
        Object* rightItem = critterGetItem2(target);
        if (rightItem == nullptr || !aiIsGunOrThrowingWeapon(rightItem)) {
            return -1;
        }
    }

    if (_combat_is_shot_blocked(target, target->tile, source->tile, source, nullptr)) {
        return -1;
    }

    // TACTICS (enemy_tactics): any hex the target has no clear shot at is
    // cover, not only the hexes behind scenery near by.
    if (aiEnemyTactics(source)) {
        return aiTacticsCoverTile(source, target, aiMoveAp(source), &gAttacker.coverTile, &gAttacker.coverDistance);
    }

    return aiCoverTileBehindObject(source, target, source->data.critter.combat.ap + 1, aiMoveAp(source));
}

// Cover is for humanoids that may move; for a charger only with the target
// near.
static bool aiCoverAllowed(Object* source, Object* target)
{
    AiPacket* ai = gAttacker.ai;
    return ai->distance != DISTANCE_STAY
        && gAttacker.isHumanoid()
        && !(ai->distance == DISTANCE_CHARGE && objectGetDistanceBetween(source, target) > gAttacker.maxAp);
}

// sfall-E: `ReTargetTileFromFriendlyFire`. Before attacking, the attacker
// steps one to three hexes aside when a friend stands in its line of fire.
static void aiRetargetTileFromFriendlyFire(Object* source, Object* target, bool checkActionPoints)
{
    if (checkActionPoints) {
        int cost = aiCurrentShootApCostAt(source, target);
        if (cost == -1 || cost >= source->data.critter.combat.ap) {
            return;
        }
    }

    int retargetTile = source->tile;

    if (weaponGetRange(source, HIT_MODE_RIGHT_WEAPON_PRIMARY) >= 2) {
        int cost = aiCurrentShootApCostAt(source, target);
        if (cost > source->data.critter.combat.ap - 1) {
            return;
        }

        Object* friendInLine = aiFriendlyFire(target, source);
        if (friendInLine != nullptr
            && (objectGetDistanceBetween(friendInLine, target) >= 2 || objectGetDistanceBetween(friendInLine, source) <= 2)) {
            int shotRotation = tileGetRotationTo(source->tile, target->tile);
            int turn = randomBetween(1, 2) > 1 ? 5 : 1;
            int range = 1;
            int checked = 0;

            while (true) {
                int tile = tileGetTileInDirection(source->tile, static_cast<Rotation>((shotRotation + turn) % ROTATION_COUNT), range);
                int pathLength = _make_path(source, source->tile, tile, nullptr, 1);
                if (pathLength > 0 && pathLength < aiMoveAp(source) - cost) {
                    if (aiFriendlyFireFromTile(target, source, tile) == nullptr) {
                        retargetTile = tile;
                        break;
                    }
                }

                if (++checked == 2) {
                    if (++range > 3) {
                        break;
                    }

                    if (cost > aiMoveAp(source) - range) {
                        break;
                    }
                    checked = 0;
                }

                turn = turn == 5 ? 1 : 5;
            }
        }
    }

    // The original retargeting comes second: it looks at the lines of fire
    // of the other attackers.
    if (retargetTile == source->tile) {
        if (_cai_retargetTileFromFriendlyFire(source, target, &retargetTile) == -1) {
            return;
        }
    }

    if (retargetTile != source->tile) {
        aiMoveToTile(source, retargetTile, source->data.critter.combat.ap);
    }
}

// sfall-E: `DistancePrefBeforeAttack`, in place of the distance preferences
// Fallout 2 applies before the attack.
static void aiDistancePrefBeforeAttack(Object* source, Object* target)
{
    AiPacket* ai = gAttacker.ai;

    if (ai->distance == DISTANCE_CHARGE) {
        if (objectGetDistanceBetween(source, target) > weaponGetRange(source, HIT_MODE_RIGHT_WEAPON_PRIMARY) / 2) {
            // Nearer, as far as leaves the action points for one attack.
            int distance = source->data.critter.combat.ap;
            int cost = aiCurrentShootApCost(source, HIT_MODE_RIGHT_WEAPON_PRIMARY);
            if (cost != -1 && distance > cost) {
                distance -= cost;
            }

            if (aiApAfterMove(source, distance) < cost) {
                return;
            }

            _ai_move_steps_closer(source, target, distance, true);
        }
    } else if (ai->distance == DISTANCE_SNIPE) {
        int distance = objectGetDistanceBetween(source, target);
        if (distance < 10 && aiLastTarget(target) == source) {
            // Back to ten hexes from a stronger target that attacks it,
            // unless the action points left after shooting will do that.
            bool move = _combatai_rating(source) + 10 < _combatai_rating(target);
            if (move) {
                int cost = aiCurrentShootApCost(source, HIT_MODE_RIGHT_WEAPON_PRIMARY);
                if (cost > 0) {
                    int freeAp = source->data.critter.combat.ap % cost;
                    if (freeAp > 0 && freeAp + distance - 1 >= 5) {
                        move = false;
                    }
                }
            }

            if (move) {
                _ai_move_away(source, target, 10);
            }
        }
    }
}

static void aiSetMoveBonusAp(Object* source)
{
    if (!gAttacker.isHumanoid()) {
        return;
    }

    int bonus;
    switch (settings.preferences.combat_difficulty) {
    case COMBAT_DIFFICULTY_EASY:
        bonus = 2;
        break;
    case COMBAT_DIFFICULTY_HARD:
        bonus = 6;
        break;
    default:
        bonus = 4;
        break;
    }

    source->data.critter.combat.ap += bonus;
    gAttacker.totalBonusAp += bonus;
    gAttacker.moveBonusAp = bonus;
}

static void aiRemoveMoveBonusAp(Object* source)
{
    if (gAttacker.moveBonusAp == 0) {
        return;
    }

    gAttacker.totalBonusAp -= gAttacker.moveBonusAp;
    source->data.critter.combat.ap = std::max(source->data.critter.combat.ap - gAttacker.moveBonusAp, 0);
    gAttacker.moveBonusAp = 0;
}

// How far from the player a party member with no target stays, by its
// distance setting.
static int aiPartyMemberDistance(int distance)
{
    static const int distances[DISTANCE_COUNT] = { 5, 10, 12, 8, 5000 };
    return distance >= 0 && distance < DISTANCE_COUNT ? distances[distance] : 6;
}

static Object* aiAllyWithTarget(Object* source)
{
    Object* ally = _ai_find_nearest_team_in_combat(source, source, 1);
    if (ally == nullptr && source->data.critter.combat.team == 0) {
        ally = gDude;
    }
    return ally;
}

// sfall-E: `CombatAI_Extended`, its `combat_ai`.
static void aiSmartTurn(Object* source, Object* target)
{
    AiPacket* ai = gAttacker.ai;
    CritterCombatData* combatData = &(source->data.critter.combat);
    Object* lastTarget = combatData->whoHitMe;
    int lastCombatAp = 0;

    // NPCRunAwayMode. Set before the drug check, which reads `min_hp`.
    if (aiContentSetting("npc_run_away_mode", 0) != 0 && ai->run_away_mode != RUN_AWAY_MODE_INVALID && !objectIsPartyMember(source)) {
        int maxHp = critterGetStat(source, STAT_MAXIMUM_HIT_POINTS);
        ai->min_hp = maxHp - maxHp * _cai_get_min_hp(ai) / 100;
        debugPrint("\n[AI] Calculated flee minHP for NPC");
    }

    debugPrint("\n[AI] %s: Flee MinHP: %d, CurHP: %d, AP: %d", critterGetName(source), ai->min_hp, critterGetStat(source, STAT_CURRENT_HIT_POINTS), combatData->ap);

    if ((combatData->maneuver & CRITTER_MANUEVER_FLEEING) != CRITTER_MANEUVER_NONE
        || (combatData->results & ai->hurt_too_much) != DAM_NONE) {
        if ((combatData->maneuver & CRITTER_MANEUVER_RETARGET) == CRITTER_MANEUVER_NONE) {
            debugPrint("\n[AI] %s FLEEING: I'm Hurt!", critterGetName(source));

            if (target == nullptr) {
                target = aiNearestEnemy(source);
            }

            if (objectGetDistanceBetween(source, gDude) <= ai->max_dist * 2) {
                _ai_run_away(source, target);
            }
            return;
        }

        // It ran from a target it couldn't hit; now it looks for a target
        // again.
        combatData->maneuver &= ~(CRITTER_MANUEVER_FLEEING | CRITTER_MANEUVER_RETARGET);
        combatData->whoHitMe = nullptr;
        target = nullptr;
    }

    // TACTICS (companion_tactics): a party member heals the player, and
    // steps out of the player's line of fire, before anything else.
    if (gAttacker.inDudeParty) {
        aiTacticsHealPlayer(source);
        aiTacticsCompanionStepOffLine(source);
    }

    bool enemyTactics = aiEnemyTactics(source);
    bool coverFirstChecked = false;

    Object* foundTarget = target;
    bool findTargetAfterKill = false;
    Object* moveAwayTarget = nullptr;
    int moveAwayDistance = 0;

    while (true) {
        // Drugs, while there is somebody to fight.
        if (_combatNumTurns == 0 || aiEnemiesAreAfterTeam(source)) {
            _ai_check_drugs(source);
        }

        if (critterGetStat(source, STAT_CURRENT_HIT_POINTS) < ai->min_hp) {
            debugPrint("\n[AI] %s FLEEING: I need DRUGS!", critterGetName(source));

            if (gAttacker.inDudeParty) {
                _ai_move_steps_closer(source, gDude, combatData->ap, false);
            } else {
                if (lastTarget == nullptr) {
                    lastTarget = aiNearestEnemy(source);
                }

                if (lastTarget != nullptr && objectGetDistanceBetween(source, lastTarget) <= 1) {
                    _ai_try_attack(source, lastTarget);
                }

                _ai_run_away(source, lastTarget);
                combatData->maneuver &= ~(CRITTER_MANEUVER_DISENGAGING | CRITTER_MANUEVER_FLEEING);
            }
            return;
        }

        if (combatData->ap <= 0) {
            return;
        }

        bool findTarget = target == nullptr;
        while (true) {
            if (findTarget) {
                foundTarget = aiSmartDangerSource(source, AI_TARGET_CHECK_ALLOW_OUT_OF_RANGE);
                target = aiRevertTarget(source, foundTarget);
            }

            if (target == nullptr || aiIsDead(target)) {
                target = nullptr;
                break;
            }

            // TACTICS (enemy_tactics): with a gun to reload or under half
            // its hit points, and no attack to make this turn, it goes to
            // cover in reach and ends its turn there.
            if (enemyTactics && !coverFirstChecked) {
                coverFirstChecked = true;
                if (aiCoverAllowed(source, target) && aiTacticsWantsCoverFirst(source, target)) {
                    int coverTile = aiCoverTile(source, target);
                    gAttacker.coverTile = -1;
                    if (coverTile != -1 && aiMoveToTile(source, coverTile, combatData->ap) == 0) {
                        if (combatData->ap > 0) {
                            aiTryReloadWeapon(source, critterGetItem2(source), nullptr);
                        }
                        return;
                    }
                }
            }

            // With a shot at hand: the place to shoot from.
            if (aiCanShootFromHere(source, target, HIT_MODE_RIGHT_WEAPON_PRIMARY)) {
                aiDistancePrefBeforeAttack(source, target);
                aiRetargetTileFromFriendlyFire(source, target, findTargetAfterKill);
            }

            if (_ai_try_attack(source, target) == AI_SMART_ATTACK_TARGET_DEAD) {
                if (target == gDude) {
                    return;
                }

                findTargetAfterKill = true;
                findTarget = true;
                continue;
            }

            if (aiIsDead(source)) {
                return;
            }

            findTargetAfterKill = false;
            break;
        }

        // A step back from a target that fights hand to hand. Here only
        // when no target was found: from whoever attacked last.
        moveAwayDistance = 0;
        moveAwayTarget = target;
        if (combatData->ap > 0) {
            moveAwayDistance = aiMoveAwayDistance(source, &moveAwayTarget);
            if (target == nullptr && moveAwayTarget != nullptr && moveAwayDistance != 0) {
                _ai_move_away(source, moveAwayTarget, moveAwayDistance);
            }
        }

        // The target is beyond twice the packet's `max_dist`.
        if (combatData->ap > 0 && target != nullptr && !aiIsDead(target) && objectGetDistanceBetween(source, target) > ai->max_dist * 2) {
            int perceptionRange = critterGetStat(source, STAT_PERCEPTION) * 5;
            if (!_ai_find_friend(source, perceptionRange, 5) && !gAttacker.inDudeParty) {
                Object* friendlyDead = aiInfoGetFriendlyDead(source);
                if (friendlyDead != nullptr) {
                    _ai_move_away(source, friendlyDead, combatData->ap);
                    aiInfoSetFriendlyDead(source, nullptr);
                } else {
                    combatData->maneuver |= CRITTER_MANEUVER_DISENGAGING;
                }
                return;
            }
        }

        // No target: a party member goes to the player, an NPC to the
        // nearest of its team that has one.
        if (target == nullptr) {
            if (!aiEnemiesAreAfterTeam(source)) {
                return;
            }

            Object* ally = aiAllyWithTarget(source);
            if (ally != nullptr) {
                int keepDistance = gAttacker.inDudeParty ? aiPartyMemberDistance(ai->distance) : 6;
                int distance = objectGetDistanceBetween(source, ally);
                if (distance > keepDistance) {
                    distance -= keepDistance;
                    _ai_move_steps_closer(source, ally, randomBetween(distance, distance + 3), false);
                } else if (!gAttacker.inDudeParty && ai->distance != DISTANCE_STAY) {
                    int tile = aiRandomTileAround(source, ally->tile, 5);
                    if (tile != -1) {
                        aiMoveToTile(source, tile, combatData->ap);
                    }
                }
            } else if (!gAttacker.inDudeParty
                && combatData->damageLastTurn > 0
                && combatData->whoHitMe != nullptr
                && !aiIsDead(combatData->whoHitMe)) {
                // Hit last turn by somebody it can't see, with none of its
                // team around.
                Object* friendlyDead = aiInfoGetFriendlyDead(source);
                if (friendlyDead != nullptr) {
                    int rc = _ai_move_away(source, friendlyDead, combatData->ap);
                    if (rc == -1 || objectGetDistanceBetween(source, friendlyDead) >= 10) {
                        aiInfoSetFriendlyDead(source, nullptr);
                    }
                } else {
                    debugPrint("\n[AI] %s: FLEEING: Somebody is shooting at me that I can't see!", critterGetName(source));
                    int distance = aiMoveAp(source);
                    int tile = aiRandomTileToMove(source, distance, distance);
                    if (tile != -1) {
                        aiRunToTile(source, tile, distance);
                    }
                }
            }
        }

        // No action points spent.
        if (combatData->ap == gAttacker.maxAp && ai->distance != DISTANCE_STAY) {
            if (foundTarget == nullptr) {
                Object* ally = aiAllyWithTarget(source);
                if (ally != nullptr) {
                    _ai_move_steps_closer(source, ally, objectGetDistanceBetween(source, ally), false);
                }
            } else if (!gAttacker.inDudeParty) {
                int distance = aiMoveAp(source);
                int tile = aiRandomTileToMove(source, distance / 2, distance);
                if (tile != -1) {
                    aiMoveToTile(source, tile, distance);
                }
            }
        }

        // Action points left for at least a punch: once more, with a new
        // target, as long as that spends some (what NPCsTryToSpendExtraAP
        // does for Fallout 2's AI).
        if (combatData->ap > 0) {
            debugPrint("\n[AI] %s had extra %d AP's.", critterGetName(source), combatData->ap);

            if (!findTargetAfterKill
                && combatData->ap >= weaponGetActionPointCost(source, HIT_MODE_PUNCH, false)
                && lastCombatAp != combatData->ap) {
                lastCombatAp = combatData->ap;
                lastTarget = target;
                debugPrint("\n[AI] try to spend extra %d AP's.", combatData->ap);
                target = nullptr;
                continue;
            }
        }

        break;
    }

    if (moveAwayTarget != nullptr) {
        // Action points for moving only (humanoids, not the player's party).
        // TACTICS (enemy_tactics): none; the walk to cover is paid for.
        if (!gAttacker.inDudeParty && !enemyTactics) {
            aiSetMoveBonusAp(source);
        }

        int coverTile = -1;
        if (aiCoverAllowed(source, moveAwayTarget)) {
            coverTile = aiCoverTile(source, moveAwayTarget);
        }

        // Towards cover that is too far, when hit last turn and weak or
        // outmatched.
        if (gAttacker.coverTile != -1 && combatData->damageLastTurn > 0) {
            if (critterGetStat(source, STAT_CURRENT_HIT_POINTS) < ai->min_hp * 2
                || _combatai_rating(source) * 2 < _combatai_rating(moveAwayTarget)) {
                coverTile = gAttacker.coverTile;
            }
        }

        if (coverTile != -1) {
            if (aiMoveToTile(source, coverTile, combatData->ap) != 0) {
                coverTile = -1;
            }
        }

        aiRemoveMoveBonusAp(source);

        if (coverTile == -1) {
            if (moveAwayDistance != 0) {
                _ai_move_away(source, moveAwayTarget, moveAwayDistance);
            }
            _cai_perform_distance_prefs(source, moveAwayTarget);
        }
    }

    if (combatData->ap > 0) {
        aiTryReloadWeapon(source, critterGetItem2(source), nullptr);
    }

    debugPrint("\n[AI] left extra %d AP's", combatData->ap);
}

// sfall-E: `combat_ai_hook` (0x422B94), in place of `_combat_ai`.
void aiSmartCombatAi(Object* critter, Object* target)
{
    gAttacker.ai = aiGetPacket(critter);
    gAttacker.inDudeParty = objectIsPartyMember(critter);
    gAttacker.bodyType = critterGetBodyType(critter);
    gAttacker.killType = critterGetKillType(critter);
    gAttacker.maxAp = critter->data.critter.combat.ap;
    gAttacker.totalBonusAp = 0;
    gAttacker.moveBonusAp = 0;
    gAttacker.hitMode = HIT_MODE_PUNCH;
    gAttacker.coverTile = -1;

    aiTacticsBeginTurn(critter);

    // DifficultyMode: +2 action points on normal, +4 on hard, not for the
    // player's party.
    int difficulty = settings.preferences.combat_difficulty;
    if (aiContentSetting("difficulty_mode", 1) != 0 && difficulty != COMBAT_DIFFICULTY_EASY && !gAttacker.inDudeParty) {
        gAttacker.totalBonusAp = difficulty * 2;
        critter->data.critter.combat.ap += gAttacker.totalBonusAp;
    }

    aiSmartTurn(critter, target);
}

// --- clearing the way ---

static bool aiIgnoreWalkThruCritters(Object* object)
{
    return std::find(gWalkThruCritters.begin(), gWalkThruCritters.end(), object) != gWalkThruCritters.end();
}

// sfall-E: `obj_ai_move_blocking_at`. The critters of `gWalkThruCritters`
// don't block, and a critter that does is noted.
static Object* aiMoveBlockingAt(Object* excludeObj, int tile, MapElevation elevation)
{
    Object* object = objectBlockingAtExcept(excludeObj, tile, elevation, aiIgnoreWalkThruCritters);
    if (object != nullptr && FrmId(object).objectType() == OBJ_TYPE_CRITTER) {
        gMoveBlockCritter = object;
    }
    return object;
}

// sfall-E: `AIClearMovePath`. Looks for the critter that closes the way to
// [target]; a friend that can step aside is made to, at an action point of
// its own. Returns [target] when the way is clear, else the critter to walk
// up to, or null.
static Object* aiClearMovePath(Object* source, Object* target)
{
    // sfall-E recurses without a bound and can do so forever when the friend
    // in the way doesn't move.
    for (int attempt = 0; attempt < 12; attempt++) {
        gMoveBlockCritter = nullptr;

        if (pathfinderFindPath(source, source->tile, target->tile, nullptr, 0, aiMoveBlockingAt) > 0) {
            if (_make_path(source, source->tile, target->tile, nullptr, 0) > 0) {
                return target;
            }

            if (gWalkThruCritters.empty()) {
                return nullptr;
            }

            gWalkThruCritters.clear();
            continue;
        }

        Object* blocker = gMoveBlockCritter;
        if (blocker == nullptr) {
            return nullptr;
        }

        if (!aiIgnoreWalkThruCritters(blocker)) {
            gWalkThruCritters.push_back(blocker);
        }

        if (_make_path(blocker, blocker->tile, target->tile, nullptr, 0) == 0) {
            continue;
        }

        // The way is free from this critter on.
        if (blocker->data.critter.combat.team != source->data.critter.combat.team
            || (blocker->data.critter.combat.results & (DAM_KNOCKED_OUT | DAM_LOSE_TURN)) != DAM_NONE) {
            return blocker;
        }

        int rotation;
        if (objectGetDistanceBetween(source, blocker) == 1) {
            rotation = tileGetRotationTo(blocker->tile, source->tile);
        } else {
            unsigned char rotations[kPathfinderMaxPathLength];
            int pathLength = _make_path(source, source->tile, blocker->tile, rotations, 0);
            if (pathLength == 0) {
                return nullptr;
            }

            if (pathLength > aiMoveAp(source)) {
                return blocker;
            }

            rotation = (rotations[pathLength - 1] + 3) % ROTATION_COUNT;
        }

        int moveTile = aiFreeTileBeside(blocker, blocker->tile, rotation);
        if (moveTile == -1) {
            return blocker;
        }

        int blockerTile = blocker->tile;
        if (aiMoveToTile(blocker, moveTile, 1) != 0 || blocker->tile == blockerTile) {
            return blocker;
        }

        if (blocker->data.critter.combat.ap > 0) {
            blocker->data.critter.combat.ap--;
        }

        gWalkThruCritters.erase(std::remove(gWalkThruCritters.begin(), gWalkThruCritters.end(), blocker), gWalkThruCritters.end());
    }

    return nullptr;
}

// sfall-E: `ai_move_steps_closer_hack` (0x42A0D6). A critter, [nearCritter],
// is in the way to [target]: the critter to walk up to in its stead.
Object* aiSmartClearMovePath(Object* critter, Object* target, Object* nearCritter)
{
    gWalkThruCritters.clear();
    Object* blocker = aiClearMovePath(critter, target);
    gWalkThruCritters.clear();

    if (blocker != nullptr && _make_path(critter, critter->tile, blocker->tile, nullptr, 0) > 0) {
        return blocker;
    }

    return nearCritter;
}

} // namespace fallout
