#ifndef FALLOUT_COMBAT_TACTICS_H_
#define FALLOUT_COMBAT_TACTICS_H_

#include "combat_defs.h"
#include "mui.h"
#include "obj_types.h"

namespace fallout {

// Resets combat tactics state (call on combat start, end, and reset).
void combatTacticsReset();

// Updates the active combatant table from combat.cc so overlays and target
// cycling distinguish active combatants from neutral bystanders.
void combatTacticsSetCombatants(Object* const* combatants, int activeCount, int totalCount);

// Returns true when [critter] is a living non-party hostile enemy in combat.
bool combatTacticsIsEnemy(Object* critter);

// Read-only preview of an Approach & Attack move when target is out of range or blocked.
struct ApproachPreview {
    bool valid = false;
    int moveTile = -1;
    int moveAp = 0;
    int attackAp = 0;
    int totalAp = 0;
    int hitChance = -1;
};

// Unique "Approach & Attack" state machine (REQ-CMB-03):
// Attacks immediately if already in range with clear line of fire; otherwise
// calculates reachable shooting tiles within (AP - attackAP + freeMove) and
// runs to the closest clear tile before firing.
void combatTacticsAttack(Object* target);

// Computes a read-only Approach & Attack preview for [target] without modifying game state.
bool combatTacticsPreviewApproach(Object* target, ApproachPreview* outPreview);

// Cancels any pending approach-and-attack movement cleanly.
void combatTacticsCancel();

// Returns true while an approach-and-attack move is in progress.
bool combatTacticsIsApproaching();

// Per-frame combat input loop update: finishes pending approach attacks and
// drives safe auto-combat.
void combatTacticsUpdateInCombat();

// Executes one step of safe auto-combat (REQ-CMB-05) with <35% HP and
// out-of-ammo safety valves plus B/touch interruption.
void combatTacticsAutoStep();

// Polls B/touch interruption while enemy turns are running so auto-combat
// stops immediately without waiting for the player's next turn.
void combatTacticsPollAutoInterrupt();

// Handles gamepad combat shortcuts in _combat_input() when !muiHasModal() and
// gamepadIsActive(). Sets [outSuppressReloadCommand] if X handled mode cycling
// or reloading, and returns true if LB+RB (>=350ms) triggered EndTurn.
bool combatTacticsHandleGamepadInput(bool* outSuppressReloadCommand);

// Cycles through visible living enemies (+1 next, -1 previous), selects the
// target via mapHintsSetAttackTarget, and centers the camera on it.
Object* combatTacticsCycleEnemy(int direction);

// Opens the floating industrial-metal Quick Meds Belt card over the battlefield.
void combatTacticsOpenQuickMeds();

// Returns true when the tactical overlay has elements to render this frame.
bool combatTacticsHasOverlay();

// Renders the tactical world overlay (enemy HP bars, status badges, locked
// target Hit/AP capsule, burst LOF tile coloring, explosion blast ring, and
// friendly-fire warnings) inside MapHintsScreen::build(MuiContext& ui).
void combatTacticsDrawOverlay(MuiContext& ui);

// Renders interactive HUD-layer combat widgets (such as the floating
// Pure-Movement Undo button) inside HudScreen::build(MuiContext& ui) where
// touch events are actively routed and consumed.
void combatTacticsDrawHudInteractive(MuiContext& ui);

// Triggers controller rumble for combat hits, criticals, and explosions.
void combatTacticsNotifyAttackImpact(const Attack* attack, bool animated);
void combatTacticsNotifyExplosion();

// Phase-2 Feature 2: Pure-Movement Undo in Combat (invalidated immediately upon any attack, skill, item use, or state mutation):
void combatTacticsRecordMoveUndoSnapshot();
void combatTacticsInvalidateMoveUndo();
bool combatTacticsCanUndoMove();

} // namespace fallout

#endif /* FALLOUT_COMBAT_TACTICS_H_ */
