#ifndef FALLOUT_CHEAT_CONTROLLER_H_
#define FALLOUT_CHEAT_CONTROLLER_H_

#include <cstddef>

namespace fallout {

enum class CheatCommandType {
    None = 0,
    FullHealUncripple,
    CurePoisonRad,
    AddCaps,
    AddExperience,
    AddSkillPoints,
    AdjustSpecial,
    SpawnItemPack,
    SetSustainToggle,
    ResetAllSustain,
};

enum class CheatItemPack : int {
    Medical = 0,
    Tech = 1,
    Power = 2,
    Count,
};

enum class CheatSustainToggle : int {
    InfiniteCarry = 0,
    InfiniteAp = 1,
    GodMode = 2,
    AlwaysHit = 3,
    Count,
};

struct CheatCommand {
    CheatCommandType type = CheatCommandType::None;
    int paramA = 0;
    int paramB = 0;
};

struct CheatWorldContext {
    bool gameLoaded = false;
    bool hasDude = false;
    bool dudeIsCritter = false;
    bool dudeDeadOrKo = false;
    bool loadingGame = false;
    bool moviePlaying = false;
    bool quitting = false;
    bool modalBlocking = false;
    bool inventoryOrDialogBlocking = false;
};

struct CheatItemSpec {
    int pid;
    int quantity;
};

constexpr int kCheatPrimaryStatMin = 1;
constexpr int kCheatPrimaryStatMax = 10;
constexpr int kCheatInfiniteCarryWeight = 99999;
constexpr int kCheatAlwaysHitPercent = 95;
constexpr size_t kCheatMaxQueueSize = 64;

// Pure logic helpers (verified in CHEAT_CONTROLLER_LOGIC_ONLY unit tests).
int cheatClampPrimaryStat(int value);
int cheatStepPrimaryStat(int current, int delta);
bool cheatEvaluateCanMutateWorld(const CheatWorldContext& ctx);
bool cheatEvaluateCommandRequiresSafeWorld(CheatCommandType type);
bool cheatEvaluateCommandAllowed(CheatCommandType type, const CheatWorldContext& ctx);
const CheatItemSpec* cheatGetItemPackSpecs(CheatItemPack pack, size_t* outCount);

// Enqueues a cheat command without mutating game world state during render.
bool cheatControllerEnqueue(const CheatCommand& command);
size_t cheatControllerQueueSize();
void cheatControllerClearPending();
bool cheatControllerPopPending(CheatCommand* outCommand);

#if !defined(CHEAT_CONTROLLER_LOGIC_ONLY)

// World / modal / mid-barter / mid-dialog safety guards.
CheatWorldContext cheatControllerCaptureWorldContext();
bool cheatControllerCanMutateWorld();
bool cheatControllerIsBlockedByModalOrMode();

// Executes one command or drains all queued commands safely outside renderPresent().
bool cheatControllerExecuteCommand(const CheatCommand& command);
void cheatControllerFlushPending();

// Runtime sustain toggle predicates (100% config-backed, zero SAVE.DAT state).
bool cheatInfiniteCarryActive();
bool cheatInfiniteApActive();
bool cheatGodModeActive();
bool cheatAlwaysHitActive();
void cheatRestoreDudeApIfEnabled();
void cheatResetAllSustainToggles();

#endif // !CHEAT_CONTROLLER_LOGIC_ONLY

} // namespace fallout

#endif /* FALLOUT_CHEAT_CONTROLLER_H_ */
