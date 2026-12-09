#ifndef FALLOUT_COMBAT_TACTICS_LOGIC_H_
#define FALLOUT_COMBAT_TACTICS_LOGIC_H_

#include <cstdint>

namespace fallout {

// Calculates maximum approach hex steps available while reserving [attackAp].
// Returns 0 when [currentAp] < [attackAp].
int combatTacticsCalcMaxApproachSteps(int currentAp, int attackAp, int freeMoveAp, int stepCost);

// Returns true when auto-combat's <35% max HP safety valve must trigger.
bool combatTacticsShouldStopAutoLowHp(int hp, int maxHp);

// Computes Quick Meds AP cost respecting vanilla inventory AP cost and
// Quick Pockets perk rank.
int combatTacticsQuickMedApCost(int quickPocketsRank, int baseInvenCost = 4, int reductionPerRank = 2);

// Two-tap End Turn anti-misclick confirmation state machine (CMB-07).
struct EndTurnConfirmState {
    bool armed = false;
    uint32_t armedAtMs = 0;

    // Returns true if already armed within [windowMs] (caller should commit End Turn and disarm);
    // otherwise arms the confirmation window and returns false.
    bool armOrConfirm(uint32_t nowMs, uint32_t windowMs = 2500);
    bool isArmed(uint32_t nowMs, uint32_t windowMs = 2500) const;
    void reset();
};

} // namespace fallout

#endif /* FALLOUT_COMBAT_TACTICS_LOGIC_H_ */
