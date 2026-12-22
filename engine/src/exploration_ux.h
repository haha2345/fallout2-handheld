#ifndef FALLOUT_EXPLORATION_UX_H_
#define FALLOUT_EXPLORATION_UX_H_

#include <string>
#include <vector>

#include "exploration_ux_policy.h"
#include "mui.h"
#include "obj_types.h"

namespace fallout {

enum class HandheldPinType : int {
    Lock = 0,  // 待开锁
    Stash = 1, // 暂存箱
    Quest = 2, // 待办任务
};

struct HandheldMapPin {
    // mapId >= 0 for local automap/Pip-Boy map; mapId == -1 for worldmap.
    int mapId = -1;
    int elevation = 0;
    float x = 0.0f;
    float y = 0.0f;
    HandheldPinType type = HandheldPinType::Quest;
    std::string note;
};

// Loads (once) and returns all custom map pins from `handheld_pins.ini`.
const std::vector<HandheldMapPin>& handheldPinsGetAll();

// Adds a pin and persists `handheld_pins.ini`.
void handheldPinsAdd(const HandheldMapPin& pin);

// Removes the closest pin matching (mapId, elevation) within [maxDist], persisting `handheld_pins.ini`.
bool handheldPinsRemoveNearest(int mapId, int elevation, float x, float y, float maxDist);

// Resets transient exploration UX state (call on map change, save load, and combat entry/reset).
void explorationUxReset();

// Immediately dismisses modal exploration overlays (NearbyListScreen, DisambiguatorScreen)
// and clears any pending deferred overlay action without resetting passive HUD state.
void explorationUxCloseModals();

// Per-frame exploration UX update (adsorption target validation, combat-end
// reload prompt detection, quick-reload [X] trigger, nearby list lifecycle).
void explorationUxUpdateFrame();

// Advances quest transition toast lifecycle outside the render pass.
void explorationUxUpdateQuestToast();

// Immediately clears any active/pending quest transition toast banner.
void explorationUxClearQuestToast();

// Draws world-space exploration UX hints under the HUD: active search sonar
// pulse, adsorbed target brackets/pill, non-overlapping ground item nameplates,
// and world feedback bubbles.
void explorationUxDrawOverlay(MuiContext& ui);

// Draws interactive HUD-layer exploration cards and buttons (HUD radar minimap,
// party portrait quick-strip, quick-loot card, lockpick assist bar, CRT Area
// Info card, and 5-second post-combat dual-hand quick-reload prompt) inside
// HudScreen::build(MuiContext& ui) where pointer input is active.
void explorationUxDrawHudInteractive(MuiContext& ui);

// Currently adsorbed exploration target for Gamepad [A] interaction.
Object* explorationUxGetAdsorbedTarget();

// Cycles the adsorbed target along direction [dir] (<0 prev/left, >=0 next/right).
void explorationUxCycleAdsorbedTarget(int dir);

// Opens the modal Nearby Interactable Objects list (supports D-Pad + A/B/X & touch).
void explorationUxOpenNearbyList();

// Toggles the semi-transparent CRT Area Info card (map name, exits, local quests).
void explorationUxToggleAreaInfo();

// Notifies exploration UX that combat has ended to evaluate the 5s dual-hand
// quick-reload prompt.
void explorationUxNotifyCombatEnded();

// Returns true while the 5s post-combat dual-hand quick-reload prompt is active.
bool explorationUxIsReloadPromptActive();

// Attempts to reload both equipped hands from inventory ammo; plays sound &
// posts a notification on success. Returns true if at least one hand reloaded.
bool explorationUxTryQuickReloadBothHands();

// Returns true if [area] / [cityName] has active (uncompleted) quests in Pip-Boy.
bool explorationUxQuestMarksCity(int area, const std::string& cityName);

enum class WorldFeedbackKind : int {
    Empty = 0,   // Empty container / empty corpse / no loot
    Blocked = 1, // Locked / cannot pick up / cannot reach / not enough AP / overencumbered
    Info = 2,    // Contextual object hint
};

// Returns true if [object]'s inventory holds at least one non-hidden item.
bool explorationUxObjectHasVisibleLoot(const Object* object);

// Returns true if opening [target] outside combat with Area Loot enabled would
// gather at least one visible loose ground item or nearby corpse item.
bool explorationUxHasNearbyAreaLootFor(Object* target);

// Spawns or refreshes an animated world-space feedback capsule & pulse ring
// anchored beside [target] (or [tile] when [target] is nullptr).
void explorationUxShowWorldFeedback(Object* target, int tile, WorldFeedbackKind kind, int msgId, const char* fallback, bool playSound = true);

// Returns true while any world-space tap feedback animation is active.
bool explorationUxHasActiveWorldFeedback();

// Triggers an expanding active-search sonar pulse from gDude, enabling item/corpse highlight.
void explorationUxTriggerSearchPulse();

// Checks whether a tap at logical screen point ([screenX], [screenY]) overlaps 2+
// distinct interactable objects; if so, opens a compact target disambiguator and returns true.
bool explorationUxTryDisambiguateTap(int screenX, int screenY);

// Displays an interactive floating Lockpick / Use-Item quick-assist bar beside a locked door or container.
void explorationUxShowLockAssist(Object* target);

// Returns true when the Lockpick quick-assist bar is currently active and valid.
bool explorationUxIsLockAssistActive();

// Handles gamepad [X] while the Lockpick quick-assist bar is active:
// short-press (< 450 ms) triggers LockpickSkill and long-press (>= 450 ms) triggers LockUseItem.
// Returns true if the Lockpick quick-assist bar owned and consumed [X] this frame.
bool explorationUxTryTriggerLockAssist();

// Custom Tactics Wheel pinned item slots (up to 4 item proto IDs persisted in settings.handheld.wheel_pinned_pids):
std::vector<int> explorationUxGetPinnedWheelPids();
bool explorationUxIsPidPinnedToWheel(int pid);
bool explorationUxTogglePinPidToWheel(int pid);
void explorationUxExecutePinnedWheelPid(int pid);

// Rich categorized map markers shared by AutomapScreen and the On-Screen HUD Minimap:
enum class RichMarkerCategory : int {
    Loot = 0,
    Interact = 1,
    Npc = 2,
    Hostile = 3,
};

struct RichMapMarker {
    float x = 0.0f;
    float y = 0.0f;
    MuiColor color {};
    float radiusDp = 2.5f;
    RichMarkerCategory category = RichMarkerCategory::Loot;
};

void explorationUxCollectRichMapMarkers(
    int elevation,
    bool includeLoot,
    bool includeInteract,
    bool includeNpcs,
    std::vector<RichMapMarker>* outMarkers);

// Phase-2 Feature 1: Item Lock (anti-drop / anti-sale) & Junk Quick-Sell helpers:
bool explorationUxIsItemLocked(const Object* item);
bool explorationUxIsItemJunk(const Object* item);
bool explorationUxToggleItemLock(const Object* item);
JunkToggleResult explorationUxToggleItemJunk(const Object* item);

// Phase-2 Feature 4: 3-Slot Equipment Loadout Presets (0 = Combat, 1 = Speech, 2 = Tech):
HandheldLoadoutSlot explorationUxGetLoadoutSlot(int slotIndex);
void explorationUxSaveLoadoutSlot(int slotIndex, const Object* armor, const Object* leftHand, const Object* rightHand);
// Executes safe main-loop equipment switch to [slotIndex] (or cycles to next configured preset when slotIndex < 0).
void explorationUxApplyLoadoutNow(int slotIndex);

} // namespace fallout

#endif /* FALLOUT_EXPLORATION_UX_H_ */
