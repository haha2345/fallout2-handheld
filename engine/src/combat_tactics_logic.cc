#include "combat_tactics_logic.h"

#include <algorithm>

namespace fallout {

int combatTacticsCalcMaxApproachSteps(int currentAp, int attackAp, int freeMoveAp, int stepCost)
{
    if (currentAp < attackAp) {
        return 0;
    }
    int moveApBudget = (currentAp - attackAp) + std::max(freeMoveAp, 0);
    if (moveApBudget <= 0) {
        return 0;
    }
    return stepCost > 0 ? (moveApBudget / stepCost) : moveApBudget;
}

bool combatTacticsShouldStopAutoLowHp(int hp, int maxHp)
{
    int clampedMax = std::max(maxHp, 1);
    return hp * 100 < clampedMax * 35;
}

int combatTacticsQuickMedApCost(int quickPocketsRank, int baseInvenCost, int reductionPerRank)
{
    int rank = std::max(quickPocketsRank, 0);
    return std::max(baseInvenCost - reductionPerRank * rank, 0);
}

bool EndTurnConfirmState::isArmed(uint32_t nowMs, uint32_t windowMs) const
{
    if (!armed) {
        return false;
    }
    return static_cast<uint32_t>(nowMs - armedAtMs) <= windowMs;
}

bool EndTurnConfirmState::armOrConfirm(uint32_t nowMs, uint32_t windowMs)
{
    if (isArmed(nowMs, windowMs)) {
        reset();
        return true;
    }
    armed = true;
    armedAtMs = nowMs;
    return false;
}

void EndTurnConfirmState::reset()
{
    armed = false;
    armedAtMs = 0;
}

} // namespace fallout
