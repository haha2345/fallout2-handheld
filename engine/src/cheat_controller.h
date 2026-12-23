#ifndef FALLOUT_CHEAT_CONTROLLER_H_
#define FALLOUT_CHEAT_CONTROLLER_H_

#include <cstddef>

namespace fallout {

enum class CheatCommandType {
    None = 0,
    FullHealUncripple,
    CurePoisonRad,
    CureAllAddictions,
    AddCaps,
    AddExperience,
    AddSkillPoints,
    AdjustPerkOwed,
    AdjustAge,
    ToggleGender,
    RechargeCarFuel,
    AdjustSpecial,
    MaxAllSpecial,
    AdjustDerivedBonus,
    ResetDerivedBonuses,
    AdjustSkillValue,
    ApplySkillPreset,
    ToggleTagSkill,
    AdjustPerkRank,
    ToggleTrait,
    AdjustKarma,
    ClearInfamy,
    AdjustCurrentTownRep,
    RefillHeldWeaponAndSpawnAmmo,
    SpawnItemPack,
    SpawnSingleItem,
    SetSustainToggle,
    ResetAllSustain,
    RevertSessionSnapshot,
};

enum class CheatItemPack : int {
    Medical = 0,
    Tech = 1,
    Power = 2,
    BooksAndTools = 3,
    Count,
};

enum class CheatSustainToggle : int {
    InfiniteCarry = 0,
    InfiniteAp = 1,
    GodMode = 2,
    AlwaysHit = 3,
    InfiniteAmmo = 4,
    InfiniteCarFuel = 5,
    Count,
};

enum class CheatInfamyKind : int {
    Childkiller = 0,
    Slaver = 1,
    Berserker = 2,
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

struct CheatSingleItemSpec {
    int pid;
    int companionAmmoPid;
    int companionAmmoQty;
    int labelMsgId;
    const char* fallbackName;
};

struct CheatDerivedStatSpec {
    int statId;
    int stepSmall;
    int stepLarge;
    int minEffective;
    int maxEffective;
    int labelMsgId;
    const char* fallbackLabel;
};

constexpr int kCheatPrimaryStatMin = 1;
constexpr int kCheatPrimaryStatMax = 10;
constexpr int kCheatSkillMin = 0;
constexpr int kCheatSkillMax = 300;
constexpr int kCheatSkillPointMax = 999;
constexpr int kCheatPerkOwedMax = 99;
constexpr int kCheatAgeMin = 16;
constexpr int kCheatAgeMax = 99;
constexpr int kCheatKarmaMin = -9999;
constexpr int kCheatKarmaMax = 9999;
constexpr int kCheatTownRepMin = -999;
constexpr int kCheatTownRepMax = 999;
constexpr int kCheatInfiniteCarryWeight = 99999;
constexpr int kCheatAlwaysHitPercent = 95;
constexpr size_t kCheatMaxQueueSize = 64;
constexpr int kCheatNumTagSlotsMax = 4;
constexpr int kCheatNumTraitSlots = 2;
constexpr int kCheatKarmaTierCount = 9;
constexpr int kCheatTownRepCount = 19;

// Pure logic helpers (verified in CHEAT_CONTROLLER_LOGIC_ONLY unit & property tests).
int cheatClampPrimaryStat(int value);
int cheatStepPrimaryStat(int current, int delta);
bool cheatEvaluateCanMutateWorld(const CheatWorldContext& ctx);
bool cheatEvaluateCommandRequiresSafeWorld(CheatCommandType type);
bool cheatEvaluateCommandAllowed(CheatCommandType type, const CheatWorldContext& ctx);
const CheatItemSpec* cheatGetItemPackSpecs(CheatItemPack pack, size_t* outCount);
const CheatSingleItemSpec* cheatGetEndgameSingleItems(size_t* outCount);
const CheatDerivedStatSpec* cheatGetEditableDerivedStats(size_t* outCount);

// Perk safety classification (prevents permanent stat corruption from transient gear/addiction perks).
bool cheatIsEquipmentOrAddictionPerk(int perkId);
bool cheatIsCuratedSpecialPerk(int perkId);
bool cheatIsEditableStandardPerk(int perkId, int rawMaxRank, int minLevel);
int cheatGetEffectiveMaxPerkRank(int perkId, int rawMaxRank, int minLevel);

// Pure tag-skill, trait, karma-tier, and default-ammo helpers.
bool cheatComputeTaggedSkillsToggle(const int currentTagged[kCheatNumTagSlotsMax], int maxSlots, int skillId, int outTagged[kCheatNumTagSlotsMax]);
bool cheatComputeTraitsToggle(const int currentTraits[kCheatNumTraitSlots], int traitId, int outTraits[kCheatNumTraitSlots]);
void cheatComputeKarmaTierFlags(int karma, int outFlags[kCheatKarmaTierCount]);
int cheatResolveDefaultAmmoPidForCaliber(int caliber);

// Pure model used by property tests to verify exact snapshot left-inverse semantics.
struct CheatPureProtagonistState {
    int baseStats[7] = { 5, 5, 5, 5, 5, 5, 5 };
    int bonusStats[35] = {};
    int skills[18] = {};
    int taggedSkills[kCheatNumTagSlotsMax] = { -1, -1, -1, -1 };
    int traitSlots[kCheatNumTraitSlots] = { -1, -1 };
    int perkRanks[119] = {};
    int xp = 0;
    int skillPoints = 0;
    int perkOwed = 0;
    int age = 20;
    int karma = 0;
    int karmaFlags[kCheatKarmaTierCount] = { 0, 0, 0, 0, 1, 0, 0, 0, 0 };
    int childkillerGvar = 0;
    int childKills = 0;
    int slaverGvar = 0;
    int berserkerGvar = 0;
    int townReps[kCheatTownRepCount] = {};
    int carFuel = 0;
};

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

// Session snapshot & one-tap revert (captures gDude state when CheatsScreen opens).
void cheatControllerCaptureSessionSnapshot();
bool cheatControllerHasSessionSnapshot();
bool cheatControllerHasSessionChanges();
bool cheatControllerRevertSessionSnapshot();

// Resolves the town reputation GVAR for the current map (-1 if wilderness / unknown).
int cheatGetCurrentTownRepGvar(int* outCityId);

// Executes one command or drains all queued commands safely outside renderPresent().
bool cheatControllerExecuteCommand(const CheatCommand& command);
void cheatControllerFlushPending();

// Runtime sustain toggle predicates (100% config-backed, zero SAVE.DAT state).
bool cheatInfiniteCarryActive();
bool cheatInfiniteApActive();
bool cheatGodModeActive();
bool cheatAlwaysHitActive();
bool cheatInfiniteAmmoActive();
bool cheatInfiniteCarFuelActive();
void cheatRestoreDudeApIfEnabled();
void cheatRestoreDudeAmmoIfEnabled();
void cheatResetAllSustainToggles();

#endif // !CHEAT_CONTROLLER_LOGIC_ONLY

} // namespace fallout

#endif /* FALLOUT_CHEAT_CONTROLLER_H_ */
