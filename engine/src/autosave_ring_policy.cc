#include "autosave_ring_policy.h"

#include <climits>
#include <cstring>

namespace fallout {

bool autosaveRingIsAutoDescription(const char* desc)
{
    return desc != nullptr && std::strncmp(desc, "[AUTO]", 6) == 0;
}

int autosaveRingSelectSlot(const std::vector<AutosaveSlotSummary>& slots, int baseSlot)
{
    for (int i = 0; i < static_cast<int>(slots.size()); i++) {
        const AutosaveSlotSummary& s = slots[i];
        if (s.isQuickSlot) {
            continue;
        }
        if (s.empty) {
            return baseSlot + i;
        }
    }

    int oldestIndex = -1;
    std::int64_t oldestOrder = INT64_MAX;
    for (int i = 0; i < static_cast<int>(slots.size()); i++) {
        const AutosaveSlotSummary& s = slots[i];
        if (s.isQuickSlot || !s.occupied) {
            continue;
        }
        if (!autosaveRingIsAutoDescription(s.description.c_str())) {
            continue;
        }
        if (s.order < oldestOrder) {
            oldestOrder = s.order;
            oldestIndex = i;
        }
    }

    return oldestIndex >= 0 ? baseSlot + oldestIndex : -1;
}

bool autosaveRingCanSave(const AutosaveReadiness& r)
{
    if (!r.enabled || !r.gameLoaded || !r.hasDude || r.dudeDeadOrKnockedOut) {
        return false;
    }
    if (r.loadingGame || r.mapLoading || r.isoDisabled || r.inCombat || !r.mapSaveable) {
        return false;
    }
    if (r.uiDisabled || r.hasPendingScriptRequests || r.dudeAnimationBusy || r.explosionRunning || r.quitRequested) {
        return false;
    }
    if (r.hasMuiModal || r.hasWindowModal) {
        return false;
    }
    if ((r.gameModeFlags & kAutosaveForbiddenGameModes) != 0) {
        return false;
    }
    return true;
}

} // namespace fallout
