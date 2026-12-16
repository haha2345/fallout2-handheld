#include "cheat_controller.h"

#include <algorithm>
#include <deque>

#if !defined(CHEAT_CONTROLLER_LOGIC_ONLY)
#include "combat.h"
#include "critter.h"
#include "game.h"
#include "interface.h"
#include "item.h"
#include "loadsave.h"
#include "map.h"
#include "movie.h"
#include "mui.h"
#include "mui_notify.h"
#include "object.h"
#include "proto.h"
#include "proto_types.h"
#include "queue.h"
#include "settings.h"
#include "stat.h"
#include "stat_defs.h"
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
    case CheatCommandType::AddCaps:
    case CheatCommandType::AddExperience:
    case CheatCommandType::AddSkillPoints:
    case CheatCommandType::AdjustSpecial:
    case CheatCommandType::SpawnItemPack:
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
    default:
        if (outCount != nullptr) {
            *outCount = 0;
        }
        return nullptr;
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

    bool isWorldUiVisible()
    {
        return interfaceBarEnabled() && !GameMode::isInGameMode(GameMode::kWorldmap);
    }

    void notifyCheatStatus(int msgId, const char* fallback, MuiNoticeKind kind)
    {
        muiNotify(muiText(msgId, fallback), kind);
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
        if (isWorldUiVisible()) {
            interfaceRenderHitPoints(false);
        }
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

        if (isWorldUiVisible()) {
            indicatorBarRefresh();
            interfaceRenderHitPoints(false);
        }
        notifyCheatStatus(1744, "Cheat applied", MuiNoticeKind::Log);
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

    bool executeAddSkillPoints(int amount)
    {
        if (amount <= 0) {
            return false;
        }
        int current = pcGetStat(PC_STAT_UNSPENT_SKILL_POINTS);
        int target = std::clamp(current + amount, 0, 999);
        if (pcSetStat(PC_STAT_UNSPENT_SKILL_POINTS, target) != 0) {
            return false;
        }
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
        int maxHp = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);
        int curHp = critterGetHitPoints(gDude);
        if (curHp > maxHp) {
            critterAdjustHitPoints(gDude, maxHp - curHp);
        }
        if (isWorldUiVisible()) {
            interfaceRenderHitPoints(false);
            if (isInCombat()) {
                interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
            }
        }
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
            Proto* proto = nullptr;
            ProtoId pid(specs[i].pid);
            if (protoGetProto(pid, &proto) != 0 || proto == nullptr) {
                continue;
            }
            Object* item = nullptr;
            if (objectCreateWithProtoId(&item, pid) != 0 || item == nullptr) {
                continue;
            }
            _obj_disconnect(item, nullptr);
            if (itemAdd(gDude, item, specs[i].quantity) == 0) {
                addedCount++;
            } else {
                objectDestroy(item, nullptr);
            }
        }

        if (addedCount == 0) {
            notifyCheatStatus(1745, "Failed to add item pack (missing proto or world not ready)", MuiNoticeKind::Warning);
            return false;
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
        default:
            return false;
        }
        settingsSave();
        return true;
    }

} // namespace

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
    case CheatCommandType::AddCaps:
        return executeAddCaps(command.paramA);
    case CheatCommandType::AddExperience:
        return executeAddExperience(command.paramA);
    case CheatCommandType::AddSkillPoints:
        return executeAddSkillPoints(command.paramA);
    case CheatCommandType::AdjustSpecial:
        return executeAdjustSpecial(command.paramA, command.paramB);
    case CheatCommandType::SpawnItemPack:
        return executeSpawnItemPack(static_cast<CheatItemPack>(command.paramA));
    case CheatCommandType::SetSustainToggle:
        return executeSetSustainToggle(static_cast<CheatSustainToggle>(command.paramA), command.paramB != 0);
    case CheatCommandType::ResetAllSustain:
        cheatResetAllSustainToggles();
        notifyCheatStatus(1742, "All sustain toggles disabled", MuiNoticeKind::Log);
        return true;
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

void cheatResetAllSustainToggles()
{
    settings.handheld.cheat_infinite_carry = false;
    settings.handheld.cheat_infinite_ap = false;
    settings.handheld.cheat_god_mode = false;
    settings.handheld.cheat_always_hit = false;
    settingsSave();
}

#endif // !CHEAT_CONTROLLER_LOGIC_ONLY

} // namespace fallout
