#ifndef FALLOUT_EXPLORATION_UX_H_
#define FALLOUT_EXPLORATION_UX_H_

#include <string>
#include <vector>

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

// Per-frame exploration UX update (adsorption target validation, combat-end
// reload prompt detection, quick-reload [X] trigger, nearby list lifecycle).
void explorationUxUpdateFrame();

// Draws exploration UX overlays over the map: adsorbed target brackets/pill,
// non-overlapping highlighted ground item nameplates, CRT Area Info card, and
// 5-second post-combat dual-hand quick-reload prompt bar.
void explorationUxDrawOverlay(MuiContext& ui);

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

} // namespace fallout

#endif /* FALLOUT_EXPLORATION_UX_H_ */
