#include "stat.h"

#include <charconv>
#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <string_view>

#include "art.h"
#include "art_defs.h"
#include "character_editor.h"
#include "combat.h"
#include "content_config.h"
#include "critter.h"
#include "debug.h"
#include "display_monitor.h"
#include "game.h"
#include "game_sound.h"
#include "haptics.h"
#include "interface.h"
#include "item.h"
#include "memory.h"
#include "message.h"
#include "object.h"
#include "party_member.h"
#include "perk.h"
#include "platform_compat.h"
#include "proto.h"
#include "random.h"
#include "scripts.h"
#include "sfall_config.h"
#include "skill.h"
#include "svga.h"
#include "tile.h"
#include "trait.h"

namespace fallout {

// Provides metadata about stats.
typedef struct StatDescription {
    char* name;
    char* description;
    SkillDexFrameId frmId;
    int minimumValue;
    int maximumValue;
    int defaultValue;
} StatDescription;

// 0x51D53C stat_data
static StatDescription gStatDescriptions[STAT_COUNT] = {
    { nullptr, nullptr, SkillDexFrameId::Strength, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_STRENGTH
    { nullptr, nullptr, SkillDexFrameId::Perception, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_PERCEPTION
    { nullptr, nullptr, SkillDexFrameId::Endurance, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_ENDURANCE
    { nullptr, nullptr, SkillDexFrameId::Charisma, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_CHARISMA
    { nullptr, nullptr, SkillDexFrameId::Intelligence, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_INTELLIGENCE
    { nullptr, nullptr, SkillDexFrameId::Agility, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_AGILITY
    { nullptr, nullptr, SkillDexFrameId::Luck, PRIMARY_STAT_MIN, PRIMARY_STAT_MAX, 5 }, // STAT_LUCK
    { nullptr, nullptr, SkillDexFrameId::HitPoints, 0, 999, 0 }, // STAT_MAXIMUM_HIT_POINTS
    { nullptr, nullptr, SkillDexFrameId::BonusMove, 1, 99, 0 }, // STAT_MAXIMUM_ACTION_POINTS
    { nullptr, nullptr, SkillDexFrameId::ArmorClass, 0, 999, 0 }, // STAT_ARMOR_CLASS
    { nullptr, nullptr, SkillDexFrameId::Unarmed, 0, INT_MAX, 0 }, // STAT_UNARMED_DAMAGE
    { nullptr, nullptr, SkillDexFrameId::MeleeWeapons, 0, 500, 0 }, // STAT_MELEE_DAMAGE
    { nullptr, nullptr, SkillDexFrameId::CarryWeight, 0, 999, 0 }, // STAT_CARRY_WEIGHT
    { nullptr, nullptr, SkillDexFrameId::Sequence, 0, 60, 0 }, // STAT_SEQUENCE
    { nullptr, nullptr, SkillDexFrameId::HealingRate, 0, 30, 0 }, // STAT_HEALING_RATE
    { nullptr, nullptr, SkillDexFrameId::CriticalChance, 0, 100, 0 }, // STAT_CRITICAL_CHANCE
    { nullptr, nullptr, SkillDexFrameId::Empathy, -60, 100, 0 }, // STAT_BETTER_CRITICALS
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD_LASER
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD_FIRE
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD_PLASMA
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD_ELECTRICAL
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD_EMP
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_THRESHOLD_EXPLOSION
    { nullptr, nullptr, SkillDexFrameId::DamageResistance, 0, 90, 0 }, // STAT_DAMAGE_RESISTANCE
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 90, 0 }, // STAT_DAMAGE_RESISTANCE_LASER
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 90, 0 }, // STAT_DAMAGE_RESISTANCE_FIRE
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 90, 0 }, // STAT_DAMAGE_RESISTANCE_PLASMA
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 90, 0 }, // STAT_DAMAGE_RESISTANCE_ELECTRICAL
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 100, 0 }, // STAT_DAMAGE_RESISTANCE_EMP
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 90, 0 }, // STAT_DAMAGE_RESISTANCE_EXPLOSION
    { nullptr, nullptr, SkillDexFrameId::RadResistance, 0, 95, 0 }, // STAT_RADIATION_RESISTANCE
    { nullptr, nullptr, SkillDexFrameId::PoisonResistance, 0, 95, 0 }, // STAT_POISON_RESISTANCE
    { nullptr, nullptr, SkillDexFrameId::Strength, 16, 101, 25 }, // STAT_AGE
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, 1, 0 }, // STAT_GENDER
    { nullptr, nullptr, SkillDexFrameId::HitPoints, 0, 2000, 0 }, // STAT_CURRENT_HIT_POINTS
    { nullptr, nullptr, SkillDexFrameId::Poisoned, 0, 2000, 0 }, // STAT_CURRENT_POISON_LEVEL
    { nullptr, nullptr, SkillDexFrameId::Radiated, 0, 2000, 0 }, // STAT_CURRENT_RADIATION_LEVEL
};

// 0x51D8CC pc_stat_data
static StatDescription gPcStatDescriptions[PC_STAT_COUNT] = {
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, INT_MAX, 0 },
    { nullptr, nullptr, SkillDexFrameId::Strength, 1, PC_LEVEL_MAX, 1 },
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, INT_MAX, 0 },
    { nullptr, nullptr, SkillDexFrameId::Strength, -20, 20, 0 },
    { nullptr, nullptr, SkillDexFrameId::Strength, 0, INT_MAX, 0 },
};

// 0x66817C stat_message_file
static MessageList gStatsMessageList;

// 0x668184
static char* gStatValueDescriptions[PRIMARY_STAT_RANGE];

// 0x6681AC curr_pc_stat
static int gPcStatValues[PC_STAT_COUNT];

static int pcStatMaximums[SAVEABLE_STAT_COUNT];
static int pcStatMinimums[SAVEABLE_STAT_COUNT];
static int npcStatMaximums[SAVEABLE_STAT_COUNT];
static int npcStatMinimums[SAVEABLE_STAT_COUNT];

static int unspentApBonus = 4;
static int unspentApPerkBonus = 4;
static int xpTable[PC_LEVEL_MAX];
static int xpTableThresholds = 0;

static void pcExperienceTableInit();
static int pcGetMaxLevel();
static int pcGetLevelForExperience(int xp);

static std::string_view pcExperienceTableTrimToken(std::string_view token)
{
    size_t first = token.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }

    size_t last = token.find_last_not_of(" \t\r\n");
    return token.substr(first, last - first + 1);
}

static bool pcExperienceTableParseToken(std::string_view token, int* value)
{
    token = pcExperienceTableTrimToken(token);
    if (token.empty()) {
        return false;
    }

    auto result = std::from_chars(token.data(), token.data() + token.size(), *value);
    return result.ec == std::errc() && result.ptr == token.data() + token.size();
}

// SFALL: DerivedStats. A derived stat is
// base + floor(sum((special + shift) * multi)), not below min.
struct DerivedStatFormula {
    int base;
    int min;
    int shift[PRIMARY_STAT_COUNT];
    double multi[PRIMARY_STAT_COUNT];
};

static bool gDerivedStatFormulasLoaded = false;
static bool gDerivedHitPointsUseBonusStats = false;
static DerivedStatFormula gDerivedStatFormulas[STAT_POISON_RESISTANCE + 1];

static void derivedStatFormulasInit();
static int derivedStatCompute(Stat stat, const int* primaryStats);
static void statResetBounds();
static int statGetMaximum(Object* critter, Stat stat);
static int statGetMinimum(Object* critter, Stat stat);

// 0x4AED70
int statsInit()
{
    MessageListItem messageListItem;

    statResetBounds();

    // NOTE: Uninline.
    pcStatsReset();
    pcExperienceTableInit();
    derivedStatFormulasInit();

    if (!messageListInit(&gStatsMessageList)) {
        return -1;
    }

    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s%s", gGameMsgPath, "stat.msg");

    if (!messageListLoad(&gStatsMessageList, path)) {
        return -1;
    }

    for (Stat stat = STAT_FIRST; stat < STAT_COUNT; stat++) {
        gStatDescriptions[stat].name = getmsg(&gStatsMessageList, &messageListItem, 100 + stat);
        gStatDescriptions[stat].description = getmsg(&gStatsMessageList, &messageListItem, 200 + stat);
    }

    for (PcStat pcStat = PC_STAT_FIRST; pcStat < PC_STAT_COUNT; pcStat++) {
        gPcStatDescriptions[pcStat].name = getmsg(&gStatsMessageList, &messageListItem, 400 + pcStat);
        gPcStatDescriptions[pcStat].description = getmsg(&gStatsMessageList, &messageListItem, 500 + pcStat);
    }

    for (int index = PRIMARY_STAT_MIN - 1; index < PRIMARY_STAT_RANGE; index++) {
        gStatValueDescriptions[index] = getmsg(&gStatsMessageList, &messageListItem, 301 + index);
    }

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_STAT, &gStatsMessageList);

    return 0;
}

// 0x4AEEC0
int statsReset()
{
    // NOTE: Uninline.
    pcStatsReset();
    statResetBounds();
    statResetUnspentApBonuses();

    return 0;
}

// 0x4AEEE4
int statsExit()
{
    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_STAT, nullptr);
    messageListFree(&gStatsMessageList);

    return 0;
}

// 0x4AEEF4
int statsLoad(File* stream)
{
    for (int index = 0; index < PC_STAT_COUNT; index++) {
        if (fileReadInt32(stream, &(gPcStatValues[index])) == -1) {
            return -1;
        }
    }

    return 0;
}

// 0x4AEF20
int statsSave(File* stream)
{
    for (int index = 0; index < PC_STAT_COUNT; index++) {
        if (fileWriteInt32(stream, gPcStatValues[index]) == -1) {
            return -1;
        }
    }

    return 0;
}

void statResetUnspentApBonuses()
{
    unspentApBonus = 4;
    unspentApPerkBonus = 4;
}

void statSetUnspentApBonus(int multiplier)
{
    unspentApBonus = multiplier;
}

int statGetUnspentApBonus()
{
    return unspentApBonus;
}

void statSetUnspentApPerkBonus(int multiplier)
{
    unspentApPerkBonus = multiplier;
}

int statGetUnspentApPerkBonus()
{
    return unspentApPerkBonus;
}

static void statResetBounds()
{
    for (int stat = 0; stat < SAVEABLE_STAT_COUNT; stat++) {
        pcStatMaximums[stat] = gStatDescriptions[stat].maximumValue;
        pcStatMinimums[stat] = gStatDescriptions[stat].minimumValue;
        npcStatMaximums[stat] = gStatDescriptions[stat].maximumValue;
        npcStatMinimums[stat] = gStatDescriptions[stat].minimumValue;
    }
}

static int statGetMaximum(Object* critter, Stat stat)
{
    return critter == gDude ? pcStatMaximums[stat] : npcStatMaximums[stat];
}

static int statGetMinimum(Object* critter, Stat stat)
{
    return critter == gDude ? pcStatMinimums[stat] : npcStatMinimums[stat];
}

int statGetConfiguredMaximum(Stat stat, bool npc)
{
    if (stat >= 0 && stat < SAVEABLE_STAT_COUNT) {
        return npc ? npcStatMaximums[stat] : pcStatMaximums[stat];
    }

    return 0;
}

int statGetConfiguredMinimum(Stat stat, bool npc)
{
    if (stat >= 0 && stat < SAVEABLE_STAT_COUNT) {
        return npc ? npcStatMinimums[stat] : pcStatMinimums[stat];
    }

    return 0;
}

void statSetPcMaximum(Stat stat, int maximum)
{
    if (stat >= 0 && stat < SAVEABLE_STAT_COUNT) {
        pcStatMaximums[stat] = maximum;
    }
}

void statSetPcMinimum(Stat stat, int minimum)
{
    if (stat >= 0 && stat < SAVEABLE_STAT_COUNT) {
        pcStatMinimums[stat] = minimum;
    }
}

void statSetNpcMaximum(Stat stat, int maximum)
{
    if (stat >= 0 && stat < SAVEABLE_STAT_COUNT) {
        npcStatMaximums[stat] = maximum;
    }
}

void statSetNpcMinimum(Stat stat, int minimum)
{
    if (stat >= 0 && stat < SAVEABLE_STAT_COUNT) {
        npcStatMinimums[stat] = minimum;
    }
}

static Stat statMirroredShadesStat()
{
    int stat = STAT_CHARISMA;
    configGetInt(&gContentConfig, CONTENT_CONFIG_STATS_SECTION, "mirrored_shades_stat", &stat, STAT_CHARISMA);
    return static_cast<Stat>(stat);
}

// 0x4AEF48
int critterGetStat(Object* critter, Stat stat)
{
    if (ProtoId(critter).objectType() != OBJ_TYPE_CRITTER) {
        return 0;
    }
    int value;
    if (stat >= STAT_FIRST && stat < SAVEABLE_STAT_COUNT) {
        value = critterGetBaseStatWithTraitModifier(critter, stat);
        value += critterGetBonusStat(critter, stat);

        switch (stat) {
        case STAT_PERCEPTION:
            if ((critter->data.critter.combat.results & DAM_BLIND) != DAM_NONE) {
                value -= 5;
            }
            break;
        case STAT_MAXIMUM_ACTION_POINTS:
            if (1) {
                int remainingCarryWeight = critterGetStat(critter, STAT_CARRY_WEIGHT) - objectGetInventoryWeight(critter);
                if (remainingCarryWeight < 0) {
                    value -= -remainingCarryWeight / 40 + 1;
                }
            }
            break;
        case STAT_ARMOR_CLASS:
            if (isInCombat()) {
                if (_combat_whose_turn() != critter) {
                    int armorClassBonus = critter->data.critter.combat.ap * unspentApBonus;

                    if (critter == gDude) {
                        if (perkHasRank(gDude, PERK_HTH_EVADE)) {
                            bool hasWeapon = false;

                            Object* item2 = critterGetItem2(gDude);
                            if (item2 != nullptr) {
                                if (itemGetType(item2) == ITEM_TYPE_WEAPON) {
                                    if (weaponGetAnimationCode(item2) != WeaponAnimation::None) {
                                        hasWeapon = true;
                                    }
                                }
                            }

                            if (!hasWeapon) {
                                Object* item1 = critterGetItem1(gDude);
                                if (item1 != nullptr) {
                                    if (itemGetType(item1) == ITEM_TYPE_WEAPON) {
                                        if (weaponGetAnimationCode(item1) != WeaponAnimation::None) {
                                            hasWeapon = true;
                                        }
                                    }
                                }
                            }

                            if (!hasWeapon) {
                                armorClassBonus += critter->data.critter.combat.ap * perkGetRank(gDude, PERK_HTH_EVADE) * unspentApPerkBonus;
                                value += skillGetValue(gDude, SKILL_UNARMED) / 12;
                            }
                        }
                    }
                    value += armorClassBonus / 4;
                }
            }
            break;
        case STAT_AGE:
            value += gameTimeGetTime() / GAME_TIME_TICKS_PER_YEAR;
            break;
        default:
            break;
        }

        if (critter == gDude) {
            switch (stat) {
            case STAT_STRENGTH:
                if (perkGetRank(critter, PERK_GAIN_STRENGTH)) {
                    value++;
                }

                if (perkGetRank(critter, PERK_ADRENALINE_RUSH)) {
                    if (critterGetStat(critter, STAT_CURRENT_HIT_POINTS) < (critterGetStat(critter, STAT_MAXIMUM_HIT_POINTS) / 2)) {
                        value++;
                    }
                }
                break;
            case STAT_PERCEPTION:
                if (perkGetRank(critter, PERK_GAIN_PERCEPTION)) {
                    value++;
                }
                break;
            case STAT_ENDURANCE:
                if (perkGetRank(critter, PERK_GAIN_ENDURANCE)) {
                    value++;
                }
                break;
            case STAT_CHARISMA:
                if (perkGetRank(critter, PERK_GAIN_CHARISMA)) {
                    value++;
                }
                break;
            case STAT_INTELLIGENCE:
                if (perkGetRank(critter, PERK_GAIN_INTELLIGENCE)) {
                    value++;
                }
                break;
            case STAT_AGILITY:
                if (perkGetRank(critter, PERK_GAIN_AGILITY)) {
                    value++;
                }
                break;
            case STAT_LUCK:
                if (perkGetRank(critter, PERK_GAIN_LUCK)) {
                    value++;
                }
                break;
            default:
                break;
            }

            // Mirrored Shades in a hand give +1 Charisma. Nevada's exe swaps
            // the two blocks of this switch (0x4AF1AA, 0x4AF23A), so there the
            // item in that proto slot gives +1 Luck instead.
            if (stat == statMirroredShadesStat()) {
                if (ProtoId(critterGetItem2(critter)) == ItemProtoTypeId::MirroredShades
                    || ProtoId(critterGetItem1(critter)) == ItemProtoTypeId::MirroredShades) {
                    value++;
                }
            }

            switch (stat) {
            case STAT_MAXIMUM_HIT_POINTS:
                if (perkGetRank(critter, PERK_ALCOHOL_RAISED_HIT_POINTS)) {
                    value += 2;
                }

                if (perkGetRank(critter, PERK_ALCOHOL_RAISED_HIT_POINTS_II)) {
                    value += 4;
                }

                if (perkGetRank(critter, PERK_ALCOHOL_LOWERED_HIT_POINTS)) {
                    value -= 2;
                }

                if (perkGetRank(critter, PERK_ALCOHOL_LOWERED_HIT_POINTS_II)) {
                    value -= 4;
                }

                if (perkGetRank(critter, PERK_AUTODOC_RAISED_HIT_POINTS)) {
                    value += 2;
                }

                if (perkGetRank(critter, PERK_AUTODOC_RAISED_HIT_POINTS_II)) {
                    value += 4;
                }

                if (perkGetRank(critter, PERK_AUTODOC_LOWERED_HIT_POINTS)) {
                    value -= 2;
                }

                if (perkGetRank(critter, PERK_AUTODOC_LOWERED_HIT_POINTS_II)) {
                    value -= 4;
                }
                break;
            case STAT_DAMAGE_RESISTANCE:
            case STAT_DAMAGE_RESISTANCE_EXPLOSION:
                if (perkGetRank(critter, PERK_DERMAL_IMPACT_ARMOR)) {
                    value += 5;
                } else if (perkGetRank(critter, PERK_DERMAL_IMPACT_ASSAULT_ENHANCEMENT)) {
                    value += 10;
                }
                break;
            case STAT_DAMAGE_RESISTANCE_LASER:
            case STAT_DAMAGE_RESISTANCE_FIRE:
            case STAT_DAMAGE_RESISTANCE_PLASMA:
                if (perkGetRank(critter, PERK_PHOENIX_ARMOR_IMPLANTS)) {
                    value += 5;
                } else if (perkGetRank(critter, PERK_PHOENIX_ASSAULT_ENHANCEMENT)) {
                    value += 10;
                }
                break;
            case STAT_RADIATION_RESISTANCE:
                if (perkGetRank(critter, PERK_VAULT_CITY_INOCULATIONS)) {
                    value += perkGetVaultCityInoculationsRadBonus();
                }
                break;
            case STAT_POISON_RESISTANCE:
                if (perkGetRank(critter, PERK_VAULT_CITY_INOCULATIONS)) {
                    value += perkGetVaultCityInoculationsPoisonBonus();
                }
                break;
            default:
                break;
            }
        }

        int minimum = statGetMinimum(critter, stat);
        if (value < minimum) {
            value = minimum;
        } else {
            int maximum = statGetMaximum(critter, stat);
            if (value > maximum) {
                value = maximum;
            }
        }
    } else {
        switch (stat) {
        case STAT_CURRENT_HIT_POINTS:
            value = critterGetHitPoints(critter);
            break;
        case STAT_CURRENT_POISON_LEVEL:
            value = critterGetPoison(critter);
            break;
        case STAT_CURRENT_RADIATION_LEVEL:
            value = critterGetRadiation(critter);
            break;
        default:
            value = 0;
            break;
        }
    }

    return value;
}

// Returns base stat value (accounting for traits if critter is dude).
//
// 0x4AF3E0
int critterGetBaseStatWithTraitModifier(Object* critter, Stat stat)
{
    int value = critterGetBaseStat(critter, stat);

    if (critter == gDude) {
        value += traitGetStatModifier(stat);
    }

    return value;
}

// 0x4AF408
int critterGetBaseStat(Object* critter, Stat stat)
{
    Proto* proto;

    if (stat >= STAT_FIRST && stat < SAVEABLE_STAT_COUNT) {
        protoGetProto(critter, &proto);
        return proto->critter.data.baseStats[stat];
    }

    switch (stat) {
    case STAT_CURRENT_HIT_POINTS:
        return critterGetHitPoints(critter);
    case STAT_CURRENT_POISON_LEVEL:
        return critterGetPoison(critter);
    case STAT_CURRENT_RADIATION_LEVEL:
        return critterGetRadiation(critter);
    default:
        return 0;
    }
}

// 0x4AF474
int critterGetBonusStat(Object* critter, Stat stat)
{
    if (stat >= STAT_FIRST && stat < SAVEABLE_STAT_COUNT) {
        Proto* proto;
        protoGetProto(critter, &proto);
        return proto->critter.data.bonusStats[stat];
    }

    return 0;
}

// 0x4AF4BC
int critterSetBaseStat(Object* critter, Stat stat, int value)
{
    Proto* proto;

    if (!statIsValid(stat)) {
        return -5;
    }

    if (stat >= STAT_FIRST && stat < SAVEABLE_STAT_COUNT) {
        if (stat > STAT_LUCK && stat <= STAT_POISON_RESISTANCE) {
            // Cannot change base value of derived stats. Nevada's exe takes
            // this check out (0x4AF547, 0x4AF54C).
            bool settable = false;
            configGetBool(&gContentConfig, CONTENT_CONFIG_STATS_SECTION, "derived_base_stats_settable", &settable, false);
            if (!settable) {
                return -1;
            }
        }

        if (critter == gDude) {
            value -= traitGetStatModifier(stat);
        }

        if (value < statGetMinimum(critter, stat)) {
            return -2;
        }

        if (value > statGetMaximum(critter, stat)) {
            return -3;
        }

        protoGetProto(critter, &proto);
        proto->critter.data.baseStats[stat] = value;

        if (stat >= STAT_STRENGTH && stat <= STAT_LUCK) {
            critterUpdateDerivedStats(critter);
        }

        return 0;
    }

    switch (stat) {
    case STAT_CURRENT_HIT_POINTS:
        return critterAdjustHitPoints(critter, value - critterGetHitPoints(critter));
    case STAT_CURRENT_POISON_LEVEL:
        return critterAdjustPoison(critter, value - critterGetPoison(critter));
    case STAT_CURRENT_RADIATION_LEVEL:
        return critterAdjustRadiation(critter, value - critterGetRadiation(critter));
    default:
        // Should be unreachable
        return 0;
    }
}

// 0x4AF5D4
int critterIncBaseStat(Object* critter, Stat stat)
{
    int value = critterGetBaseStat(critter, stat);

    if (critter == gDude) {
        value += traitGetStatModifier(stat);
    }

    return critterSetBaseStat(critter, stat, value + 1);
}

// 0x4AF608
int critterDecBaseStat(Object* critter, Stat stat)
{
    int value = critterGetBaseStat(critter, stat);

    if (critter == gDude) {
        value += traitGetStatModifier(stat);
    }

    return critterSetBaseStat(critter, stat, value - 1);
}

// 0x4AF63C
int critterSetBonusStat(Object* critter, Stat stat, int value)
{
    if (!statIsValid(stat)) {
        return -5;
    }

    if (stat >= STAT_FIRST && stat < SAVEABLE_STAT_COUNT) {
        Proto* proto;
        protoGetProto(critter, &proto);
        proto->critter.data.bonusStats[stat] = value;

        if (stat >= STAT_STRENGTH && stat <= STAT_LUCK) {
            critterUpdateDerivedStats(critter);
        }

        return 0;
    }

    switch (stat) {
    case STAT_CURRENT_HIT_POINTS:
        return critterAdjustHitPoints(critter, value);
    case STAT_CURRENT_POISON_LEVEL:
        return critterAdjustPoison(critter, value);
    case STAT_CURRENT_RADIATION_LEVEL:
        return critterAdjustRadiation(critter, value);
    default:
        // Should be unreachable
        return -1;
    }
}

// 0x4AF6CC
void protoCritterDataResetStats(CritterProtoData* data)
{
    for (Stat stat = STAT_FIRST; stat < SAVEABLE_STAT_COUNT; stat++) {
        data->baseStats[stat] = gStatDescriptions[stat].defaultValue;
        data->bonusStats[stat] = 0;
    }
}

static bool derivedStatHasFormula(int stat)
{
    return stat >= STAT_MAXIMUM_HIT_POINTS
        && stat <= STAT_POISON_RESISTANCE
        && (stat < STAT_DAMAGE_THRESHOLD || stat > STAT_DAMAGE_RESISTANCE_EXPLOSION);
}

static void derivedStatFormulasInit()
{
    gDerivedStatFormulasLoaded = false;

    char* statsFile = nullptr;
    configGetString(&gSfallConfig, SFALL_CONFIG_MISC_KEY, SFALL_CONFIG_DERIVED_STATS_FILE_KEY, &statsFile);
    if (statsFile == nullptr || statsFile[0] == '\0') {
        return;
    }

    ScopedConfig config { statsFile, false };
    if (!config) {
        debugPrint("Derived stats config %s not found.\n", statsFile);
        return;
    }

    configGetBool(config.get(), "Main", "HPDependOnBonusStats", &gDerivedHitPointsUseBonusStats, false);

    for (auto& formula : gDerivedStatFormulas) {
        formula = {};
    }

    // The game's own formulas, which the file changes piece by piece.
    gDerivedStatFormulas[STAT_MAXIMUM_HIT_POINTS].base = 15;
    gDerivedStatFormulas[STAT_MAXIMUM_HIT_POINTS].multi[STAT_STRENGTH] = 1;
    gDerivedStatFormulas[STAT_MAXIMUM_HIT_POINTS].multi[STAT_ENDURANCE] = 2;
    gDerivedStatFormulas[STAT_MAXIMUM_ACTION_POINTS].base = 5;
    gDerivedStatFormulas[STAT_MAXIMUM_ACTION_POINTS].multi[STAT_AGILITY] = 0.5;
    gDerivedStatFormulas[STAT_ARMOR_CLASS].multi[STAT_AGILITY] = 1;
    gDerivedStatFormulas[STAT_MELEE_DAMAGE].min = 1;
    gDerivedStatFormulas[STAT_MELEE_DAMAGE].shift[STAT_STRENGTH] = -5;
    gDerivedStatFormulas[STAT_MELEE_DAMAGE].multi[STAT_STRENGTH] = 1;
    gDerivedStatFormulas[STAT_CARRY_WEIGHT].base = 25;
    gDerivedStatFormulas[STAT_CARRY_WEIGHT].multi[STAT_STRENGTH] = 25;
    gDerivedStatFormulas[STAT_SEQUENCE].multi[STAT_PERCEPTION] = 2;
    gDerivedStatFormulas[STAT_HEALING_RATE].min = 1;
    gDerivedStatFormulas[STAT_HEALING_RATE].multi[STAT_ENDURANCE] = 1.0 / 3.0;
    gDerivedStatFormulas[STAT_CRITICAL_CHANCE].multi[STAT_LUCK] = 1;
    gDerivedStatFormulas[STAT_RADIATION_RESISTANCE].multi[STAT_ENDURANCE] = 2;
    gDerivedStatFormulas[STAT_POISON_RESISTANCE].multi[STAT_ENDURANCE] = 5;

    for (int stat = STAT_MAXIMUM_HIT_POINTS; stat <= STAT_POISON_RESISTANCE; stat++) {
        if (!derivedStatHasFormula(stat)) {
            continue;
        }

        DerivedStatFormula* formula = &(gDerivedStatFormulas[stat]);

        char section[8];
        snprintf(section, sizeof(section), "%d", stat);
        configGetInt(config.get(), section, "base", &(formula->base));
        configGetInt(config.get(), section, "min", &(formula->min));

        for (int primaryStat = 0; primaryStat < PRIMARY_STAT_COUNT; primaryStat++) {
            char key[16];
            snprintf(key, sizeof(key), "shift%d", primaryStat);
            configGetInt(config.get(), section, key, &(formula->shift[primaryStat]));
            snprintf(key, sizeof(key), "multi%d", primaryStat);
            configGetDouble(config.get(), section, key, &(formula->multi[primaryStat]));
        }
    }

    gDerivedStatFormulasLoaded = true;
}

static int derivedStatCompute(Stat stat, const int* primaryStats)
{
    const DerivedStatFormula* formula = &(gDerivedStatFormulas[stat]);

    double sum = 0;
    for (int primaryStat = 0; primaryStat < PRIMARY_STAT_COUNT; primaryStat++) {
        sum += (primaryStats[primaryStat] + formula->shift[primaryStat]) * formula->multi[primaryStat];
    }

    // The file's numbers are not bounded; keep the sum where a stat can be.
    sum = std::clamp(floor(sum), -1000000.0, 1000000.0);
    return std::max(formula->base + static_cast<int>(sum), formula->min);
}

// SFALL: DerivedStats. On entering a map sfall gives every critter outside
// the party the hit points its formula makes.
void critterUpdateDerivedHitPoints(Object* critter)
{
    if (!gDerivedStatFormulasLoaded || objectIsPartyMember(critter)) {
        return;
    }

    int primaryStats[PRIMARY_STAT_COUNT];
    for (Stat stat = STAT_STRENGTH; stat < PRIMARY_STAT_COUNT; stat++) {
        primaryStats[stat] = gDerivedHitPointsUseBonusStats
            ? critterGetStat(critter, stat)
            : critterGetBaseStatWithTraitModifier(critter, stat);
    }

    int hitPoints = derivedStatCompute(STAT_MAXIMUM_HIT_POINTS, primaryStats);

    Proto* proto;
    if (protoGetProto(critter, &proto) != -1 && proto->critter.data.baseStats[STAT_MAXIMUM_HIT_POINTS] != hitPoints) {
        proto->critter.data.baseStats[STAT_MAXIMUM_HIT_POINTS] = hitPoints;
        critter->data.critter.hp = hitPoints + proto->critter.data.bonusStats[STAT_MAXIMUM_HIT_POINTS];
    }
}

// 0x4AF6FC
void critterUpdateDerivedStats(Object* critter)
{
    if (gDerivedStatFormulasLoaded) {
        int baseStats[PRIMARY_STAT_COUNT];
        int levelStats[PRIMARY_STAT_COUNT];
        for (Stat stat = STAT_STRENGTH; stat < PRIMARY_STAT_COUNT; stat++) {
            levelStats[stat] = critterGetStat(critter, stat);
            baseStats[stat] = critterGetBaseStatWithTraitModifier(critter, stat);
        }

        Proto* proto;
        protoGetProto(critter, &proto);
        CritterProtoData* data = &(proto->critter.data);

        data->baseStats[STAT_MAXIMUM_HIT_POINTS] = derivedStatCompute(STAT_MAXIMUM_HIT_POINTS, gDerivedHitPointsUseBonusStats ? levelStats : baseStats);
        for (int stat = STAT_MAXIMUM_ACTION_POINTS; stat <= STAT_POISON_RESISTANCE; stat++) {
            if (derivedStatHasFormula(stat)) {
                data->baseStats[stat] = derivedStatCompute(static_cast<Stat>(stat), levelStats);
            }
        }

        return;
    }

    int strength = critterGetStat(critter, STAT_STRENGTH);
    int perception = critterGetStat(critter, STAT_PERCEPTION);
    int endurance = critterGetStat(critter, STAT_ENDURANCE);
    int intelligence = critterGetStat(critter, STAT_INTELLIGENCE);
    int agility = critterGetStat(critter, STAT_AGILITY);
    int luck = critterGetStat(critter, STAT_LUCK);

    Proto* proto;
    protoGetProto(critter, &proto);
    CritterProtoData* data = &(proto->critter.data);

    data->baseStats[STAT_MAXIMUM_HIT_POINTS] = critterGetBaseStatWithTraitModifier(critter, STAT_STRENGTH) + critterGetBaseStatWithTraitModifier(critter, STAT_ENDURANCE) * 2 + 15;
    data->baseStats[STAT_MAXIMUM_ACTION_POINTS] = agility / 2 + 5;
    data->baseStats[STAT_ARMOR_CLASS] = agility;
    data->baseStats[STAT_MELEE_DAMAGE] = std::max(strength - 5, 1);
    data->baseStats[STAT_CARRY_WEIGHT] = 25 * strength + 25;
    data->baseStats[STAT_SEQUENCE] = 2 * perception;
    data->baseStats[STAT_HEALING_RATE] = std::max(endurance / 3, 1);
    data->baseStats[STAT_CRITICAL_CHANCE] = luck;
    data->baseStats[STAT_BETTER_CRITICALS] = 0;
    data->baseStats[STAT_RADIATION_RESISTANCE] = 2 * endurance;
    data->baseStats[STAT_POISON_RESISTANCE] = 5 * endurance;
}

// 0x4AF854
char* statGetName(Stat stat)
{
    return statIsValid(stat) ? gStatDescriptions[stat].name : nullptr;
}

// 0x4AF898
char* statGetDescription(Stat stat)
{
    return statIsValid(stat) ? gStatDescriptions[stat].description : nullptr;
}

// 0x4AF8DC
char* statGetValueDescription(int value)
{
    if (value < PRIMARY_STAT_MIN) {
        value = PRIMARY_STAT_MIN;
    } else if (value > PRIMARY_STAT_MAX) {
        value = PRIMARY_STAT_MAX;
    }

    return gStatValueDescriptions[value - PRIMARY_STAT_MIN];
}

// 0x4AF8FC
int pcGetStat(PcStat pcStat)
{
    return pcStatIsValid(pcStat) ? gPcStatValues[pcStat] : 0;
}

// 0x4AF910
int pcSetStat(PcStat pcStat, int value)
{
    int result;

    if (!pcStatIsValid(pcStat)) {
        return -5;
    }

    if (value < gPcStatDescriptions[pcStat].minimumValue) {
        return -2;
    }

    int maximumValue = pcStat == PC_STAT_LEVEL ? pcGetMaxLevel() : gPcStatDescriptions[pcStat].maximumValue;
    if (value > maximumValue) {
        return -3;
    }

    if (pcStat != PC_STAT_EXPERIENCE || value >= gPcStatValues[PC_STAT_EXPERIENCE]) {
        gPcStatValues[pcStat] = value;
        if (pcStat == PC_STAT_EXPERIENCE) {
            result = pcAddExperienceWithOptions(0, true);
        } else {
            result = 0;
        }
    } else {
        result = pcSetExperience(value);
    }

    return result;
}

// Reset stats.
//
// 0x4AF980
void pcStatsReset()
{
    for (PcStat pcStat = PC_STAT_FIRST; pcStat < PC_STAT_COUNT; pcStat++) {
        gPcStatValues[pcStat] = gPcStatDescriptions[pcStat].defaultValue;
    }
}

static void pcExperienceTableInit()
{
    xpTable[0] = 0;
    xpTableThresholds = 0;

    char* value;
    if (!configGetString(&gContentConfig, CONTENT_CONFIG_STATS_SECTION, "xp_table", &value) || value[0] == '\0') {
        return;
    }

    std::string_view remaining(value);

    while (!remaining.empty() && xpTableThresholds < PC_LEVEL_MAX - 1) {
        size_t comma = remaining.find(',');
        std::string_view token = comma == std::string_view::npos
            ? remaining
            : remaining.substr(0, comma);

        int xp;
        if (pcExperienceTableParseToken(token, &xp)) {
            xpTableThresholds++;
            xpTable[xpTableThresholds] = xp;
        }

        if (comma == std::string_view::npos) {
            break;
        }

        remaining.remove_prefix(comma + 1);
    }
}

static int pcGetMaxLevel()
{
    if (xpTableThresholds == 0) {
        return PC_LEVEL_MAX;
    }

    return xpTableThresholds + 1;
}

static int pcGetLevelForExperience(int xp)
{
    int level = 1;
    int maxLevel = pcGetMaxLevel();
    while (level < maxLevel) {
        int nextLevelXp = pcGetExperienceForLevel(level + 1);
        if (nextLevelXp == -1 || xp < nextLevelXp) {
            break;
        }

        level++;
    }

    return level;
}

// Returns experience to reach next level.
//
// 0x4AF9A0
int pcGetExperienceForNextLevel()
{
    return pcGetExperienceForLevel(gPcStatValues[PC_STAT_LEVEL] + 1);
}

// Returns exp to reach given level.
//
// 0x4AF9A8
int pcGetExperienceForLevel(int level)
{
    if (level < 1 || level > pcGetMaxLevel()) {
        return -1;
    }

    if (xpTableThresholds != 0) {
        return xpTable[level - 1];
    }

    int halfLevel = level / 2;
    if ((level & 1) != 0) {
        return 1000 * halfLevel * level;
    } else {
        return 1000 * halfLevel * (level - 1);
    }
}

// 0x4AF9F4
char* pcStatGetName(PcStat pcStat)
{
    return pcStatIsValid(pcStat) ? gPcStatDescriptions[pcStat].name : nullptr;
}

// 0x4AFA14
char* pcStatGetDescription(PcStat pcStat)
{
    return pcStatIsValid(pcStat) ? gPcStatDescriptions[pcStat].description : nullptr;
}

// 0x4AFA34
SkillDexFrmId statGetFrmId(Stat stat)
{
    return statIsValid(stat) ? gStatDescriptions[stat].frmId : SkillDexFrameId::Invalid;
}

// Roll D10 against specified stat.
//
// This function is intended to be used with one of SPECIAL stats (which are
// capped at 10, hence d10), not with artitrary stat, but does not enforce it.
//
// An optional [modifier] can be supplied as a bonus (or penalty) to the stat's
// value.
//
// Upon return [howMuch] will be set to difference between stat's value
// (accounting for given [modifier]) and d10 roll, which can be positive (or
// zero) when roll succeeds, or negative when roll fails. Set [howMuch] to
// `NULL` if you're not interested in this value.
//
// 0x4AFA78
Roll statRoll(Object* critter, Stat stat, int modifier, int* howMuch)
{
    int value = critterGetStat(critter, stat) + modifier;
    int chance = randomBetween(PRIMARY_STAT_MIN, PRIMARY_STAT_MAX);

    if (howMuch != nullptr) {
        *howMuch = value - chance;
    }

    if (chance <= value) {
        return Roll::Success;
    }

    return Roll::Failure;
}

// 0x4AFAA8
int pcAddExperience(int xp, int* xpGained)
{
    return pcAddExperienceWithOptions(xp, true, xpGained);
}

// 0x4AFAB8
int pcAddExperienceWithOptions(int xp, bool doParty, int* xpGained)
{
    int oldXp = gPcStatValues[PC_STAT_EXPERIENCE];

    int newXp = gPcStatValues[PC_STAT_EXPERIENCE];
    newXp += xp;
    newXp += perkGetRank(gDude, PERK_SWIFT_LEARNER) * 5 * xp / 100;

    if (newXp < gPcStatDescriptions[PC_STAT_EXPERIENCE].minimumValue) {
        newXp = gPcStatDescriptions[PC_STAT_EXPERIENCE].minimumValue;
    }

    if (newXp > gPcStatDescriptions[PC_STAT_EXPERIENCE].maximumValue) {
        newXp = gPcStatDescriptions[PC_STAT_EXPERIENCE].maximumValue;
    }

    gPcStatValues[PC_STAT_EXPERIENCE] = newXp;

    while (gPcStatValues[PC_STAT_LEVEL] < pcGetMaxLevel()) {
        if (newXp < pcGetExperienceForNextLevel()) {
            break;
        }

        if (pcSetStat(PC_STAT_LEVEL, gPcStatValues[PC_STAT_LEVEL] + 1) == 0) {
            characterEditorHandleLevelUp(gPcStatValues[PC_STAT_LEVEL]);

            int maxHpBefore = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);

            // You have gone up a level.
            MessageListItem messageListItem;
            messageListItem.num = 600;
            if (messageListGetItem(&gStatsMessageList, &messageListItem)) {
                displayMonitorAddMessage(messageListItem.text);
            }

            dudeEnableState(DUDE_STATE_LEVEL_UP_AVAILABLE);

            soundPlayFile("levelup");
            hapticsPulse(HAPTIC_PULSE_LEVEL_UP);

            // NOTE: Uninline.
            int endurance = critterGetBaseStatWithTraitModifier(gDude, STAT_ENDURANCE);

            int hpPerLevel = endurance / 2 + 2;
            hpPerLevel += perkGetRank(gDude, PERK_LIFEGIVER) * perkGetLifegiverBonus();

            int bonusHp = critterGetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS);
            critterSetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS, bonusHp + hpPerLevel);

            int maxHpAfter = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);
            critterAdjustHitPoints(gDude, maxHpAfter - maxHpBefore);

            interfaceRenderHitPoints(false);

            // SFALL: Update unarmed attack after leveling up.
            InterfaceItemAction leftItemAction;
            InterfaceItemAction rightItemAction;
            interfaceGetItemActions(&leftItemAction, &rightItemAction);
            interfaceUpdateItems(false, leftItemAction, rightItemAction);

            if (doParty && partyMemberEngineLevelUpEnabled()) {
                _partyMemberIncLevels();
            }
        }
    }

    if (xpGained != nullptr) {
        *xpGained = newXp - oldXp;
    }

    return 0;
}

// 0x4AFC38
int pcSetExperience(int xp)
{
    int oldLevel = gPcStatValues[PC_STAT_LEVEL];
    gPcStatValues[PC_STAT_EXPERIENCE] = xp;

    int newLevel = pcGetLevelForExperience(xp);

    pcSetStat(PC_STAT_LEVEL, newLevel);

    if (newLevel > oldLevel) {
        for (int levelToGrant = oldLevel + 1; levelToGrant <= newLevel; levelToGrant++) {
            characterEditorHandleLevelUp(levelToGrant);
        }
    }

    dudeDisableState(DUDE_STATE_LEVEL_UP_AVAILABLE);

    // NOTE: Uninline.
    int endurance = critterGetBaseStatWithTraitModifier(gDude, STAT_ENDURANCE);

    int hpPerLevel = endurance / 2 + 2;
    hpPerLevel += perkGetRank(gDude, PERK_LIFEGIVER) * perkGetLifegiverBonus();

    int deltaHp = (oldLevel - newLevel) * hpPerLevel;
    critterAdjustHitPoints(gDude, -deltaHp);

    int bonusHp = critterGetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS);

    critterSetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS, bonusHp - deltaHp);

    interfaceRenderHitPoints(false);

    return 0;
}

} // namespace fallout
