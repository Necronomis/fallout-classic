#include "combat_ai_tactics.h"

#include <stdlib.h>

#include <algorithm>
#include <unordered_map>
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
#include "proto_instance.h"
#include "stat.h"
#include "tile.h"

namespace fallout {

// Action points an NPC pays to use a drug (the engine's cost, see
// `_ai_check_drugs`).
static constexpr int kUseItemActionPoints = 2;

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

// The combat round in which a party member healed the player, and the round
// each party member last had its turn in.
static int gHealRound = -1;
static std::unordered_map<Object*, int> gTurnRounds;

static std::vector<int>* gLineTiles = nullptr;

bool aiEnemyTactics(Object* critter)
{
    return aiSmartBehavior()
        && aiContentSetting("enemy_tactics", 0) > 0
        && !objectIsPartyMember(critter);
}

bool aiCompanionTactics(Object* critter)
{
    return critter != gDude
        && aiSmartBehavior()
        && aiContentSetting("companion_tactics", 0) > 0
        && objectIsPartyMember(critter);
}

void aiTacticsForgetCombat()
{
    gSpreadCritter = nullptr;
    gSpreadTarget = nullptr;
    gSpreadTile = -1;
    gHealRound = -1;
    gTurnRounds.clear();
}

void aiTacticsDeleteCritter(Object* critter)
{
    gTurnRounds.erase(critter);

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

    if (aiCompanionTactics(critter)) {
        gTurnRounds[critter] = _combatNumTurns;
    }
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

    int centreColumn = centre % HEX_GRID_WIDTH;
    int first = std::max(centre - HEX_GRID_WIDTH * (radius + 1), 0);
    int last = std::min(centre + HEX_GRID_WIDTH * (radius + 1), HEX_GRID_SIZE);
    int minColumn = std::max(centreColumn - radius, 0);
    int maxColumn = std::min(centreColumn + radius + 1, HEX_GRID_WIDTH);
    for (int rowStart = first / HEX_GRID_WIDTH * HEX_GRID_WIDTH; rowStart < last; rowStart += HEX_GRID_WIDTH) {
        int begin = std::max(first, rowStart + minColumn);
        int end = std::min(last, rowStart + maxColumn);
        for (int tile = begin; tile < end; tile++) {
            int distance = tileDistanceBetween(centre, tile);
            if (distance >= 1 && distance <= radius) {
                tiles.push_back({ distance, tile });
            }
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

    aiFinishMovement(critter);

    return true;
}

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
    int farSteps = moveSteps + aiMoveSteps(source, critterGetStat(source, STAT_MAXIMUM_ACTION_POINTS));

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
static int tacticsFindShootingTile(Object* attacker, Object* defender, HitMode hitMode, int maxSteps, int* pathLengthPtr);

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
    int steps = std::min(pathLength - 1, aiMoveSteps(source, actionPoints - cost));

    int tile = source->tile;
    for (int index = 0; index < steps; index++) {
        tile = tileGetTileInDirection(tile, static_cast<Rotation>(rotations[index]), 1);
        if (objectGetDistanceBetweenTiles(source, tile, target, target->tile) <= range
            && !_combat_is_shot_blocked(source, tile, target->tile, target, nullptr)) {
            return true;
        }
    }

    // The shortest walk towards the target can miss a firing position to the side.
    int maxSteps = std::min(aiMoveSteps(source, actionPoints - cost), kSearchRadius);
    return maxSteps > 0
        && tacticsFindShootingTile(source, target, HIT_MODE_RIGHT_WEAPON_PRIMARY, maxSteps, nullptr) != -1;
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

    // Team-mates beside the target, by hex: one that has not acted yet is
    // not among the combatants.
    std::vector<int> friendRotations;
    for (int rotation = 0; rotation < ROTATION_COUNT; rotation++) {
        int tile = tileGetTileInDirection(defender->tile, static_cast<Rotation>(rotation), 1);
        Object* critter = _obj_blocking_at(nullptr, tile, defender->elevation);
        if (critter != nullptr
            && critter != attacker
            && ProtoId(critter).objectType() == OBJ_TYPE_CRITTER
            && critter->data.critter.combat.team == attacker->data.critter.combat.team
            && aiIsActive(critter)) {
            friendRotations.push_back(rotation);
        }
    }

    if (friendRotations.empty()) {
        return false;
    }

    int actionPoints = attacker->data.critter.combat.ap;
    int maxActionPoints = critterGetStat(attacker, STAT_MAXIMUM_ACTION_POINTS);
    int cost = std::max(weaponGetActionPointCost(attacker, hitMode, false), 1);
    int steps = aiMoveSteps(attacker, actionPoints);
    int reach = aiMoveSteps(attacker, actionPoints + maxActionPoints);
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
                || (maxActionPoints - aiMoveCost(attacker, pathLength - steps)) / cost < maxActionPoints / cost) {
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
        int left = actionPoints - aiMoveCost(attacker, pathLength);
        return left >= 0 ? left / cost : 0;
    };
    int attacks = nearest != -1 ? attacksFrom(nearest) : 0;
    // Surrounding is worth one attack, but not the only one.
    int attacksNeeded = attacks > 1 ? attacks - 1 : attacks;

    const Flank* best = nullptr;
    for (const Flank& flank : flanks) {
        if (attacksFrom(flank.pathLength) < attacksNeeded) {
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
            || aiIsDead(critter)) {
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

static int tacticsFindShootingTile(Object* attacker, Object* defender, HitMode hitMode, int maxSteps, int* pathLengthPtr)
{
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
        if (pathLength == 0 || pathLength > maxSteps || pathLength > bestLength) {
            continue;
        }

        if (pathLengthPtr == nullptr) {
            return tile;
        }

        int faults = tacticsShootingPlaceFaults(attacker, defender, tile);
        if (pathLength < bestLength || faults < bestFaults) {
            bestTile = tile;
            bestLength = pathLength;
            bestFaults = faults;
        }
    }

    if (pathLengthPtr != nullptr) {
        *pathLengthPtr = bestLength;
    }
    return bestTile;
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
    int maxSteps = std::min(aiMoveSteps(attacker, attacker->data.critter.combat.ap - cost), kSearchRadius);
    if (maxSteps <= 0) {
        return false;
    }

    int bestLength;
    int bestTile = tacticsFindShootingTile(attacker, defender, hitMode, maxSteps, &bestLength);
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
    int maxSteps = std::min(aiMoveSteps(attacker, actionPoints % cost), kSpreadMaxSteps);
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

// Whether [critter] is fighting the player's side: one of its team is after
// one of the player's team, or one of the player's team is after one of its.
static bool tacticsIsHostileToPlayer(Object* critter, Object** combatants, int count)
{
    int playerTeam = gDude->data.critter.combat.team;
    int team = critter->data.critter.combat.team;
    if (team == playerTeam || aiIsDead(critter)) {
        return false;
    }

    for (int index = 0; index < count; index++) {
        Object* other = combatants[index];
        Object* whoHitMe = other->data.critter.combat.whoHitMe;
        if (whoHitMe == nullptr) {
            continue;
        }

        int otherTeam = other->data.critter.combat.team;
        int whoHitMeTeam = whoHitMe->data.critter.combat.team;
        if ((otherTeam == team && whoHitMeTeam == playerTeam) || (otherTeam == playerTeam && whoHitMeTeam == team)) {
            return true;
        }
    }

    return false;
}

// The player's line of fire: the hexes between the player and the critter
// the player last attacked in this combat; while that is nobody alive, the
// hexes between the player and every hostile the player has a clear line to
// within sight.
static void tacticsPlayerFireTiles(std::vector<int>& tiles)
{
    tiles.clear();

    Object* target = aiSmartLastTarget(gDude);
    if (target != nullptr && !aiIsDead(target) && target->elevation == gDude->elevation) {
        tacticsAddLine(gDude->tile, target->tile, tiles);
        return;
    }

    int sight = critterGetStat(gDude, STAT_PERCEPTION) * 5;

    Object** combatants;
    int count = combatGetCombatants(&combatants);
    for (int index = 0; index < count; index++) {
        Object* critter = combatants[index];
        if (critter->elevation == gDude->elevation
            && tacticsIsHostileToPlayer(critter, combatants, count)
            && objectGetDistanceBetween(gDude, critter) <= sight
            && !_combat_is_shot_blocked(gDude, gDude->tile, critter->tile, critter, nullptr)) {
            tacticsAddLine(gDude->tile, critter->tile, tiles);
        }
    }
}

// Out of the line of fire, for every walk of a party member: when the walk
// to [tilePtr] with [actionPoints] would end in the player's line of fire,
// it is turned to a free hex beside that end which is no further from
// [target], or cut short. False when the party member should stay where it
// is.
bool aiTacticsCompanionMoveEnd(Object* critter, Object* target, int* tilePtr, int actionPoints)
{
    if (!aiCompanionTactics(critter)) {
        return true;
    }

    std::vector<int> fireTiles;
    tacticsPlayerFireTiles(fireTiles);
    if (fireTiles.empty()) {
        return true;
    }

    unsigned char rotations[kPathfinderMaxPathLength];
    int pathLength = _make_path(critter, critter->tile, *tilePtr, rotations, 0);
    if (pathLength == 0) {
        return true;
    }

    // As the engine walks it: up to an occupied hex, never onto it, and no
    // further than asked.
    int steps = pathLength;
    if (_obj_blocking_at(critter, *tilePtr, critter->elevation) != nullptr) {
        steps--;
    }
    steps = std::min({ steps, actionPoints, aiMoveSteps(critter, critter->data.critter.combat.ap) });
    if (steps <= 0) {
        return true;
    }

    std::vector<int> path;
    int endTile = critter->tile;
    for (int index = 0; index < steps; index++) {
        endTile = tileGetTileInDirection(endTile, static_cast<Rotation>(rotations[index]), 1);
        path.push_back(endTile);
    }

    if (!tacticsContains(fireTiles, endTile)) {
        return true;
    }

    std::vector<int> candidates;
    for (int rotation = 0; rotation < ROTATION_COUNT; rotation++) {
        candidates.push_back(tileGetTileInDirection(endTile, static_cast<Rotation>(rotation), 1));
        if (target != nullptr) {
            candidates.push_back(tileGetTileInDirection(target->tile, static_cast<Rotation>(rotation), 1));
        }
    }

    int endDistance = target != nullptr ? tileDistanceBetween(endTile, target->tile) : 0;
    int bestTile = -1;
    int bestDistance = 0;
    int bestLength = 0;

    for (int tile : candidates) {
        if (tacticsContains(fireTiles, tile) || _obj_blocking_at(critter, tile, critter->elevation) != nullptr) {
            continue;
        }

        int distance = target != nullptr ? tileDistanceBetween(tile, target->tile) : 0;
        if (distance > endDistance) {
            continue;
        }

        int length = _make_path(critter, critter->tile, tile, nullptr, 0);
        if (length == 0 || length > steps) {
            continue;
        }

        if (bestTile == -1 || distance < bestDistance || (distance == bestDistance && length < bestLength)) {
            bestTile = tile;
            bestDistance = distance;
            bestLength = length;
        }
    }

    if (bestTile == -1) {
        for (int index = steps - 2; index >= 0; index--) {
            if (!tacticsContains(fireTiles, path[index])) {
                bestTile = path[index];
                break;
            }
        }
    }

    if (bestTile == -1) {
        debugPrint("\n[AI] Tactics: %s stays out of the player's line of fire", critterGetName(critter));
        return false;
    }

    debugPrint("\n[AI] Tactics: %s goes to tile %d, not %d in the player's line of fire", critterGetName(critter), bestTile, endTile);
    *tilePtr = bestTile;
    return true;
}

// A party member that begins its turn in the player's line of fire first
// steps to a free hex beside it that is out of it.
void aiTacticsCompanionStepOffLine(Object* critter)
{
    if (!aiCompanionTactics(critter) || aiGetDistance(critter) == DISTANCE_STAY) {
        return;
    }

    if (aiMoveSteps(critter, critter->data.critter.combat.ap) < 1) {
        return;
    }

    std::vector<int> fireTiles;
    tacticsPlayerFireTiles(fireTiles);
    if (!tacticsContains(fireTiles, critter->tile)) {
        return;
    }

    // Sideways before backwards or forwards along the line.
    int along = tileGetRotationTo(gDude->tile, critter->tile);
    for (int turn : { 1, 5, 2, 4, 0, 3 }) {
        int tile = tileGetTileInDirection(critter->tile, static_cast<Rotation>((along + turn) % ROTATION_COUNT), 1);
        if (tacticsContains(fireTiles, tile) || _obj_blocking_at(critter, tile, critter->elevation) != nullptr) {
            continue;
        }

        if (_make_path(critter, critter->tile, tile, nullptr, 0) != 1) {
            continue;
        }

        debugPrint("\n[AI] Tactics: %s steps out of the player's line of fire to tile %d", critterGetName(critter), tile);
        tacticsWalkTo(critter, tile, 1);
        return;
    }
}

// Whether a shot of [attacker] from [tile] at [defender] is one a party
// member may make: in range, not blocked and not through the player's hex.
static bool tacticsCompanionShotIsClear(Object* attacker, int tile, Object* defender, int range)
{
    return objectGetDistanceBetweenTiles(attacker, tile, defender, defender->tile) <= range
        && !_combat_is_shot_blocked(attacker, tile, defender->tile, defender, nullptr)
        && !tacticsOnLine(tile, defender->tile, gDude->tile);
}

// No shot through the player: a party member whose line of fire to
// [defenderPtr] passes through the player's hex walks to the nearest hex with
// a clear line that leaves it the action points for the attack; failing
// that it takes another hostile it has a clear line to, picked by its
// "attack who" setting; failing that it doesn't attack.
int aiTacticsCompanionClearShot(Object* attacker, Object** defenderPtr, HitMode hitMode)
{
    Object* defender = *defenderPtr;
    if (attacker->elevation != gDude->elevation
        || objectGetDistanceBetween(attacker, defender) <= 1
        || !tacticsOnLine(attacker->tile, defender->tile, gDude->tile)) {
        return AI_TACTICS_CLEAR_SHOT_NONE;
    }

    int range = weaponGetRange(attacker, hitMode);
    int cost = weaponGetActionPointCost(attacker, hitMode, false);
    DistanceMode distanceMode = aiGetDistance(attacker);

    if (distanceMode != DISTANCE_STAY) {
        int maxSteps = std::min(aiMoveSteps(attacker, attacker->data.critter.combat.ap - cost), kSearchRadius);
        int keepClose = std::max(objectGetDistanceBetween(attacker, gDude), 5);

        std::vector<int> fireTiles;
        tacticsPlayerFireTiles(fireTiles);

        std::vector<TacticsTile> tiles;
        tacticsTilesAround(attacker->tile, maxSteps, tiles);

        int bestTile = -1;
        int bestLength = maxSteps + 1;
        int paths = 0;

        for (const TacticsTile& candidate : tiles) {
            if (candidate.distance >= bestLength || paths >= kSearchPaths) {
                break;
            }

            int tile = candidate.tile;
            if (tacticsContains(fireTiles, tile) || _obj_blocking_at(attacker, tile, attacker->elevation) != nullptr) {
                continue;
            }

            if (distanceMode == DISTANCE_STAY_CLOSE && tileDistanceBetween(tile, gDude->tile) > keepClose) {
                continue;
            }

            if (!tacticsCompanionShotIsClear(attacker, tile, defender, range)) {
                continue;
            }

            paths++;
            int pathLength = _make_path(attacker, attacker->tile, tile, nullptr, 0);
            if (pathLength != 0 && pathLength < bestLength) {
                bestTile = tile;
                bestLength = pathLength;
            }
        }

        if (bestTile != -1) {
            debugPrint("\n[AI] Tactics: %s won't shoot through the player, moves to tile %d (%d steps)", critterGetName(attacker), bestTile, bestLength);
            if (tacticsWalkTo(attacker, bestTile, bestLength)) {
                return AI_TACTICS_CLEAR_SHOT_MOVED;
            }
        }
    }

    std::vector<Object*> targets;
    Object** combatants;
    int count = combatGetCombatants(&combatants);
    for (int index = 0; index < count; index++) {
        Object* critter = combatants[index];
        if (critter != defender
            && critter->elevation == attacker->elevation
            && tacticsIsHostileToPlayer(critter, combatants, count)
            && tacticsCompanionShotIsClear(attacker, attacker->tile, critter, range)) {
            targets.push_back(critter);
        }
    }

    if (targets.empty()) {
        debugPrint("\n[AI] Tactics: %s won't shoot through the player, holds its fire", critterGetName(attacker));
        return AI_TACTICS_CLEAR_SHOT_HOLD;
    }

    switch (aiGetAttackWho(attacker)) {
    case ATTACK_WHO_STRONGEST:
        _ai_sort_list_strength(targets.data(), static_cast<int>(targets.size()));
        break;
    case ATTACK_WHO_WEAKEST:
        _ai_sort_list_weakness(targets.data(), static_cast<int>(targets.size()));
        break;
    default:
        _ai_sort_list_distance(targets.data(), static_cast<int>(targets.size()), attacker);
        break;
    }

    debugPrint("\n[AI] Tactics: %s won't shoot through the player, attacks %s instead", critterGetName(attacker), critterGetName(targets[0]));
    *defenderPtr = targets[0];
    return AI_TACTICS_CLEAR_SHOT_NEW_TARGET;
}

// The first healing item [critter] carries.
static Object* tacticsHealingItem(Object* critter)
{
    int index = -1;
    while (true) {
        Object* drug = inventoryFindByType(critter, ITEM_TYPE_DRUG, &index);
        if (drug == nullptr) {
            return nullptr;
        }

        if (itemIsHealing(drug)) {
            return drug;
        }
    }
}

// Steps from [critter] to the nearest free hex beside the player that is out
// of the line of fire: 0 standing beside the player, -1 with no way.
static int tacticsStepsToPlayer(Object* critter, const std::vector<int>& fireTiles, int* tilePtr)
{
    if (objectGetDistanceBetween(critter, gDude) <= 1) {
        *tilePtr = critter->tile;
        return 0;
    }

    int steps = -1;
    for (int rotation = 0; rotation < ROTATION_COUNT; rotation++) {
        int tile = tileGetTileInDirection(gDude->tile, static_cast<Rotation>(rotation), 1);
        if (tacticsContains(fireTiles, tile) || _obj_blocking_at(critter, tile, critter->elevation) != nullptr) {
            continue;
        }

        int pathLength = _make_path(critter, critter->tile, tile, nullptr, 0);
        if (pathLength != 0 && (steps == -1 || pathLength < steps)) {
            steps = pathLength;
            *tilePtr = tile;
        }
    }

    return steps;
}

// Steps [critter] has to walk to heal the player with [actionPoints], -1 when
// it can't: it must be able to use items, carry a healing one, and have the
// action points for the walk and the use.
static int tacticsHealSteps(Object* critter, int actionPoints, const std::vector<int>& fireTiles, int* tilePtr)
{
    if (!aiIsActive(critter)
        || critter->elevation != gDude->elevation
        || critterGetBodyType(critter) != BODY_TYPE_BIPED
        || tacticsHealingItem(critter) == nullptr) {
        return -1;
    }

    int steps = tacticsStepsToPlayer(critter, fireTiles, tilePtr);
    if (steps == -1 || (steps > 0 && aiGetDistance(critter) == DISTANCE_STAY)) {
        return -1;
    }

    if (aiMoveCost(critter, steps) + kUseItemActionPoints > actionPoints) {
        return -1;
    }

    return steps;
}

// Healing the player: with the player under half its hit points, the party
// member nearest to the player of those that can still do it this round
// goes to the player and uses a healing item on it. One does so per round.
bool aiTacticsHealPlayer(Object* critter)
{
    if (!aiCompanionTactics(critter) || gHealRound == _combatNumTurns) {
        return false;
    }

    if (critterIsDead(gDude) || critterGetStat(gDude, STAT_CURRENT_HIT_POINTS) * 2 >= critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS)) {
        return false;
    }

    std::vector<int> fireTiles;
    tacticsPlayerFireTiles(fireTiles);

    int tile;
    int steps = tacticsHealSteps(critter, critter->data.critter.combat.ap, fireTiles, &tile);
    if (steps == -1) {
        return false;
    }

    // A nearer party member that has its turn still to come does it.
    for (Object* other : get_all_party_members_objects(false)) {
        if (other == critter || !aiCompanionTactics(other)) {
            continue;
        }

        auto it = gTurnRounds.find(other);
        if (it != gTurnRounds.end() && it->second == _combatNumTurns) {
            continue;
        }

        int otherTile;
        int otherSteps = tacticsHealSteps(other, critterGetStat(other, STAT_MAXIMUM_ACTION_POINTS), fireTiles, &otherTile);
        if (otherSteps != -1 && otherSteps < steps) {
            return false;
        }
    }

    if (steps > 0) {
        debugPrint("\n[AI] Tactics: %s goes to heal the player at tile %d (%d steps)", critterGetName(critter), tile, steps);
        if (!tacticsWalkTo(critter, tile, steps)) {
            return false;
        }
    }

    if (!aiIsActive(critter)
        || objectGetDistanceBetween(critter, gDude) > 1
        || critter->data.critter.combat.ap < kUseItemActionPoints) {
        return false;
    }

    Object* drug = tacticsHealingItem(critter);
    if (drug == nullptr) {
        return false;
    }

    reg_anim_begin(ANIMATION_REQUEST_RESERVED);
    animationRegisterRotateToTile(critter, gDude->tile);
    if (reg_anim_end() == 0) {
        _combat_turn_run();
    }

    // The same line the engine prints for an NPC taking a drug: "<name> uses
    // <item>."
    _ai_magic_hands(critter, drug, 5000);

    debugPrint("\n[AI] Tactics: %s uses %s on the player", critterGetName(critter), objectGetName(drug));

    if (objectUseItemOn(critter, gDude, drug) == USE_ITEM_RESULT_ERROR) {
        return false;
    }

    critter->data.critter.combat.ap -= kUseItemActionPoints;
    gHealRound = _combatNumTurns;
    return true;
}

} // namespace fallout
