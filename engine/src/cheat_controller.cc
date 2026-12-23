#include "cheat_controller.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <vector>

#if !defined(CHEAT_CONTROLLER_LOGIC_ONLY)
#include "character_editor.h"
#include "combat.h"
#include "critter.h"
#include "game.h"
#include "game_vars.h"
#include "hero_appearance.h"
#include "interface.h"
#include "item.h"
#include "loadsave.h"
#include "map.h"
#include "movie.h"
#include "mui.h"
#include "mui_notify.h"
#include "object.h"
#include "perk.h"
#include "proto.h"
#include "proto_types.h"
#include "queue.h"
#include "settings.h"
#include "skill.h"
#include "stat.h"
#include "stat_defs.h"
#include "trait.h"
#include "worldmap.h"
#endif

namespace fallout {

namespace {

    std::deque<CheatCommand> gCheatQueue;

    constexpr CheatItemSpec kMedicalPack[] = {
        { 40, 10 },  // Stimpak
        { 144, 5 },  // SuperStimpak
        { 48, 5 },   // Radaway
        { 109, 5 },  // Rad-X
        { 49, 5 },   // Antidote
        { 260, 3 },  // JetAntidote
        { 408, 1 },  // FieldMedicsFirstAidKit
        { 409, 1 },  // ParamedicsBag
    };

    constexpr CheatItemSpec kTechPack[] = {
        { 54, 2 },   // StealthBoy
        { 59, 1 },   // MotionSensor
        { 433, 1 },  // MirroredShades
        { 38, 5 },   // SmallEnergyCell
        { 39, 5 },   // MicroFusionCell
    };

    constexpr CheatItemSpec kPowerPack[] = {
        { 348, 1 },  // AdvancedPowerArmor
        { 390, 1 },  // SolarScorcher
        { 407, 1 },  // MegaPowerFist
        { 38, 5 },   // SmallEnergyCell
    };

    // All PIDs verified in ItemProtoTypeId (proto_types.h).
    constexpr CheatItemSpec kBooksAndToolsPack[] = {
        { 73, 2 },   // BigBookOfScience
        { 76, 2 },   // DeansElectronics
        { 80, 2 },   // FirstAidBook
        { 86, 2 },   // ScoutHandBook
        { 102, 2 },  // GunsAndBullets
        { 91, 1 },   // DoctorsBag
        { 47, 1 },   // FirstAidKit
        { 499, 1 },  // PipBoyLingualEnhancer
    };

    constexpr CheatSingleItemSpec kEndgameSingleItems[] = {
        { 349, -1, 0, 1825, "Adv. Power Armor MKII" },
        { 394, 359, 3, 1826, "M72 Gauss Rifle (+2mm EC)" },
        { 350, 34, 3, 1827, "Bozar (+.223 FMJ)" },
        { 396, 39, 3, 1828, "YK42B Pulse Rifle (+MFC)" },
        { 115, 38, 3, 1829, "Alien Blaster (+SEC)" },
        { 390, -1, 0, 1830, "Solar Scorcher" },
        { 407, 38, 2, 1831, "Mega Power Fist (+SEC)" },
        { 516, -1, 0, 1832, "Pip-Boy Medical Enhancer" },
    };

    constexpr CheatDerivedStatSpec kEditableDerivedStats[] = {
        { 12, 50, 200, 25, 9999, 1791, "Carry Weight" },          // STAT_CARRY_WEIGHT
        { 7, 10, 50, 1, 999, 1792, "Max Hit Points" },            // STAT_MAXIMUM_HIT_POINTS
        { 8, 1, 2, 1, 20, 1793, "Max Action Points" },            // STAT_MAXIMUM_ACTION_POINTS
        { 9, 5, 15, 0, 200, 1794, "Armor Class" },                // STAT_ARMOR_CLASS
        { 15, 5, 15, 0, 100, 1795, "Critical Chance (%)" },       // STAT_CRITICAL_CHANCE
        { 11, 2, 5, 1, 200, 1796, "Melee Damage" },               // STAT_MELEE_DAMAGE
        { 13, 2, 5, 1, 100, 1797, "Sequence" },                   // STAT_SEQUENCE
        { 14, 2, 5, 1, 100, 1798, "Healing Rate" },               // STAT_HEALING_RATE
        { 24, 5, 15, 0, 90, 1799, "Damage Resist (%)" },          // STAT_DAMAGE_RESISTANCE
        { 31, 10, 25, 0, 100, 1800, "Radiation Resist (%)" },     // STAT_RADIATION_RESISTANCE
        { 32, 10, 25, 0, 100, 1801, "Poison Resist (%)" },        // STAT_POISON_RESISTANCE
    };

} // namespace

int cheatClampPrimaryStat(int value)
{
    return std::clamp(value, kCheatPrimaryStatMin, kCheatPrimaryStatMax);
}

int cheatStepPrimaryStat(int current, int delta)
{
    return cheatClampPrimaryStat(current + delta);
}

bool cheatEvaluateCanMutateWorld(const CheatWorldContext& ctx)
{
    return ctx.gameLoaded
        && ctx.hasDude
        && ctx.dudeIsCritter
        && !ctx.dudeDeadOrKo
        && !ctx.loadingGame
        && !ctx.moviePlaying
        && !ctx.quitting
        && !ctx.modalBlocking;
}

bool cheatEvaluateCommandRequiresSafeWorld(CheatCommandType type)
{
    switch (type) {
    case CheatCommandType::FullHealUncripple:
    case CheatCommandType::CurePoisonRad:
    case CheatCommandType::CureAllAddictions:
    case CheatCommandType::AddCaps:
    case CheatCommandType::AddExperience:
    case CheatCommandType::AddSkillPoints:
    case CheatCommandType::AdjustPerkOwed:
    case CheatCommandType::AdjustAge:
    case CheatCommandType::ToggleGender:
    case CheatCommandType::RechargeCarFuel:
    case CheatCommandType::AdjustSpecial:
    case CheatCommandType::MaxAllSpecial:
    case CheatCommandType::AdjustDerivedBonus:
    case CheatCommandType::ResetDerivedBonuses:
    case CheatCommandType::AdjustSkillValue:
    case CheatCommandType::ApplySkillPreset:
    case CheatCommandType::ToggleTagSkill:
    case CheatCommandType::AdjustPerkRank:
    case CheatCommandType::ToggleTrait:
    case CheatCommandType::AdjustKarma:
    case CheatCommandType::ClearInfamy:
    case CheatCommandType::AdjustCurrentTownRep:
    case CheatCommandType::RefillHeldWeaponAndSpawnAmmo:
    case CheatCommandType::SpawnItemPack:
    case CheatCommandType::SpawnSingleItem:
    case CheatCommandType::RevertSessionSnapshot:
        return true;
    case CheatCommandType::SetSustainToggle:
    case CheatCommandType::ResetAllSustain:
    case CheatCommandType::None:
        return false;
    }
    return true;
}

bool cheatEvaluateCommandAllowed(CheatCommandType type, const CheatWorldContext& ctx)
{
    if (type == CheatCommandType::None) {
        return false;
    }
    if (!cheatEvaluateCommandRequiresSafeWorld(type)) {
        return !ctx.quitting && !ctx.loadingGame;
    }
    return cheatEvaluateCanMutateWorld(ctx) && !ctx.inventoryOrDialogBlocking;
}

const CheatItemSpec* cheatGetItemPackSpecs(CheatItemPack pack, size_t* outCount)
{
    switch (pack) {
    case CheatItemPack::Medical:
        if (outCount != nullptr) {
            *outCount = sizeof(kMedicalPack) / sizeof(kMedicalPack[0]);
        }
        return kMedicalPack;
    case CheatItemPack::Tech:
        if (outCount != nullptr) {
            *outCount = sizeof(kTechPack) / sizeof(kTechPack[0]);
        }
        return kTechPack;
    case CheatItemPack::Power:
        if (outCount != nullptr) {
            *outCount = sizeof(kPowerPack) / sizeof(kPowerPack[0]);
        }
        return kPowerPack;
    case CheatItemPack::BooksAndTools:
        if (outCount != nullptr) {
            *outCount = sizeof(kBooksAndToolsPack) / sizeof(kBooksAndToolsPack[0]);
        }
        return kBooksAndToolsPack;
    default:
        if (outCount != nullptr) {
            *outCount = 0;
        }
        return nullptr;
    }
}

const CheatSingleItemSpec* cheatGetEndgameSingleItems(size_t* outCount)
{
    if (outCount != nullptr) {
        *outCount = sizeof(kEndgameSingleItems) / sizeof(kEndgameSingleItems[0]);
    }
    return kEndgameSingleItems;
}

const CheatDerivedStatSpec* cheatGetEditableDerivedStats(size_t* outCount)
{
    if (outCount != nullptr) {
        *outCount = sizeof(kEditableDerivedStats) / sizeof(kEditableDerivedStats[0]);
    }
    return kEditableDerivedStats;
}

bool cheatIsEquipmentOrAddictionPerk(int perkId)
{
    // Addiction perks: 53..57 in enum (WAIT: let's match perk_defs.h exact indices!).
    // PERK_NUKA_COLA_ADDICTION=53 .. PERK_RADAWAY_ADDICTION=57
    // PERK_WEAPON_LONG_RANGE=58 .. PERK_ARMOR_ADVANCED_II=69
    // PERK_JET_ADDICTION=70, PERK_TRAGIC_ADDICTION=71, PERK_ARMOR_CHARISMA=72
    // PERK_ALCOHOL_LOWERED_HIT_POINTS=110,111, PERK_AUTODOC_LOWERED_HIT_POINTS=114,115
    // PERK_WEAPON_ENHANCED_KNOCKOUT=117
    if (perkId >= 53 && perkId <= 72) {
        return true;
    }
    if (perkId == 110 || perkId == 111 || perkId == 114 || perkId == 115 || perkId == 117) {
        return true;
    }
    return false;
}

bool cheatIsCuratedSpecialPerk(int perkId)
{
    // Exact enum indices from perk_defs.h:
    // 73: GECKO_SKINNING, 74: DERMAL_IMPACT_ARMOR, 75: DERMAL_IMPACT_ASSAULT_ENHANCEMENT,
    // 76: PHOENIX_ARMOR_IMPLANTS, 77: PHOENIX_ASSAULT_ENHANCEMENT, 78: VAULT_CITY_INOCULATIONS,
    // 107: VAULT_CITY_TRAINING, 108: ALCOHOL_RAISED_HIT_POINTS, 109: ALCOHOL_RAISED_HIT_POINTS_II,
    // 112: AUTODOC_RAISED_HIT_POINTS, 113: AUTODOC_RAISED_HIT_POINTS_II,
    // 116: EXPERT_EXCREMENT_EXPEDITOR
    switch (perkId) {
    case 73:
    case 74:
    case 75:
    case 76:
    case 77:
    case 78:
    case 107:
    case 108:
    case 109:
    case 112:
    case 113:
    case 116:
        return true;
    default:
        return false;
    }
}

bool cheatIsEditableStandardPerk(int perkId, int rawMaxRank, int minLevel)
{
    if (perkId < 0 || perkId >= 119) {
        return false;
    }
    if (cheatIsEquipmentOrAddictionPerk(perkId) || cheatIsCuratedSpecialPerk(perkId)) {
        return false;
    }
    // Exclude PERK_MUTATE (52, no-op outside level-up; Traits has its own tab)
    // and PERK_HERE_AND_NOW (92, one-shot XP bump; Status tab has +XP buttons).
    if (perkId == 52 || perkId == 92) {
        return false;
    }
    // Allow PERK_TAG (51) so users can toggle 4th tag skill cleanly, and exclude F1 stubs (minLevel >= 100).
    if (rawMaxRank < 1 || minLevel < 0 || minLevel >= 100) {
        return false;
    }
    return true;
}

int cheatGetEffectiveMaxPerkRank(int perkId, int rawMaxRank, int minLevel)
{
    if (cheatIsCuratedSpecialPerk(perkId)) {
        return 1;
    }
    if (cheatIsEditableStandardPerk(perkId, rawMaxRank, minLevel)) {
        return rawMaxRank;
    }
    return 0;
}

bool cheatComputeTaggedSkillsToggle(const int currentTagged[kCheatNumTagSlotsMax], int maxSlots, int skillId, int outTagged[kCheatNumTagSlotsMax])
{
    int slots = std::clamp(maxSlots, 3, kCheatNumTagSlotsMax);
    for (int i = 0; i < kCheatNumTagSlotsMax; i++) {
        outTagged[i] = -1;
    }

    int count = 0;
    for (int i = 0; i < slots; i++) {
        int s = currentTagged[i];
        if (s < 0 || s >= 18) {
            continue;
        }
        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (outTagged[j] == s) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            outTagged[count++] = s;
        }
    }

    if (skillId < 0 || skillId >= 18) {
        return false;
    }

    int foundIdx = -1;
    for (int i = 0; i < count; i++) {
        if (outTagged[i] == skillId) {
            foundIdx = i;
            break;
        }
    }

    if (foundIdx >= 0) {
        for (int i = foundIdx; i + 1 < count; i++) {
            outTagged[i] = outTagged[i + 1];
        }
        outTagged[count - 1] = -1;
        return true;
    }

    if (count >= slots) {
        return false;
    }

    outTagged[count] = skillId;
    return true;
}

bool cheatComputeTraitsToggle(const int currentTraits[kCheatNumTraitSlots], int traitId, int outTraits[kCheatNumTraitSlots])
{
    outTraits[0] = -1;
    outTraits[1] = -1;

    int count = 0;
    for (int i = 0; i < kCheatNumTraitSlots; i++) {
        int t = currentTraits[i];
        if (t < 0 || t >= 16) {
            continue;
        }
        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (outTraits[j] == t) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            outTraits[count++] = t;
        }
    }

    if (traitId < 0 || traitId >= 16) {
        return false;
    }

    int foundIdx = -1;
    for (int i = 0; i < count; i++) {
        if (outTraits[i] == traitId) {
            foundIdx = i;
            break;
        }
    }

    if (foundIdx >= 0) {
        for (int i = foundIdx; i + 1 < count; i++) {
            outTraits[i] = outTraits[i + 1];
        }
        outTraits[count - 1] = -1;
        return true;
    }

    if (count >= kCheatNumTraitSlots) {
        return false;
    }

    outTraits[count] = traitId;
    return true;
}

void cheatComputeKarmaTierFlags(int karma, int outFlags[kCheatKarmaTierCount])
{
    for (int i = 0; i < kCheatKarmaTierCount; i++) {
        outFlags[i] = 0;
    }
    if (karma >= 1000) {
        outFlags[0] = 1; // GVAR_KARMA_HOLY_WARRIOR
    } else if (karma >= 750) {
        outFlags[1] = 1; // GVAR_KARMA_GUARDIAN_OF_THE_WASTES
    } else if (karma >= 500) {
        outFlags[2] = 1; // GVAR_KARMA_SHIELD_OF_HOPE
    } else if (karma >= 250) {
        outFlags[3] = 1; // GVAR_KARMA_DEFENDER
    } else if (karma > -250) {
        outFlags[4] = 1; // GVAR_KARMA_WANDERER
    } else if (karma > -500) {
        outFlags[5] = 1; // GVAR_KARMA_BETRAYER
    } else if (karma > -750) {
        outFlags[6] = 1; // GVAR_KARMA_SWORD_OF_DESPAIR
    } else if (karma > -1000) {
        outFlags[7] = 1; // GVAR_KARMA_SCOURGE_OF_THE_WASTE
    } else {
        outFlags[8] = 1; // GVAR_KARMA_DEMON_SPAWN
    }
}

int cheatResolveDefaultAmmoPidForCaliber(int caliber)
{
    switch (caliber) {
    case 1: return 14;   // CALIBER_TYPE_ROCKET -> Explosive Rocket
    case 2: return 32;   // CALIBER_TYPE_FLAMETHROWER_FUEL
    case 3: return 38;   // CALIBER_TYPE_C_ENERGY_CELL -> SEC
    case 4: return 39;   // CALIBER_TYPE_D_ENERGY_CELL -> MFC
    case 5: return 34;   // CALIBER_TYPE_223 -> .223 FMJ
    case 6: return 35;   // CALIBER_TYPE_5_MM -> 5mm JHP
    case 8: return 29;   // CALIBER_TYPE_10_MM -> 10mm JHP
    case 9: return 31;   // CALIBER_TYPE_44_CAL -> .44 Magnum JHP
    case 10: return 33;  // CALIBER_TYPE_14_MM -> 14mm AP
    case 11: return 95;  // CALIBER_TYPE_12_GAUGE -> 12 ga. Shells
    case 12: return 360; // CALIBER_TYPE_9_MM -> 9mm ball
    case 13: return 163; // CALIBER_TYPE_BB -> BBs
    case 14: return 357; // CALIBER_TYPE_45_CAL -> .45 Caliber
    case 15: return 359; // CALIBER_TYPE_2_MM -> 2mm EC
    case 16: return 358; // CALIBER_TYPE_4_7_MM_CASELESS
    case 17: return 361; // CALIBER_TYPE_NH_NEEDLER -> HN Needler
    case 18: return 363; // CALIBER_TYPE_7_62 -> 7.62mm
    default: return -1;
    }
}

bool cheatControllerEnqueue(const CheatCommand& command)
{
    if (command.type == CheatCommandType::None) {
        return false;
    }
    if (gCheatQueue.size() >= kCheatMaxQueueSize) {
        return false;
    }
    gCheatQueue.push_back(command);
    return true;
}

size_t cheatControllerQueueSize()
{
    return gCheatQueue.size();
}

void cheatControllerClearPending()
{
    gCheatQueue.clear();
}

bool cheatControllerPopPending(CheatCommand* outCommand)
{
    if (gCheatQueue.empty()) {
        return false;
    }
    if (outCommand != nullptr) {
        *outCommand = gCheatQueue.front();
    }
    gCheatQueue.pop_front();
    return true;
}

#if !defined(CHEAT_CONTROLLER_LOGIC_ONLY)

namespace {

    constexpr GameGlobalVar kKarmaTierGvars[kCheatKarmaTierCount] = {
        GVAR_KARMA_HOLY_WARRIOR,
        GVAR_KARMA_GUARDIAN_OF_THE_WASTES,
        GVAR_KARMA_SHIELD_OF_HOPE,
        GVAR_KARMA_DEFENDER,
        GVAR_KARMA_WANDERER,
        GVAR_KARMA_BETRAYER,
        GVAR_KARMA_SWORD_OF_DESPAIR,
        GVAR_KARMA_SCOURGE_OF_THE_WASTE,
        GVAR_KARMA_DEMON_SPAWN,
    };

    struct TownRepMapEntry {
        GameGlobalVar gvar;
        City city;
    };

    constexpr TownRepMapEntry kTownRepMap[kCheatTownRepCount] = {
        { GVAR_TOWN_REP_ARROYO, CITY_ARROYO },
        { GVAR_TOWN_REP_KLAMATH, CITY_KLAMATH },
        { GVAR_TOWN_REP_THE_DEN, CITY_DEN },
        { GVAR_TOWN_REP_VAULT_CITY, CITY_VAULT_CITY },
        { GVAR_TOWN_REP_GECKO, CITY_GECKO },
        { GVAR_TOWN_REP_MODOC, CITY_MODOC },
        { GVAR_TOWN_REP_SIERRA_BASE, CITY_SIERRA_ARMY_BASE },
        { GVAR_TOWN_REP_BROKEN_HILLS, CITY_BROKEN_HILLS },
        { GVAR_TOWN_REP_NEW_RENO, CITY_NEW_RENO },
        { GVAR_TOWN_REP_REDDING, CITY_REDDING },
        { GVAR_TOWN_REP_NCR, CITY_NEW_CALIFORNIA_REPUBLIC },
        { GVAR_TOWN_REP_VAULT_13, CITY_VAULT_13 },
        { GVAR_TOWN_REP_SAN_FRANCISCO, CITY_SAN_FRANCISCO },
        { GVAR_TOWN_REP_ABBEY, CITY_ABBEY },
        { GVAR_TOWN_REP_EPA, CITY_ENV_PROTECTION_AGENCY },
        { GVAR_TOWN_REP_PRIMITIVE_TRIBE, CITY_PRIMITIVE_TRIBE },
        { GVAR_TOWN_REP_RAIDERS, CITY_RAIDERS },
        { GVAR_TOWN_REP_VAULT_15, CITY_VAULT_15 },
        { GVAR_TOWN_REP_GHOST_FARM, CITY_MODOC_GHOST_TOWN },
    };

    struct SessionSnapshot {
        bool valid = false;
        int baseStats[SAVEABLE_STAT_COUNT] = {};
        int bonusStats[SAVEABLE_STAT_COUNT] = {};
        int skills[SKILL_COUNT] = {};
        int currentHp = 0;
        int gender = 0;
        int pcLevel = 1;
        int pcExperience = 0;
        int pcUnspentSkillPoints = 0;
        int pcKarma = 0;
        int perkOwed = 0;
        std::vector<int> owedPerkLevels;
        int perkRanks[PERK_COUNT] = {};
        Skill taggedSkills[NUM_TAGGED_SKILLS] = {};
        Trait selectedTraits[TRAITS_MAX_SELECTED_COUNT] = {};
        int playerKarmaGvar = 0;
        int karmaTierFlags[kCheatKarmaTierCount] = {};
        int childkillerGvar = 0;
        int partyChildkillerGvar = 0;
        int childKillsCount = 0;
        int slaverGvar = 0;
        int berserkerGvar = 0;
        int goodMonsterGvar = 0;
        int townReps[kCheatTownRepCount] = {};
        int carFuel = 0;
    };

    SessionSnapshot gSessionSnapshot;

    bool isWorldUiVisible()
    {
        return interfaceBarEnabled() && !GameMode::isInGameMode(GameMode::kWorldmap);
    }

    void notifyCheatStatus(int msgId, const char* fallback, MuiNoticeKind kind)
    {
        muiNotify(muiText(msgId, fallback), kind);
    }

    void refreshDudeHud()
    {
        if (!isWorldUiVisible() || gDude == nullptr) {
            return;
        }
        interfaceRenderHitPoints(false);
        indicatorBarRefresh();
        _intface_update_ammo_lights();
        if (isInCombat()) {
            interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
        }
    }

    void clampDudeHpToMax()
    {
        if (gDude == nullptr) {
            return;
        }
        int maxHp = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);
        int curHp = critterGetHitPoints(gDude);
        if (curHp > maxHp) {
            critterAdjustHitPoints(gDude, maxHp - curHp);
        }
    }

    int findMatchingAmmoPid(Object* weapon)
    {
        if (weapon == nullptr || itemGetType(weapon) != ITEM_TYPE_WEAPON) {
            return -1;
        }
        Proto* wProto = nullptr;
        if (protoGetProto(weapon, &wProto) != 0 || wProto == nullptr) {
            return -1;
        }
        CaliberType caliber = wProto->item.data.weapon.caliber;
        if (caliber <= CALIBER_TYPE_NONE) {
            return -1;
        }

        auto isValidAmmoPidForCaliber = [caliber](int candidatePid) {
            if (candidatePid <= 0) {
                return false;
            }
            Proto* aProto = nullptr;
            if (protoGetProto(ProtoId(candidatePid), &aProto) != 0 || aProto == nullptr) {
                return false;
            }
            return aProto->item.type == ITEM_TYPE_AMMO && aProto->item.data.ammo.caliber == caliber;
        };

        if (isValidAmmoPidForCaliber(weapon->data.item.weapon.ammoTypePid)) {
            return weapon->data.item.weapon.ammoTypePid;
        }
        if (isValidAmmoPidForCaliber(wProto->item.data.weapon.ammoTypePid)) {
            return wProto->item.data.weapon.ammoTypePid;
        }
        int fallbackPid = cheatResolveDefaultAmmoPidForCaliber(static_cast<int>(caliber));
        if (isValidAmmoPidForCaliber(fallbackPid)) {
            return fallbackPid;
        }
        int maxItemId = proto_max_id(OBJ_TYPE_ITEM);
        for (int pid = 1; pid < maxItemId && pid < 1000; pid++) {
            if (isValidAmmoPidForCaliber(pid)) {
                return pid;
            }
        }
        return -1;
    }

    bool spawnItemToDude(int pid, int quantity)
    {
        if (pid <= 0 || quantity <= 0 || gDude == nullptr) {
            return false;
        }
        Proto* proto = nullptr;
        ProtoId protoId(pid);
        if (protoGetProto(protoId, &proto) != 0 || proto == nullptr) {
            return false;
        }
        Object* item = nullptr;
        if (objectCreateWithProtoId(&item, protoId) != 0 || item == nullptr) {
            return false;
        }
        _obj_disconnect(item, nullptr);
        if (itemAdd(gDude, item, quantity) == 0) {
            return true;
        }
        objectDestroy(item, nullptr);
        return false;
    }

    bool executeFullHealUncripple()
    {
        int maxHp = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);
        int curHp = critterGetHitPoints(gDude);
        if (curHp < maxHp) {
            critterAdjustHitPoints(gDude, maxHp - curHp);
        }
        gDude->data.critter.combat.results &= ~(DAM_CRIP | DAM_BLIND | DAM_KNOCKED_OUT | DAM_KNOCKED_DOWN);
        gDude->data.critter.combat.maneuver &= ~CRITTER_MANUEVER_FLEEING;
        refreshDudeHud();
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeCurePoisonRad()
    {
        int poison = critterGetPoison(gDude);
        if (poison > 0) {
            critterAdjustPoison(gDude, -poison);
        }
        queueClearByEventType(EVENT_TYPE_POISON, nullptr);

        int radiation = critterGetRadiation(gDude);
        if (radiation > 0) {
            critterAdjustRadiation(gDude, -radiation);
        }
        queueClearByEventType(EVENT_TYPE_RADIATION, radiationClearDamage);

        Proto* proto = nullptr;
        if (protoGetProto(gDude, &proto) == 0 && proto != nullptr) {
            proto->critter.data.flags &= ~CRITTER_DUDE_RADIATED;
        }

        refreshDudeHud();
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeCureAllAddictions()
    {
        if (!itemCureDudeAllAddictions()) {
            return false;
        }
        clampDudeHpToMax();
        refreshDudeHud();
        notifyCheatStatus(1789, "All addictions cured", MuiNoticeKind::Log);
        return true;
    }

    bool executeAddCaps(int amount)
    {
        if (amount <= 0) {
            return false;
        }
        if (itemCapsAdjust(gDude, amount) != 0) {
            return false;
        }
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeAddExperience(int amount)
    {
        if (amount <= 0) {
            return false;
        }
        if (pcAddExperience(amount) != 0) {
            return false;
        }
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeAdjustSkillPoints(int delta)
    {
        if (delta == 0) {
            return false;
        }
        int current = pcGetStat(PC_STAT_UNSPENT_SKILL_POINTS);
        int target = std::clamp(current + delta, 0, kCheatSkillPointMax);
        if (target == current) {
            return false;
        }
        if (pcSetStat(PC_STAT_UNSPENT_SKILL_POINTS, target) != 0) {
            return false;
        }
        return true;
    }

    bool executeAdjustPerkOwed(int delta)
    {
        if (delta == 0) {
            return false;
        }
        // Trigger legacy perk owed migration so owedPerkLevels.size() matches owed count.
        (void)characterEditorGetOwedPerkLevels();
        int current = characterEditorGetPerkOwed();
        int target = std::clamp(current + delta, 0, kCheatPerkOwedMax);
        if (target == current) {
            return false;
        }
        characterEditorSetPerkOwed(target);
        return true;
    }

    bool executeAdjustAge(int delta)
    {
        if (delta == 0) {
            return false;
        }
        bool changed = false;
        int steps = std::abs(delta);
        int dir = delta > 0 ? 1 : -1;
        for (int i = 0; i < steps; i++) {
            int effAge = critterGetStat(gDude, STAT_AGE);
            if ((dir < 0 && effAge <= kCheatAgeMin) || (dir > 0 && effAge >= kCheatAgeMax)) {
                break;
            }
            if (!characterEditorAdjustAge(dir)) {
                break;
            }
            changed = true;
        }
        return changed;
    }

    bool executeToggleGender()
    {
        if (isInCombat()) {
            notifyCheatStatus(1833, "Exit combat before switching gender", MuiNoticeKind::Warning);
            return false;
        }
        int cur = critterGetStat(gDude, STAT_GENDER);
        int next = (cur == GENDER_FEMALE) ? GENDER_MALE : GENDER_FEMALE;
        characterEditorSetGender(next);
        refreshDudeHud();
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeRechargeCarFuel()
    {
        if (gameGetGlobalVar(GVAR_PLAYER_GOT_CAR) == 0) {
            notifyCheatStatus(1790, "Acquire the Highwayman first", MuiNoticeKind::Warning);
            return false;
        }
        wmCarSetGas(CAR_FUEL_MAX);
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeAdjustSpecial(int statIndex, int delta)
    {
        if (statIndex < 0 || statIndex >= PRIMARY_STAT_COUNT || delta == 0) {
            return false;
        }
        Stat stat = static_cast<Stat>(statIndex);
        int currentBase = critterGetBaseStatWithTraitModifier(gDude, stat);
        int target = cheatStepPrimaryStat(currentBase, delta);
        if (target == currentBase) {
            return false;
        }
        if (critterSetBaseStat(gDude, stat, target) != 0) {
            return false;
        }
        clampDudeHpToMax();
        refreshDudeHud();
        return true;
    }

    bool executeMaxAllSpecial()
    {
        bool changed = false;
        for (int i = 0; i < PRIMARY_STAT_COUNT; i++) {
            Stat st = static_cast<Stat>(i);
            if (critterGetBaseStatWithTraitModifier(gDude, st) < kCheatPrimaryStatMax) {
                if (critterSetBaseStat(gDude, st, kCheatPrimaryStatMax) == 0) {
                    changed = true;
                }
            }
        }
        clampDudeHpToMax();
        refreshDudeHud();
        if (changed) {
            notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        }
        return changed;
    }

    bool executeAdjustDerivedBonus(int statId, int delta)
    {
        if (delta == 0 || !statIsValid(statId)) {
            return false;
        }
        size_t count = 0;
        const CheatDerivedStatSpec* specs = cheatGetEditableDerivedStats(&count);
        const CheatDerivedStatSpec* found = nullptr;
        for (size_t i = 0; i < count; i++) {
            if (specs[i].statId == statId) {
                found = &specs[i];
                break;
            }
        }
        if (found == nullptr) {
            return false;
        }
        Stat st = static_cast<Stat>(statId);
        int curBonus = critterGetBonusStat(gDude, st);
        int curEff = critterGetStat(gDude, st);
        int nextEff = std::clamp(curEff + delta, found->minEffective, found->maxEffective);
        int actualDelta = nextEff - curEff;
        if (actualDelta == 0) {
            return false;
        }
        if (critterSetBonusStat(gDude, st, curBonus + actualDelta) != 0) {
            return false;
        }
        clampDudeHpToMax();
        refreshDudeHud();
        return true;
    }

    bool executeResetDerivedBonuses()
    {
        size_t count = 0;
        const CheatDerivedStatSpec* specs = cheatGetEditableDerivedStats(&count);
        for (size_t i = 0; i < count; i++) {
            Stat st = static_cast<Stat>(specs[i].statId);
            int baseline = perkGetCritterBonusStatContribution(gDude, st) + itemGetDudeQueuedDrugStatDelta(st);
            if (st == STAT_MAXIMUM_HIT_POINTS) {
                int lifegiverRank = perkGetRank(gDude, PERK_LIFEGIVER);
                if (lifegiverRank > 0) {
                    int levelsWithLifegiver = std::max(1, pcGetStat(PC_STAT_LEVEL) - 11);
                    int maxLifegiverBonus = lifegiverRank * perkGetLifegiverBonus() * levelsWithLifegiver;
                    int curBonus = critterGetBonusStat(gDude, st);
                    if (curBonus > baseline) {
                        baseline += std::min(curBonus - baseline, maxLifegiverBonus);
                    }
                }
            }
            critterSetBonusStat(gDude, st, baseline);
        }
        clampDudeHpToMax();
        refreshDudeHud();
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool setSkillToTargetValue(Skill skill, int targetValue)
    {
        if (!skillIsValid(skill)) {
            return false;
        }
        Proto* proto = nullptr;
        if (protoGetProto(gDude, &proto) != 0 || proto == nullptr) {
            return false;
        }
        int clampedTarget = std::clamp(targetValue, kCheatSkillMin, kCheatSkillMax);
        int cur = skillGetValue(gDude, skill);
        if (cur == clampedTarget) {
            return false;
        }

        int guard = 400;
        if (clampedTarget > cur) {
            while (guard-- > 0 && skillGetValue(gDude, skill) < clampedTarget && proto->critter.data.skills[skill] < 350) {
                proto->critter.data.skills[skill] += 1;
            }
        } else {
            while (guard-- > 0 && skillGetValue(gDude, skill) > clampedTarget && proto->critter.data.skills[skill] > -100) {
                proto->critter.data.skills[skill] -= 1;
            }
        }
        return skillGetValue(gDude, skill) != cur;
    }

    bool executeAdjustSkillValue(int skillId, int delta)
    {
        if (!skillIsValid(skillId) || delta == 0) {
            return false;
        }
        Skill sk = static_cast<Skill>(skillId);
        int cur = skillGetValue(gDude, sk);
        return setSkillToTargetValue(sk, cur + delta);
    }

    bool executeApplySkillPreset(int presetId)
    {
        int start = 0;
        int end = SKILL_COUNT;
        int target = 150;
        if (presetId == 0) {
            start = 0;
            end = 6; // Combat skills
            target = 150;
        } else if (presetId == 1) {
            start = 6;
            end = SKILL_COUNT; // Utility skills
            target = 150;
        } else if (presetId == 2) {
            start = 0;
            end = SKILL_COUNT;
            target = 200;
        } else {
            return false;
        }

        bool changed = false;
        for (int s = start; s < end; s++) {
            Skill sk = static_cast<Skill>(s);
            if (skillGetValue(gDude, sk) < target) {
                if (setSkillToTargetValue(sk, target)) {
                    changed = true;
                }
            }
        }
        if (changed) {
            notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        }
        return changed;
    }

    bool executeToggleTagSkill(int skillId)
    {
        if (!skillIsValid(skillId)) {
            return false;
        }
        Skill current[NUM_TAGGED_SKILLS];
        skillsGetTagged(current, NUM_TAGGED_SKILLS);
        int curInts[kCheatNumTagSlotsMax];
        int outInts[kCheatNumTagSlotsMax];
        for (int i = 0; i < NUM_TAGGED_SKILLS; i++) {
            curInts[i] = static_cast<int>(current[i]);
        }
        int maxSlots = perkGetRank(gDude, PERK_TAG) > 0 ? NUM_TAGGED_SKILLS : DEFAULT_TAGGED_SKILLS;
        if (!cheatComputeTaggedSkillsToggle(curInts, maxSlots, skillId, outInts)) {
            notifyCheatStatus(1805, "Tag skill slots are full", MuiNoticeKind::Warning);
            return false;
        }
        Skill next[NUM_TAGGED_SKILLS];
        for (int i = 0; i < NUM_TAGGED_SKILLS; i++) {
            next[i] = static_cast<Skill>(outInts[i]);
        }
        skillsSetTagged(next, NUM_TAGGED_SKILLS);
        return true;
    }

    bool executeAdjustPerkRank(int perkId, int delta)
    {
        if (!perkIsValid(perkId) || delta == 0) {
            return false;
        }
        Perk perk = static_cast<Perk>(perkId);
        int maxRank = cheatGetEffectiveMaxPerkRank(perkId, perkGetMaxRank(perk), perkGetMinLevel(perk));
        if (maxRank <= 0) {
            return false;
        }

        int curRank = perkGetRank(gDude, perk);
        if (delta > 0) {
            if (curRank >= maxRank) {
                return false;
            }
            if (perkAddForce(gDude, perk) != 0) {
                return false;
            }
            if (perk == PERK_LIFEGIVER) {
                int bonus = perkGetLifegiverBonus();
                critterSetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS, critterGetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS) + bonus);
                critterAdjustHitPoints(gDude, bonus);
            }
        } else {
            if (curRank <= 0) {
                return false;
            }
            if (perkRemove(gDude, perk) != 0) {
                return false;
            }
            if (perk == PERK_LIFEGIVER) {
                int bonus = perkGetLifegiverBonus();
                critterSetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS, critterGetBonusStat(gDude, STAT_MAXIMUM_HIT_POINTS) - bonus);
            } else if (perk == PERK_TAG && perkGetRank(gDude, PERK_TAG) == 0) {
                Skill tagged[NUM_TAGGED_SKILLS];
                skillsGetTagged(tagged, NUM_TAGGED_SKILLS);
                tagged[NUM_TAGGED_SKILLS - 1] = SKILL_INVALID;
                skillsSetTagged(tagged, NUM_TAGGED_SKILLS);
            }
        }
        critterUpdateDerivedStats(gDude);
        clampDudeHpToMax();
        refreshDudeHud();
        return true;
    }

    bool executeToggleTrait(int traitId)
    {
        if (!traitIsValid(traitId)) {
            return false;
        }
        Trait t0 = TRAIT_INVALID;
        Trait t1 = TRAIT_INVALID;
        traitsGetSelected(&t0, &t1);
        int curInts[kCheatNumTraitSlots] = { static_cast<int>(t0), static_cast<int>(t1) };
        int outInts[kCheatNumTraitSlots] = { -1, -1 };
        if (!cheatComputeTraitsToggle(curInts, traitId, outInts)) {
            notifyCheatStatus(1811, "At most 2 traits can be selected", MuiNoticeKind::Warning);
            return false;
        }
        traitsSetSelected(static_cast<Trait>(outInts[0]), static_cast<Trait>(outInts[1]));
        critterUpdateDerivedStats(gDude);
        clampDudeHpToMax();
        refreshDudeHud();
        return true;
    }

    bool executeAdjustKarma(int amount, bool resetToZero)
    {
        int current = gameGetGlobalVar(GVAR_PLAYER_REPUTATION);
        int target = resetToZero ? 0 : std::clamp(current + amount, kCheatKarmaMin, kCheatKarmaMax);
        gameSetGlobalVar(GVAR_PLAYER_REPUTATION, target);
        pcSetStat(PC_STAT_KARMA, target);
        int flags[kCheatKarmaTierCount] = {};
        cheatComputeKarmaTierFlags(target, flags);
        for (int i = 0; i < kCheatKarmaTierCount; i++) {
            gameSetGlobalVar(kKarmaTierGvars[i], flags[i]);
        }
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeClearInfamy(CheatInfamyKind kind)
    {
        switch (kind) {
        case CheatInfamyKind::Childkiller:
            gameSetGlobalVar(GVAR_CHILDKILLER_REPUTATION, 0);
            gameSetGlobalVar(GVAR_PARTY_CHILDKILLER, 0);
            killsSetByType(KILL_TYPE_CHILD, 0);
            break;
        case CheatInfamyKind::Slaver:
            gameSetGlobalVar(GVAR_REPUTATION_SLAVER, 0);
            break;
        case CheatInfamyKind::Berserker:
            gameSetGlobalVar(GVAR_BERSERKER_REPUTATION, 0);
            if (gameGetGlobalVar(GVAR_GOOD_MONSTER) > gameGetGlobalVar(GVAR_BAD_MONSTER)) {
                gameSetGlobalVar(GVAR_GOOD_MONSTER, 0);
            }
            break;
        default:
            return false;
        }
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeAdjustCurrentTownRep(int amount, bool resetToZero)
    {
        int cityId = -1;
        int gvar = cheatGetCurrentTownRepGvar(&cityId);
        if (gvar < 0) {
            notifyCheatStatus(1820, "No town reputation for this map", MuiNoticeKind::Warning);
            return false;
        }
        GameGlobalVar gv = static_cast<GameGlobalVar>(gvar);
        int current = gameGetGlobalVar(gv);
        int target = resetToZero ? 0 : std::clamp(current + amount, kCheatTownRepMin, kCheatTownRepMax);
        gameSetGlobalVar(gv, target);
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeRefillHeldWeaponAndSpawnAmmo()
    {
        Object* hands[2] = { critterGetItem1(gDude), critterGetItem2(gDude) };
        int refilled = 0;
        for (Object* w : hands) {
            if (w == nullptr || itemGetType(w) != ITEM_TYPE_WEAPON) {
                continue;
            }
            int cap = ammoGetCapacity(w);
            if (cap <= 0) {
                continue;
            }
            int ammoPid = findMatchingAmmoPid(w);
            if (w->data.item.weapon.ammoTypePid <= 0 && ammoPid > 0) {
                w->data.item.weapon.ammoTypePid = ammoPid;
            }
            ammoSetQuantity(w, cap);
            if (ammoPid > 0) {
                spawnItemToDude(ammoPid, 5);
            }
            refilled++;
        }
        if (refilled == 0) {
            notifyCheatStatus(1818, "No magazine weapon equipped", MuiNoticeKind::Warning);
            return false;
        }
        refreshDudeHud();
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeSpawnItemPack(CheatItemPack pack)
    {
        size_t count = 0;
        const CheatItemSpec* specs = cheatGetItemPackSpecs(pack, &count);
        if (specs == nullptr || count == 0) {
            return false;
        }

        int addedCount = 0;
        for (size_t i = 0; i < count; i++) {
            if (spawnItemToDude(specs[i].pid, specs[i].quantity)) {
                addedCount++;
            }
        }

        if (addedCount == 0) {
            notifyCheatStatus(1745, "Failed to add item pack (missing proto or world not ready)", MuiNoticeKind::Warning);
            return false;
        }

        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeSpawnSingleItem(int specIndex)
    {
        size_t count = 0;
        const CheatSingleItemSpec* specs = cheatGetEndgameSingleItems(&count);
        if (specs == nullptr || specIndex < 0 || static_cast<size_t>(specIndex) >= count) {
            return false;
        }
        const CheatSingleItemSpec& spec = specs[specIndex];
        if (!spawnItemToDude(spec.pid, 1)) {
            notifyCheatStatus(1745, "Failed to add item pack (missing proto or world not ready)", MuiNoticeKind::Warning);
            return false;
        }
        if (spec.companionAmmoPid > 0 && spec.companionAmmoQty > 0) {
            spawnItemToDude(spec.companionAmmoPid, spec.companionAmmoQty);
        }
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
        return true;
    }

    bool executeSetSustainToggle(CheatSustainToggle toggle, bool enabled)
    {
        switch (toggle) {
        case CheatSustainToggle::InfiniteCarry:
            settings.handheld.cheat_infinite_carry = enabled;
            break;
        case CheatSustainToggle::InfiniteAp:
            settings.handheld.cheat_infinite_ap = enabled;
            if (enabled) {
                cheatRestoreDudeApIfEnabled();
            }
            break;
        case CheatSustainToggle::GodMode:
            settings.handheld.cheat_god_mode = enabled;
            break;
        case CheatSustainToggle::AlwaysHit:
            settings.handheld.cheat_always_hit = enabled;
            break;
        case CheatSustainToggle::InfiniteAmmo:
            settings.handheld.cheat_infinite_ammo = enabled;
            if (enabled) {
                cheatRestoreDudeAmmoIfEnabled();
            }
            break;
        case CheatSustainToggle::InfiniteCarFuel:
            settings.handheld.cheat_infinite_car_fuel = enabled;
            if (enabled && gGameLoaded && gameGetGlobalVar(GVAR_PLAYER_GOT_CAR) != 0) {
                wmCarSetGas(CAR_FUEL_MAX);
            }
            break;
        default:
            return false;
        }
        settingsSave();
        return true;
    }

} // namespace

int cheatGetCurrentTownRepGvar(int* outCityId)
{
    if (outCityId != nullptr) {
        *outCityId = -1;
    }
    if (!gGameLoaded) {
        return -1;
    }
    City city = CITY_INVALID;
    if (wmMatchAreaContainingMapIdx(static_cast<Map>(mapGetCurrentMap()), &city) != 0) {
        return -1;
    }
    if (outCityId != nullptr) {
        *outCityId = static_cast<int>(city);
    }
    for (int i = 0; i < kCheatTownRepCount; i++) {
        if (kTownRepMap[i].city == city) {
            return static_cast<int>(kTownRepMap[i].gvar);
        }
    }
    return -1;
}

void cheatControllerCaptureSessionSnapshot()
{
    gSessionSnapshot = SessionSnapshot{};
    if (!gGameLoaded || gDude == nullptr || ProtoId(gDude).objectType() != OBJ_TYPE_CRITTER) {
        return;
    }
    Proto* proto = nullptr;
    if (protoGetProto(gDude, &proto) != 0 || proto == nullptr) {
        return;
    }

    std::memcpy(gSessionSnapshot.baseStats, proto->critter.data.baseStats, sizeof(gSessionSnapshot.baseStats));
    std::memcpy(gSessionSnapshot.bonusStats, proto->critter.data.bonusStats, sizeof(gSessionSnapshot.bonusStats));
    std::memcpy(gSessionSnapshot.skills, proto->critter.data.skills, sizeof(gSessionSnapshot.skills));
    gSessionSnapshot.currentHp = critterGetHitPoints(gDude);
    gSessionSnapshot.gender = critterGetBaseStat(gDude, STAT_GENDER);
    gSessionSnapshot.pcLevel = pcGetStat(PC_STAT_LEVEL);
    gSessionSnapshot.pcExperience = pcGetStat(PC_STAT_EXPERIENCE);
    gSessionSnapshot.pcUnspentSkillPoints = pcGetStat(PC_STAT_UNSPENT_SKILL_POINTS);
    gSessionSnapshot.pcKarma = pcGetStat(PC_STAT_KARMA);
    gSessionSnapshot.owedPerkLevels = characterEditorGetOwedPerkLevels();
    gSessionSnapshot.perkOwed = characterEditorGetPerkOwed();
    for (int p = PERK_FIRST; p < PERK_COUNT; p++) {
        gSessionSnapshot.perkRanks[p] = perkGetRank(gDude, static_cast<Perk>(p));
    }
    skillsGetTagged(gSessionSnapshot.taggedSkills, NUM_TAGGED_SKILLS);
    traitsGetSelected(&gSessionSnapshot.selectedTraits[0], &gSessionSnapshot.selectedTraits[1]);
    gSessionSnapshot.playerKarmaGvar = gameGetGlobalVar(GVAR_PLAYER_REPUTATION);
    for (int i = 0; i < kCheatKarmaTierCount; i++) {
        gSessionSnapshot.karmaTierFlags[i] = gameGetGlobalVar(kKarmaTierGvars[i]);
    }
    gSessionSnapshot.childkillerGvar = gameGetGlobalVar(GVAR_CHILDKILLER_REPUTATION);
    gSessionSnapshot.partyChildkillerGvar = gameGetGlobalVar(GVAR_PARTY_CHILDKILLER);
    gSessionSnapshot.childKillsCount = killsGetByType(KILL_TYPE_CHILD);
    gSessionSnapshot.slaverGvar = gameGetGlobalVar(GVAR_REPUTATION_SLAVER);
    gSessionSnapshot.berserkerGvar = gameGetGlobalVar(GVAR_BERSERKER_REPUTATION);
    gSessionSnapshot.goodMonsterGvar = gameGetGlobalVar(GVAR_GOOD_MONSTER);
    for (int i = 0; i < kCheatTownRepCount; i++) {
        gSessionSnapshot.townReps[i] = gameGetGlobalVar(kTownRepMap[i].gvar);
    }
    gSessionSnapshot.carFuel = wmCarGasAmount();
    gSessionSnapshot.valid = true;
}

bool cheatControllerHasSessionSnapshot()
{
    return gSessionSnapshot.valid;
}

bool cheatControllerHasSessionChanges()
{
    if (!gSessionSnapshot.valid || !gGameLoaded || gDude == nullptr) {
        return false;
    }
    Proto* proto = nullptr;
    if (protoGetProto(gDude, &proto) != 0 || proto == nullptr) {
        return false;
    }
    if (std::memcmp(gSessionSnapshot.baseStats, proto->critter.data.baseStats, sizeof(gSessionSnapshot.baseStats)) != 0
        || std::memcmp(gSessionSnapshot.bonusStats, proto->critter.data.bonusStats, sizeof(gSessionSnapshot.bonusStats)) != 0
        || std::memcmp(gSessionSnapshot.skills, proto->critter.data.skills, sizeof(gSessionSnapshot.skills)) != 0) {
        return true;
    }
    if (gSessionSnapshot.pcLevel != pcGetStat(PC_STAT_LEVEL)
        || gSessionSnapshot.pcExperience != pcGetStat(PC_STAT_EXPERIENCE)
        || gSessionSnapshot.pcUnspentSkillPoints != pcGetStat(PC_STAT_UNSPENT_SKILL_POINTS)
        || gSessionSnapshot.pcKarma != pcGetStat(PC_STAT_KARMA)
        || gSessionSnapshot.perkOwed != characterEditorGetPerkOwed()
        || gSessionSnapshot.gender != critterGetBaseStat(gDude, STAT_GENDER)) {
        return true;
    }
    for (int p = PERK_FIRST; p < PERK_COUNT; p++) {
        if (gSessionSnapshot.perkRanks[p] != perkGetRank(gDude, static_cast<Perk>(p))) {
            return true;
        }
    }
    Skill curTagged[NUM_TAGGED_SKILLS];
    skillsGetTagged(curTagged, NUM_TAGGED_SKILLS);
    if (std::memcmp(gSessionSnapshot.taggedSkills, curTagged, sizeof(curTagged)) != 0) {
        return true;
    }
    Trait curTraits[TRAITS_MAX_SELECTED_COUNT];
    traitsGetSelected(&curTraits[0], &curTraits[1]);
    if (curTraits[0] != gSessionSnapshot.selectedTraits[0] || curTraits[1] != gSessionSnapshot.selectedTraits[1]) {
        return true;
    }
    if (gSessionSnapshot.playerKarmaGvar != gameGetGlobalVar(GVAR_PLAYER_REPUTATION)
        || gSessionSnapshot.childkillerGvar != gameGetGlobalVar(GVAR_CHILDKILLER_REPUTATION)
        || gSessionSnapshot.childKillsCount != killsGetByType(KILL_TYPE_CHILD)
        || gSessionSnapshot.slaverGvar != gameGetGlobalVar(GVAR_REPUTATION_SLAVER)
        || gSessionSnapshot.berserkerGvar != gameGetGlobalVar(GVAR_BERSERKER_REPUTATION)
        || gSessionSnapshot.carFuel != wmCarGasAmount()) {
        return true;
    }
    for (int i = 0; i < kCheatTownRepCount; i++) {
        if (gSessionSnapshot.townReps[i] != gameGetGlobalVar(kTownRepMap[i].gvar)) {
            return true;
        }
    }
    return false;
}

bool cheatControllerRevertSessionSnapshot()
{
    if (!gSessionSnapshot.valid || !gGameLoaded || gDude == nullptr) {
        return false;
    }
    Proto* proto = nullptr;
    if (protoGetProto(gDude, &proto) != 0 || proto == nullptr) {
        return false;
    }

    int curGender = critterGetBaseStat(gDude, STAT_GENDER);
    std::memcpy(proto->critter.data.baseStats, gSessionSnapshot.baseStats, sizeof(gSessionSnapshot.baseStats));
    std::memcpy(proto->critter.data.bonusStats, gSessionSnapshot.bonusStats, sizeof(gSessionSnapshot.bonusStats));
    std::memcpy(proto->critter.data.skills, gSessionSnapshot.skills, sizeof(gSessionSnapshot.skills));

    for (int p = PERK_FIRST; p < PERK_COUNT; p++) {
        perkSetRankRaw(gDude, static_cast<Perk>(p), gSessionSnapshot.perkRanks[p]);
    }
    skillsSetTagged(gSessionSnapshot.taggedSkills, NUM_TAGGED_SKILLS);
    traitsSetSelected(gSessionSnapshot.selectedTraits[0], gSessionSnapshot.selectedTraits[1]);

    pcSetStat(PC_STAT_LEVEL, gSessionSnapshot.pcLevel);
    pcSetStat(PC_STAT_EXPERIENCE, gSessionSnapshot.pcExperience);
    pcSetStat(PC_STAT_UNSPENT_SKILL_POINTS, gSessionSnapshot.pcUnspentSkillPoints);
    pcSetStat(PC_STAT_KARMA, gSessionSnapshot.pcKarma);
    characterEditorSetOwedPerkLevels(gSessionSnapshot.owedPerkLevels);
    characterEditorSetPerkOwed(gSessionSnapshot.perkOwed);

    gameSetGlobalVar(GVAR_PLAYER_REPUTATION, gSessionSnapshot.playerKarmaGvar);
    for (int i = 0; i < kCheatKarmaTierCount; i++) {
        gameSetGlobalVar(kKarmaTierGvars[i], gSessionSnapshot.karmaTierFlags[i]);
    }
    gameSetGlobalVar(GVAR_CHILDKILLER_REPUTATION, gSessionSnapshot.childkillerGvar);
    gameSetGlobalVar(GVAR_PARTY_CHILDKILLER, gSessionSnapshot.partyChildkillerGvar);
    killsSetByType(KILL_TYPE_CHILD, gSessionSnapshot.childKillsCount);
    gameSetGlobalVar(GVAR_REPUTATION_SLAVER, gSessionSnapshot.slaverGvar);
    gameSetGlobalVar(GVAR_BERSERKER_REPUTATION, gSessionSnapshot.berserkerGvar);
    gameSetGlobalVar(GVAR_GOOD_MONSTER, gSessionSnapshot.goodMonsterGvar);
    for (int i = 0; i < kCheatTownRepCount; i++) {
        gameSetGlobalVar(kTownRepMap[i].gvar, gSessionSnapshot.townReps[i]);
    }
    wmCarSetGas(gSessionSnapshot.carFuel);

    critterUpdateDerivedStats(gDude);
    int curHp = critterGetHitPoints(gDude);
    int maxHp = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);
    int targetHp = std::clamp(gSessionSnapshot.currentHp, 1, std::max(1, maxHp));
    if (curHp != targetHp) {
        critterAdjustHitPoints(gDude, targetHp - curHp);
    }
    if (curGender != gSessionSnapshot.gender) {
        heroAppearanceReset();
    }
    refreshDudeHud();
    notifyCheatStatus(1788, "Reverted changes from this session", MuiNoticeKind::Log);
    return true;
}

CheatWorldContext cheatControllerCaptureWorldContext()
{
    CheatWorldContext ctx;
    ctx.gameLoaded = gGameLoaded;
    ctx.hasDude = (gDude != nullptr);
    ctx.dudeIsCritter = (gDude != nullptr && ProtoId(gDude).objectType() == OBJ_TYPE_CRITTER);
    ctx.dudeDeadOrKo = (gDude != nullptr)
        && (critterIsDead(gDude) || (gDude->data.critter.combat.results & (DAM_DEAD | DAM_KNOCKED_OUT)) != 0);
    ctx.loadingGame = _isLoadingGame() || mapIsLoading();
    ctx.moviePlaying = (_moviePlaying() != 0);
    ctx.quitting = (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE);
    ctx.modalBlocking = GameMode::isInGameMode(
        GameMode::kSaveGame
        | GameMode::kLoadGame
        | GameMode::kEditor
        | GameMode::kHero
        | GameMode::kPipboy
        | GameMode::kHelp);
    ctx.inventoryOrDialogBlocking = GameMode::isInGameMode(
        GameMode::kDialog
        | GameMode::kBarter
        | GameMode::kLoot
        | GameMode::kInventory
        | GameMode::kSpecial
        | GameMode::kDialogReview);
    return ctx;
}

bool cheatControllerCanMutateWorld()
{
    return cheatEvaluateCanMutateWorld(cheatControllerCaptureWorldContext());
}

bool cheatControllerIsBlockedByModalOrMode()
{
    CheatWorldContext ctx = cheatControllerCaptureWorldContext();
    return !cheatEvaluateCanMutateWorld(ctx) || ctx.inventoryOrDialogBlocking;
}

bool cheatControllerExecuteCommand(const CheatCommand& command)
{
    if (!settings.handheld.cheats_enabled) {
        return false;
    }

    CheatWorldContext ctx = cheatControllerCaptureWorldContext();
    if (!cheatEvaluateCommandAllowed(command.type, ctx)) {
        if (ctx.inventoryOrDialogBlocking) {
            notifyCheatStatus(1743, "Close dialog, barter, loot, or inventory before editing", MuiNoticeKind::Warning);
        } else {
            notifyCheatStatus(1714, "Available in-game only", MuiNoticeKind::Warning);
        }
        return false;
    }

    switch (command.type) {
    case CheatCommandType::FullHealUncripple:
        return executeFullHealUncripple();
    case CheatCommandType::CurePoisonRad:
        return executeCurePoisonRad();
    case CheatCommandType::CureAllAddictions:
        return executeCureAllAddictions();
    case CheatCommandType::AddCaps:
        return executeAddCaps(command.paramA);
    case CheatCommandType::AddExperience:
        return executeAddExperience(command.paramA);
    case CheatCommandType::AddSkillPoints:
        return executeAdjustSkillPoints(command.paramA);
    case CheatCommandType::AdjustPerkOwed:
        return executeAdjustPerkOwed(command.paramA);
    case CheatCommandType::AdjustAge:
        return executeAdjustAge(command.paramA);
    case CheatCommandType::ToggleGender:
        return executeToggleGender();
    case CheatCommandType::RechargeCarFuel:
        return executeRechargeCarFuel();
    case CheatCommandType::AdjustSpecial:
        return executeAdjustSpecial(command.paramA, command.paramB);
    case CheatCommandType::MaxAllSpecial:
        return executeMaxAllSpecial();
    case CheatCommandType::AdjustDerivedBonus:
        return executeAdjustDerivedBonus(command.paramA, command.paramB);
    case CheatCommandType::ResetDerivedBonuses:
        return executeResetDerivedBonuses();
    case CheatCommandType::AdjustSkillValue:
        return executeAdjustSkillValue(command.paramA, command.paramB);
    case CheatCommandType::ApplySkillPreset:
        return executeApplySkillPreset(command.paramA);
    case CheatCommandType::ToggleTagSkill:
        return executeToggleTagSkill(command.paramA);
    case CheatCommandType::AdjustPerkRank:
        return executeAdjustPerkRank(command.paramA, command.paramB);
    case CheatCommandType::ToggleTrait:
        return executeToggleTrait(command.paramA);
    case CheatCommandType::AdjustKarma:
        return executeAdjustKarma(command.paramA, command.paramB != 0);
    case CheatCommandType::ClearInfamy:
        return executeClearInfamy(static_cast<CheatInfamyKind>(command.paramA));
    case CheatCommandType::AdjustCurrentTownRep:
        return executeAdjustCurrentTownRep(command.paramA, command.paramB != 0);
    case CheatCommandType::RefillHeldWeaponAndSpawnAmmo:
        return executeRefillHeldWeaponAndSpawnAmmo();
    case CheatCommandType::SpawnItemPack:
        return executeSpawnItemPack(static_cast<CheatItemPack>(command.paramA));
    case CheatCommandType::SpawnSingleItem:
        return executeSpawnSingleItem(command.paramA);
    case CheatCommandType::SetSustainToggle:
        return executeSetSustainToggle(static_cast<CheatSustainToggle>(command.paramA), command.paramB != 0);
    case CheatCommandType::ResetAllSustain:
        cheatResetAllSustainToggles();
        notifyCheatStatus(1742, "All sustain toggles disabled", MuiNoticeKind::Log);
        return true;
    case CheatCommandType::RevertSessionSnapshot:
        return cheatControllerRevertSessionSnapshot();
    case CheatCommandType::None:
        return false;
    }
    return false;
}

void cheatControllerFlushPending()
{
    CheatCommand cmd;
    while (cheatControllerPopPending(&cmd)) {
        cheatControllerExecuteCommand(cmd);
    }
}

bool cheatInfiniteCarryActive()
{
    return settings.handheld.cheats_enabled && settings.handheld.cheat_infinite_carry;
}

bool cheatInfiniteApActive()
{
    return settings.handheld.cheats_enabled && settings.handheld.cheat_infinite_ap;
}

bool cheatGodModeActive()
{
    return settings.handheld.cheats_enabled && settings.handheld.cheat_god_mode;
}

bool cheatAlwaysHitActive()
{
    return settings.handheld.cheats_enabled && settings.handheld.cheat_always_hit;
}

bool cheatInfiniteAmmoActive()
{
    return settings.handheld.cheats_enabled && settings.handheld.cheat_infinite_ammo;
}

bool cheatInfiniteCarFuelActive()
{
    return settings.handheld.cheats_enabled && settings.handheld.cheat_infinite_car_fuel;
}

void cheatRestoreDudeApIfEnabled()
{
    if (!cheatInfiniteApActive() || settings.handheld.combat_auto) {
        return;
    }
    if (!gGameLoaded || gDude == nullptr || !isInCombat() || _combat_whose_turn() != gDude) {
        return;
    }
    int maxAp = critterGetStat(gDude, STAT_MAXIMUM_ACTION_POINTS);
    if (gDude->data.critter.combat.ap < maxAp) {
        gDude->data.critter.combat.ap = maxAp;
        if (isWorldUiVisible()) {
            interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
        }
    }
}

void cheatRestoreDudeAmmoIfEnabled()
{
    if (!cheatInfiniteAmmoActive() || !gGameLoaded || gDude == nullptr) {
        return;
    }
    Object* hands[2] = { critterGetItem1(gDude), critterGetItem2(gDude) };
    bool updated = false;
    for (Object* w : hands) {
        if (w == nullptr || itemGetType(w) != ITEM_TYPE_WEAPON) {
            continue;
        }
        int cap = ammoGetCapacity(w);
        if (cap <= 0) {
            continue;
        }
        if (w->data.item.weapon.ammoTypePid <= 0) {
            int ammoPid = findMatchingAmmoPid(w);
            if (ammoPid > 0) {
                w->data.item.weapon.ammoTypePid = ammoPid;
            }
        }
        if (ammoGetQuantity(w) < cap) {
            ammoSetQuantity(w, cap);
            updated = true;
        }
    }
    if (updated && isWorldUiVisible()) {
        _intface_update_ammo_lights();
    }
}

void cheatResetAllSustainToggles()
{
    settings.handheld.cheat_infinite_carry = false;
    settings.handheld.cheat_infinite_ap = false;
    settings.handheld.cheat_god_mode = false;
    settings.handheld.cheat_always_hit = false;
    settings.handheld.cheat_infinite_ammo = false;
    settings.handheld.cheat_infinite_car_fuel = false;
    settingsSave();
}

#endif // !CHEAT_CONTROLLER_LOGIC_ONLY

} // namespace fallout
