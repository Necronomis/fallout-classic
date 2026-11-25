#include "combat_ai_tactics.h"

#include <stdlib.h>

#include <algorithm>
#include <vector>

#include "animation.h"
#include "art.h"
#include "combat.h"
#include "combat_ai.h"
#include "combat_ai_internal.h"
#include "combat_ai_smart.h"
#include "critter.h"
#include "debug.h"
#include "inventory.h"
#include "item.h"
#include "map_defs.h"
#include "object.h"
#include "party_member.h"
#include "stat.h"
#include "tile.h"

namespace fallout {

// How far a critter with a gun steps aside to get out of a friend's line, and
// how far from another gun it likes to stand.
static constexpr int kSpreadMaxSteps = 2;
static constexpr int kSpreadDistance = 3;

// The most hexes around a critter that are looked at for cover or for a
// place to shoot from, and the most paths searched for one decision.
static constexpr int kSearchRadius = 20;
static constexpr int kSearchPaths = 60;

struct TacticsTile {
    int distance;
    int tile;
};

// The hex and the target a critter last chose its shooting place for.
static Object* gSpreadCritter = nullptr;
static Object* gSpreadTarget = nullptr;
static int gSpreadTile = -1;

static std::vector<int>* gLineTiles = nullptr;

bool aiEnemyTactics(Object* critter)
{
    return aiSmartBehavior()
        && aiContentSetting("enemy_tactics", 0) > 0
        && !objectIsPartyMember(critter);
}

void aiTacticsForgetCombat()
{
    gSpreadCritter = nullptr;
    gSpreadTarget = nullptr;
    gSpreadTile = -1;
}

void aiTacticsDeleteCritter(Object* critter)
{
    if (gSpreadCritter == critter || gSpreadTarget == critter) {
        gSpreadCritter = nullptr;
        gSpreadTarget = nullptr;
        gSpreadTile = -1;
    }
}

void aiTacticsBeginTurn(Object* critter)
{
    gSpreadCritter = critter;
    gSpreadTarget = nullptr;
    gSpreadTile = -1;
}

static bool tacticsIsDead(Object* critter)
{
    return (critter->data.critter.combat.results & DAM_DEAD) != DAM_NONE;
}

static bool tacticsIsActive(Object* critter)
{
    return (critter->data.critter.combat.results & (DAM_DEAD | DAM_KNOCKED_OUT | DAM_LOSE_TURN)) == DAM_NONE;
}

// Action points [critter] pays to walk [steps] hexes, with crippled legs
// counted.
static int tacticsMoveCost(Object* critter, int steps)
{
    Dam results = critter->data.critter.combat.results;
    if ((results & DAM_CRIP_LEG_LEFT) != DAM_NONE && (results & DAM_CRIP_LEG_RIGHT) != DAM_NONE) {
        return steps * 8;
    } else if ((results & DAM_CRIP_LEG_ANY) != DAM_NONE) {
        return steps * 4;
    }
    return steps;
}

// Hexes [critter] can walk with [actionPoints].
static int tacticsMoveSteps(Object* critter, int actionPoints)
{
    return actionPoints > 0 ? actionPoints / tacticsMoveCost(critter, 1) : 0;
}

static bool tacticsHasGun(Object* critter)
{
    Object* item = critterGetItem2(critter);
    return item != nullptr
        && itemGetType(item) == ITEM_TYPE_WEAPON
        && weaponGetAttackTypeForHitMode(item, HIT_MODE_RIGHT_WEAPON_PRIMARY) >= ATTACK_TYPE_THROW;
}

static bool tacticsContains(const std::vector<int>& tiles, int tile)
{
    return std::find(tiles.begin(), tiles.end(), tile) != tiles.end();
}

static Object* tacticsNoteLineTile(Object* object, int tile, MapElevation elevation)
{
    gLineTiles->push_back(tile);
    return nullptr;
}

// The hexes between [from] and [to] on the straight line the engine draws
// for a shot, added to [tiles].
static void tacticsAddLine(int from, int to, std::vector<int>& tiles)
{
    size_t start = tiles.size();

    gLineTiles = &tiles;
    Object* obstacle = nullptr;
    _make_straight_path_func(gDude, from, to, nullptr, &obstacle, 32, tacticsNoteLineTile);
    gLineTiles = nullptr;

    tiles.erase(std::remove_if(tiles.begin() + start, tiles.end(), [from, to](int tile) { return tile == from || tile == to; }), tiles.end());
}

static bool tacticsOnLine(int from, int to, int tile)
{
    std::vector<int> tiles;
    tacticsAddLine(from, to, tiles);
    return tacticsContains(tiles, tile);
}

// The hexes within [radius] of [centre], nearest first.
static void tacticsTilesAround(int centre, int radius, std::vector<TacticsTile>& tiles)
{
    tiles.clear();

    int first = std::max(centre - HEX_GRID_WIDTH * (radius + 1), 0);
    int last = std::min(centre + HEX_GRID_WIDTH * (radius + 1), HEX_GRID_SIZE);
    for (int tile = first; tile < last; tile++) {
        int distance = tileDistanceBetween(centre, tile);
        if (distance >= 1 && distance <= radius) {
            tiles.push_back({ distance, tile });
        }
    }

    std::stable_sort(tiles.begin(), tiles.end(), [](const TacticsTile& a, const TacticsTile& b) { return a.distance < b.distance; });
}

// Walks [critter] to the free hex [tile], [pathLength] steps away. The walk
// stops where the action points run out.
static bool tacticsWalkTo(Object* critter, int tile, int pathLength)
{
    reg_anim_begin(ANIMATION_REQUEST_RESERVED);

    int actionPoints = critter->data.critter.combat.ap;
    if (pathLength >= critterGetStat(critter, STAT_MAXIMUM_ACTION_POINTS) / 2 && artCritterFrmIdShouldRun(FrmId(critter))) {
        animationRegisterRunToTile(critter, tile, critter->elevation, actionPoints, 0);
    } else {
        animationRegisterMoveToTile(critter, tile, critter->elevation, actionPoints, 0);
    }

    if (reg_anim_end() != 0) {
        return false;
    }

    _combat_turn_run();

    if (!tacticsIsActive(critter)) {
        critter->data.critter.combat.ap = 0;
    }

    return true;
}

// --- enemy_tactics ---

// Cover: the nearest hex [source] can walk to with [moveSteps] where
// [target] has no clear shot at it (the engine's shot blocking test) and
// that is within its own weapon's range of [target]. With none in reach, the
// nearest one it could reach by the end of its next turn is given in
// [farTilePtr], with its distance.
int aiTacticsCoverTile(Object* source, Object* target, int moveSteps, int* farTilePtr, int* farDistancePtr)
{
    *farTilePtr = -1;
    *farDistancePtr = 0;

    int range = weaponGetRange(source, HIT_MODE_RIGHT_WEAPON_PRIMARY);
    int farSteps = moveSteps + tacticsMoveSteps(source, critterGetStat(source, STAT_MAXIMUM_ACTION_POINTS));

    std::vector<TacticsTile> tiles;
    tacticsTilesAround(source->tile, std::min(farSteps, kSearchRadius), tiles);

    int coverTile = -1;
    int coverDistance = moveSteps + 1;
    int farDistance = farSteps + 1;
    int paths = 0;

    for (const TacticsTile& candidate : tiles) {
        if (candidate.distance >= (coverTile != -1 ? coverDistance : farDistance) || paths >= kSearchPaths) {
            break;
        }

        int tile = candidate.tile;
        if (_obj_blocking_at(source, tile, source->elevation) != nullptr) {
            continue;
        }

        if (objectGetDistanceBetweenTiles(source, tile, target, target->tile) > range) {
            continue;
        }

        if (!_combat_is_shot_blocked(target, target->tile, tile, nullptr, nullptr)) {
            continue;
        }

        paths++;
        int pathLength = _make_path(source, source->tile, tile, nullptr, 0);
        if (pathLength == 0) {
            continue;
        }

        if (pathLength < coverDistance) {
            coverTile = tile;
            coverDistance = pathLength;
        } else if (coverTile == -1 && pathLength < farDistance) {
            *farTilePtr = tile;
            *farDistancePtr = pathLength;
            farDistance = pathLength;
        }
    }

    if (coverTile != -1) {
        *farTilePtr = -1;
        debugPrint("\n[AI] Tactics: %s takes cover at tile %d (%d steps)", critterGetName(source), coverTile, coverDistance);
    }

    return coverTile;
}

// Whether [source] can make an attack on [target] with the gun in its hand
// this turn: from where it stands, or from a hex on its way to the target.
// When in doubt, it can.
static bool tacticsCanAttackThisTurn(Object* source, Object* target, int actionPoints)
{
    int cost = weaponGetActionPointCost(source, HIT_MODE_RIGHT_WEAPON_PRIMARY, false);
    if (cost > actionPoints) {
        return false;
    }

    int range = weaponGetRange(source, HIT_MODE_RIGHT_WEAPON_PRIMARY);
    if (objectGetDistanceBetween(source, target) <= range
        && !_combat_is_shot_blocked(source, source->tile, target->tile, target, nullptr)) {
        return true;
    }

    if (aiGetDistance(source) == DISTANCE_STAY) {
        return false;
    }

    unsigned char rotations[kPathfinderMaxPathLength];
    int pathLength = _make_path(source, source->tile, target->tile, rotations, 0);
    int steps = std::min(pathLength - 1, tacticsMoveSteps(source, actionPoints - cost));

    int tile = source->tile;
    for (int index = 0; index < steps; index++) {
        tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);
        if (objectGetDistanceBetweenTiles(source, tile, target, target->tile) <= range
            && !_combat_is_shot_blocked(source, tile, target->tile, target, nullptr)) {
            return true;
        }
    }

    return false;
}

// Cover comes before anything else for a critter that has to reload or has
// lost more than half its hit points, when it has no attack to make this
// turn anyway.
bool aiTacticsWantsCoverFirst(Object* source, Object* target)
{
    Object* weapon = critterGetItem2(source);
    if (weapon == nullptr || itemGetType(weapon) != ITEM_TYPE_WEAPON) {
        return false;
    }

    bool mustReload = ammoGetCapacity(weapon) > 0
        && !weaponHasAmmoForAttack(weapon, HIT_MODE_RIGHT_WEAPON_PRIMARY)
        && aiHaveAmmo(source, weapon, nullptr);
    if (!mustReload && critterGetStat(source, STAT_CURRENT_HIT_POINTS) * 2 >= critterGetStat(source, STAT_MAXIMUM_HIT_POINTS)) {
        return false;
    }

    // The reload is not counted against the attack: reloading in
    // `_ai_try_attack` can come free.
    return !tacticsCanAttackThisTurn(source, target, source->data.critter.combat.ap);
}

// The hexes around the target of a flanking walk are closed to it, all but
// the one it is going to, so that it goes round the target at a distance and
// doesn't come to a stop beside it on the wrong side.
static Object* gFlankTarget = nullptr;
static int gFlankTile = -1;

static Object* tacticsFlankBlockingAt(Object* object, int tile, MapElevation elevation)
{
    Object* obstacle = _obj_blocking_at(object, tile, elevation);
    if (obstacle == nullptr && tile != gFlankTile && tileDistanceBetween(tile, gFlankTarget->tile) <= 1) {
        return gFlankTarget;
    }
    return obstacle;
}

static int tacticsFlankPath(Object* attacker, Object* defender, int tile, unsigned char* rotations)
{
    gFlankTarget = defender;
    gFlankTile = tile;
    int pathLength = pathfinderFindPath(attacker, attacker->tile, tile, rotations, 0, tacticsFlankBlockingAt);
    gFlankTarget = nullptr;
    return pathLength;
}

// Flanking: with friends already beside [defender], an attacker that fights
// hand to hand goes to the free hex beside it that is furthest round from
// them, of those it can reach this turn or the next without giving up an
// attack it has the action points for. To a hex it can't reach this turn it
// walks round the target, not past it.
bool aiTacticsMoveToFlankTile(Object* attacker, Object* defender, Object* weapon, HitMode hitMode)
{
    if (weapon != nullptr && weaponGetAttackTypeForHitMode(weapon, hitMode) > ATTACK_TYPE_MELEE) {
        return false;
    }

    if (aiGetDistance(attacker) == DISTANCE_STAY || aiGetDistance(attacker) == DISTANCE_STAY_CLOSE) {
        return false;
    }

    if ((defender->flags & OBJECT_MULTIHEX) != OBJECT_NONE || (attacker->flags & OBJECT_MULTIHEX) != OBJECT_NONE) {
        return false;
    }

    std::vector<int> friendRotations;
    Object** combatants;
    int count = combatGetCombatants(&combatants);
    for (int index = 0; index < count; index++) {
        Object* critter = combatants[index];
        if (critter != attacker
            && critter->data.critter.combat.team == attacker->data.critter.combat.team
            && tacticsIsActive(critter)
            && critter->elevation == defender->elevation
            && tileDistanceBetween(critter->tile, defender->tile) == 1) {
            friendRotations.push_back(tileGetRotationTo(defender->tile, critter->tile));
        }
    }

    if (friendRotations.empty()) {
        return false;
    }

    int actionPoints = attacker->data.critter.combat.ap;
    int maxActionPoints = critterGetStat(attacker, STAT_MAXIMUM_ACTION_POINTS);
    int cost = std::max(weaponGetActionPointCost(attacker, hitMode, false), 1);
    int steps = tacticsMoveSteps(attacker, actionPoints);
    int reach = tacticsMoveSteps(attacker, actionPoints + maxActionPoints);
    if (steps <= 0) {
        return false;
    }

    struct Flank {
        int tile;
        int pathLength;
        int spread;
    };
    std::vector<Flank> flanks;
    int nearest = -1;

    unsigned char rotations[kPathfinderMaxPathLength];

    for (int rotation = 0; rotation < ROTATION_COUNT; rotation++) {
        int tile = tileGetTileInDirection(defender->tile, static_cast<Rotation>(rotation), 1);
        if (_obj_blocking_at(attacker, tile, attacker->elevation) != nullptr) {
            continue;
        }

        int pathLength = _make_path(attacker, attacker->tile, tile, nullptr, 0);
        if (pathLength == 0) {
            continue;
        }

        if (nearest == -1 || pathLength < nearest) {
            nearest = pathLength;
        }

        if (pathLength > steps) {
            // Next turn: only when ending this turn short of the hex costs
            // no attack then, against ending it beside the target.
            pathLength = tacticsFlankPath(attacker, defender, tile, rotations);
            if (pathLength <= steps
                || pathLength > reach
                || (maxActionPoints - tacticsMoveCost(attacker, pathLength - steps)) / cost < maxActionPoints / cost) {
                continue;
            }
        }

        int spread = ROTATION_COUNT;
        for (int friendRotation : friendRotations) {
            int turn = abs(rotation - friendRotation);
            spread = std::min(spread, turn > 3 ? 6 - turn : turn);
        }

        flanks.push_back({ tile, pathLength, spread });
    }

    auto attacksFrom = [&](int pathLength) {
        int left = actionPoints - tacticsMoveCost(attacker, pathLength);
        return left >= 0 ? left / cost : 0;
    };
    int attacks = nearest != -1 ? attacksFrom(nearest) : 0;

    const Flank* best = nullptr;
    for (const Flank& flank : flanks) {
        if (attacksFrom(flank.pathLength) < attacks) {
            continue;
        }

        if (best == nullptr
            || flank.spread > best->spread
            || (flank.spread == best->spread && flank.pathLength < best->pathLength)) {
            best = &flank;
        }
    }

    if (best == nullptr) {
        return false;
    }

    if (best->pathLength <= steps) {
        debugPrint("\n[AI] Tactics: %s flanks %s at tile %d (%d steps)", critterGetName(attacker), critterGetName(defender), best->tile, best->pathLength);
        return tacticsWalkTo(attacker, best->tile, best->pathLength);
    }

    // As far round the target as this turn's action points go.
    if (tacticsFlankPath(attacker, defender, best->tile, rotations) != best->pathLength) {
        return false;
    }

    int tile = attacker->tile;
    for (int index = 0; index < steps; index++) {
        tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);
    }

    debugPrint("\n[AI] Tactics: %s goes round %s to tile %d (%d steps) by tile %d", critterGetName(attacker), critterGetName(defender), best->tile, best->pathLength, tile);
    return tacticsWalkTo(attacker, tile, steps);
}

// How bad [tile] is to shoot at [defender] from: 2 for a friend in the line
// of fire or the hex being in a friend's line of fire, 1 for another gun of
// the team within three hexes.
static int tacticsShootingPlaceFaults(Object* attacker, Object* defender, int tile)
{
    std::vector<int> line;
    tacticsAddLine(tile, defender->tile, line);

    bool inLine = false;
    bool crowded = false;

    Object** combatants;
    int count = combatGetCombatants(&combatants);
    for (int index = 0; index < count; index++) {
        Object* critter = combatants[index];
        if (critter == attacker
            || critter == defender
            || critter->data.critter.combat.team != attacker->data.critter.combat.team
            || critter->elevation != attacker->elevation
            || tacticsIsDead(critter)) {
            continue;
        }

        if (tacticsContains(line, critter->tile)) {
            inLine = true;
        }

        if (tacticsHasGun(critter)) {
            if (tileDistanceBetween(tile, critter->tile) < kSpreadDistance) {
                crowded = true;
            }

            if (!inLine && tacticsOnLine(critter->tile, defender->tile, tile)) {
                inLine = true;
            }
        }
    }

    return (inLine ? 2 : 0) + (crowded ? 1 : 0);
}

// Out of cover: with its shot blocked, the attacker walks to the nearest hex
// it has a clear shot from that leaves it the action points to shoot; of
// hexes equally near, to the one that is the better place to shoot from.
bool aiTacticsMoveToShootTile(Object* attacker, Object* defender, HitMode hitMode)
{
    Object* weapon = critterGetWeaponForHitMode(attacker, hitMode);
    if (weapon == nullptr || weaponGetAttackTypeForHitMode(weapon, hitMode) < ATTACK_TYPE_THROW) {
        return false;
    }

    if (aiGetDistance(attacker) == DISTANCE_STAY) {
        return false;
    }

    int cost = weaponGetActionPointCost(attacker, hitMode, false);
    int maxSteps = std::min(tacticsMoveSteps(attacker, attacker->data.critter.combat.ap - cost), kSearchRadius);
    if (maxSteps <= 0) {
        return false;
    }

    int range = weaponGetRange(attacker, hitMode);

    std::vector<TacticsTile> tiles;
    tacticsTilesAround(attacker->tile, maxSteps, tiles);

    int bestTile = -1;
    int bestLength = maxSteps + 1;
    int bestFaults = 0;
    int paths = 0;

    for (const TacticsTile& candidate : tiles) {
        if (candidate.distance > bestLength || paths >= kSearchPaths) {
            break;
        }

        int tile = candidate.tile;
        if (_obj_blocking_at(attacker, tile, attacker->elevation) != nullptr) {
            continue;
        }

        if (objectGetDistanceBetweenTiles(attacker, tile, defender, defender->tile) > range
            || _combat_is_shot_blocked(attacker, tile, defender->tile, defender, nullptr)) {
            continue;
        }

        paths++;
        int pathLength = _make_path(attacker, attacker->tile, tile, nullptr, 0);
        if (pathLength == 0 || pathLength > bestLength) {
            continue;
        }

        int faults = tacticsShootingPlaceFaults(attacker, defender, tile);
        if (pathLength < bestLength || faults < bestFaults) {
            bestTile = tile;
            bestLength = pathLength;
            bestFaults = faults;
        }
    }

    if (bestTile == -1) {
        return false;
    }

    debugPrint("\n[AI] Tactics: %s steps out to shoot from tile %d (%d steps)", critterGetName(attacker), bestTile, bestLength);

    return tacticsWalkTo(attacker, bestTile, bestLength);
}

// Spreading: about to shoot from a hex that is in line with a friend and the
// target, or close to another gun of its team, the attacker steps to a
// better hex up to two steps away, if the action points left over after its
// attacks pay for the steps.
bool aiTacticsSpreadOut(Object* attacker, Object* defender, HitMode hitMode)
{
    if (gSpreadCritter == attacker && gSpreadTarget == defender && gSpreadTile == attacker->tile) {
        return false;
    }

    gSpreadCritter = attacker;
    gSpreadTarget = defender;
    gSpreadTile = attacker->tile;

    Object* weapon = critterGetWeaponForHitMode(attacker, hitMode);
    if (weapon == nullptr || weaponGetAttackTypeForHitMode(weapon, hitMode) < ATTACK_TYPE_THROW) {
        return false;
    }

    if (aiGetDistance(attacker) == DISTANCE_STAY) {
        return false;
    }

    int actionPoints = attacker->data.critter.combat.ap;
    int cost = std::max(weaponGetActionPointCost(attacker, hitMode, false), 1);
    int maxSteps = std::min(tacticsMoveSteps(attacker, actionPoints % cost), kSpreadMaxSteps);
    if (maxSteps <= 0) {
        return false;
    }

    int faults = tacticsShootingPlaceFaults(attacker, defender, attacker->tile);
    if (faults == 0) {
        return false;
    }

    int range = weaponGetRange(attacker, hitMode);
    int minToHit = aiGetPacket(attacker)->min_to_hit;
    int toHit = _determine_to_hit(attacker, defender, HIT_LOCATION_UNCALLED, hitMode);

    std::vector<TacticsTile> tiles;
    tacticsTilesAround(attacker->tile, maxSteps, tiles);

    int bestTile = -1;
    int bestFaults = faults;
    int bestLength = 0;

    for (const TacticsTile& candidate : tiles) {
        int tile = candidate.tile;
        if (_obj_blocking_at(attacker, tile, attacker->elevation) != nullptr) {
            continue;
        }

        if (objectGetDistanceBetweenTiles(attacker, tile, defender, defender->tile) > range
            || _combat_is_shot_blocked(attacker, tile, defender->tile, defender, nullptr)) {
            continue;
        }

        int tileFaults = tacticsShootingPlaceFaults(attacker, defender, tile);
        if (tileFaults > bestFaults) {
            continue;
        }

        int pathLength = _make_path(attacker, attacker->tile, tile, nullptr, 0);
        if (pathLength == 0 || pathLength > maxSteps) {
            continue;
        }

        if (tileFaults == bestFaults && (bestTile == -1 || pathLength >= bestLength)) {
            continue;
        }

        int tileToHit = _determine_to_hit_from_tile(attacker, tile, defender, HIT_LOCATION_UNCALLED, hitMode);
        if (tileToHit < toHit && tileToHit < minToHit) {
            continue;
        }

        bestTile = tile;
        bestFaults = tileFaults;
        bestLength = pathLength;
    }

    if (bestTile == -1) {
        return false;
    }

    debugPrint("\n[AI] Tactics: %s spreads out to tile %d (%d steps)", critterGetName(attacker), bestTile, bestLength);

    if (!tacticsWalkTo(attacker, bestTile, bestLength)) {
        return false;
    }

    gSpreadTile = attacker->tile;
    return true;
}

} // namespace fallout
