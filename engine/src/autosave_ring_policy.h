#ifndef FALLOUT_AUTOSAVE_RING_POLICY_H_
#define FALLOUT_AUTOSAVE_RING_POLICY_H_

#include <cstdint>
#include <string>
#include <vector>

namespace fallout {

// Pure-logic summary of a save slot used by the 5-slot autosave ring.
struct AutosaveSlotSummary {
    bool empty = false;
    bool occupied = false;
    bool isQuickSlot = false;
    std::int64_t order = 0;
    std::string description;
};

// Pure-logic snapshot of engine state used to decide whether autosave is safe.
struct AutosaveReadiness {
    bool enabled = false;
    bool gameLoaded = false;
    bool hasDude = false;
    bool dudeDeadOrKnockedOut = false;
    bool loadingGame = false;
    bool mapLoading = false;
    bool isoDisabled = false;
    bool inCombat = false;
    bool mapSaveable = false;
    bool uiDisabled = false;
    bool hasPendingScriptRequests = false;
    bool dudeAnimationBusy = false;
    bool explosionRunning = false;
    bool quitRequested = false;
    bool hasMuiModal = false;
    bool hasWindowModal = false;
    unsigned int gameModeFlags = 0;
};

// GameMode bits where creating an autosave can corrupt scripts/UI state.
// Matches GameMode::Flags in game.h (Worldmap, Dialog, Options, SaveGame,
// LoadGame, Combat, Preferences, Help, Editor, Pipboy, PlayerTurn, Inventory,
// Automap, Skilldex, UseOn, Loot, Barter, Hero, DialogReview, Counter).
constexpr unsigned int kAutosaveForbiddenGameModes = 0x1FFFFDu;

// Returns true when [desc] carries the "[AUTO]" prefix reserved for ring slots.
bool autosaveRingIsAutoDescription(const char* desc);

// Selects a safe target slot index (`baseSlot + i`) from [slots]:
// 1) Skips quick-save slots;
// 2) Prefers the first empty slot;
// 3) Otherwise rotates over the oldest occupied slot whose description starts
//    with "[AUTO]" (never overwrites manual or unknown/corrupt saves).
// Returns -1 when no safe slot is available.
int autosaveRingSelectSlot(const std::vector<AutosaveSlotSummary>& slots, int baseSlot);

// Returns true only when all engine and UI safety checks pass.
bool autosaveRingCanSave(const AutosaveReadiness& readiness);

// Minimum milliseconds between completed autosaves (cooldown debounce).
// 60s avoids back-to-back SD autosaves interrupting exploration/combat flow.
constexpr unsigned int autosaveRingDebounceCooldownMs()
{
    return 60000u;
}

} // namespace fallout

#endif /* FALLOUT_AUTOSAVE_RING_POLICY_H_ */
