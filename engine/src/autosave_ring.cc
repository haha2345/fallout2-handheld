#include "autosave_ring.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <SDL.h>

#include "actions.h"
#include "animation.h"
#include "autosave_ring_policy.h"
#include "combat.h"
#include "critter.h"
#include "debug.h"
#include "game.h"
#include "loadsave.h"
#include "map.h"
#include "mui.h"
#include "mui_notify.h"
#include "object.h"
#include "scripts.h"
#include "settings.h"
#include "window_manager.h"
#include "worldmap.h"

namespace fallout {

namespace {

    constexpr int kRingSlotCount = 5;
    constexpr unsigned int kDebounceCooldownMs = autosaveRingDebounceCooldownMs();

    bool gRingInitialized = false;
    unsigned int gLastAutoSaveMs = 0;
    bool gHasPendingRequest = false;
    AutoSaveReason gPendingReason = AutoSaveReason::MapEnter;
    bool gWarnedSlotsProtected = false;

    int ringBaseSlot()
    {
        int total = lsgGetTotalSlotCount();
        if (total <= kRingSlotCount) {
            return 0;
        }
        return total - kRingSlotCount;
    }

    int selectSafeRingSlot()
    {
        int base = ringBaseSlot();
        int total = lsgGetTotalSlotCount();
        int count = std::min(kRingSlotCount, total - base);
        if (count <= 0) {
            return -1;
        }

        lsgMobileRefreshSlots();

        std::vector<AutosaveSlotSummary> slots(static_cast<size_t>(count));
        for (int i = 0; i < count; i++) {
            int slot = base + i;
            AutosaveSlotSummary& summary = slots[static_cast<size_t>(i)];
            summary.isQuickSlot = lsgMobileIsQuickSlot(slot);

            MobileSaveSlotInfo info;
            if (!lsgMobileGetSlotInfo(slot, &info) || info.state == MobileSaveSlotState::Empty) {
                summary.empty = true;
            } else if (info.state == MobileSaveSlotState::Occupied) {
                summary.occupied = true;
                summary.order = info.order;
                summary.description = info.description;
            }
        }

        return autosaveRingSelectSlot(slots, base);
    }

    const char* reasonTag(AutoSaveReason reason)
    {
        switch (reason) {
        case AutoSaveReason::MapEnter:
            return "[AUTO] Map";
        case AutoSaveReason::PostCombat:
            return "[AUTO] Combat";
        case AutoSaveReason::AppBackground:
            return "[AUTO] Pause";
        }
        return "[AUTO]";
    }

    bool canAutoSaveNow()
    {
        AutosaveReadiness r;
        r.enabled = settings.handheld.autosave_ring;
        r.gameLoaded = gGameLoaded;
        r.hasDude = (gDude != nullptr);
        r.dudeDeadOrKnockedOut = (gDude != nullptr)
            && (critterIsDead(gDude) || (gDude->data.critter.combat.results & (DAM_DEAD | DAM_KNOCKED_OUT)) != 0);
        r.loadingGame = _isLoadingGame();
        r.mapLoading = mapIsLoading();
        r.isoDisabled = isoIsDisabled();
        r.inCombat = isInCombat();
        r.mapSaveable = wmMapIsSaveable();
        r.uiDisabled = gameUiIsDisabled();
        r.hasPendingScriptRequests = scriptsHasPendingRequests();
        r.dudeAnimationBusy = (gDude != nullptr && animationIsBusy(gDude) != 0);
        r.explosionRunning = _action_explode_running();
        r.quitRequested = (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE);
        r.hasMuiModal = muiHasModal();
        r.hasWindowModal = windowIsModalShown();
        r.gameModeFlags = static_cast<unsigned int>(GameMode::getCurrentGameMode());
        return autosaveRingCanSave(r);
    }

    void performAutoSave(AutoSaveReason reason)
    {
        unsigned int now = SDL_GetTicks();
        if (gLastAutoSaveMs != 0 && now - gLastAutoSaveMs < kDebounceCooldownMs) {
            return;
        }

        if (!gRingInitialized) {
            autosaveRingInit();
        }

        int slot = selectSafeRingSlot();
        if (slot < 0) {
            debugPrint("AUTOSAVE_RING: skipped, no empty or [AUTO] slot in reserve range\n");
            if (!gWarnedSlotsProtected) {
                gWarnedSlotsProtected = true;
                muiNotify(muiText(1460, "Auto-save skipped: last 5 slots contain manual saves"), MuiNoticeKind::Warning);
            }
            return;
        }

        int base = ringBaseSlot();
        int ringIndex = std::max(0, slot - base) + 1;
        char desc[30];
        snprintf(desc, sizeof(desc), "%s #%d", reasonTag(reason), ringIndex);

        if (lsgSaveGameToSlot(slot, desc, true) == 0) {
            gLastAutoSaveMs = SDL_GetTicks();
            gWarnedSlotsProtected = false;
            debugPrint("AUTOSAVE_RING: saved %s to slot %d\n", desc, slot + 1);
        } else {
            debugPrint("AUTOSAVE_RING: failed to save to slot %d\n", slot + 1);
            muiNotify(muiText(1461, "Auto-save failed"), MuiNoticeKind::Warning);
        }
    }

} // namespace

void autosaveRingInit()
{
    gLastAutoSaveMs = 0;
    gHasPendingRequest = false;
    gWarnedSlotsProtected = false;
    gRingInitialized = true;
}

void autosaveRingRequest(AutoSaveReason reason)
{
    if (!settings.handheld.autosave_ring) {
        return;
    }
    gPendingReason = reason;
    gHasPendingRequest = true;
}

void autosaveRingTick()
{
    if (!gHasPendingRequest) {
        return;
    }
    if (!settings.handheld.autosave_ring || !gGameLoaded || _game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
        gHasPendingRequest = false;
        return;
    }
    if (!canAutoSaveNow()) {
        return;
    }

    AutoSaveReason reason = gPendingReason;
    gHasPendingRequest = false;
    performAutoSave(reason);
}

void autosaveRingTrigger(AutoSaveReason reason)
{
    if (!canAutoSaveNow()) {
        return;
    }
    performAutoSave(reason);
}

} // namespace fallout
