#include "autosave_ring_policy.h"

#include <stdio.h>
#include <stdlib.h>
#include <vector>

namespace {

using namespace fallout;

#define CHECK(expr)                                                               \
    do {                                                                          \
        if (!(expr)) {                                                            \
            fprintf(stderr, "autosave_ring_test:%d: FAILED: %s\n", __LINE__, #expr); \
            return EXIT_FAILURE;                                                  \
        }                                                                         \
    } while (0)

AutosaveReadiness cleanIdleState()
{
    AutosaveReadiness r;
    r.enabled = true;
    r.gameLoaded = true;
    r.hasDude = true;
    r.mapSaveable = true;
    return r;
}

} // namespace

int main()
{
    // 1. Empty slots are filled first, skipping quick-save slots.
    {
        std::vector<AutosaveSlotSummary> slots(5);
        slots[0].isQuickSlot = true;
        slots[0].empty = true;
        slots[1].occupied = true;
        slots[1].order = 10;
        slots[1].description = "[AUTO] Map #2";
        slots[2].empty = true;
        CHECK(autosaveRingSelectSlot(slots, 995) == 997);
    }

    // 2. When full, rotates only over [AUTO] slots by lowest order, NEVER overwriting manual saves.
    {
        std::vector<AutosaveSlotSummary> slots(5);
        slots[0] = { false, true, false, 1, "Manual Save" };
        slots[1] = { false, true, false, 50, "[AUTO] Map #2" };
        slots[2] = { false, true, false, 20, "[AUTO] Combat #3" };
        slots[3] = { false, true, false, 30, "[AUTO] Pause #4" };
        slots[4] = { false, false, false, 2, "Corrupt Save" }; // corrupt, non-empty, not auto
        CHECK(autosaveRingSelectSlot(slots, 995) == 997);
    }

    // 3. Returns -1 when all 5 slots are protected (manual / corrupt / quick).
    {
        std::vector<AutosaveSlotSummary> slots(5);
        slots[0] = { false, true, false, 1, "My Slot 1" };
        slots[1] = { false, true, false, 2, "My Slot 2" };
        slots[2] = { false, true, true, 3, "[AUTO] Quick" };
        slots[3] = { false, false, false, 4, "" };
        slots[4] = { false, true, false, 5, "Final Boss" };
        CHECK(autosaveRingSelectSlot(slots, 995) == -1);
    }

    // 4. Readiness gating rejects every unsafe state and accepts clean idle state.
    {
        CHECK(autosaveRingCanSave(cleanIdleState()));

        auto checkBlocked = [](auto mutator) {
            AutosaveReadiness r = cleanIdleState();
            mutator(r);
            return !autosaveRingCanSave(r);
        };

        CHECK(checkBlocked([](AutosaveReadiness& r) { r.enabled = false; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.gameLoaded = false; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.hasDude = false; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.dudeDeadOrKnockedOut = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.loadingGame = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.mapLoading = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.isoDisabled = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.inCombat = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.mapSaveable = false; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.uiDisabled = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.hasPendingScriptRequests = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.dudeAnimationBusy = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.explosionRunning = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.quitRequested = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.hasMuiModal = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.hasWindowModal = true; }));
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.gameModeFlags = 0x1u; })); // Worldmap
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.gameModeFlags = 0x4u; })); // Dialog
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.gameModeFlags = 0x1000u; })); // Inventory
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.gameModeFlags = 0x10000u; })); // Loot
        CHECK(checkBlocked([](AutosaveReadiness& r) { r.gameModeFlags = 0x20000u; })); // Barter
    }

    printf("autosave_ring_test: ok\n");
    return EXIT_SUCCESS;
}
