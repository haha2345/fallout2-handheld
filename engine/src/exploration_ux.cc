#include "exploration_ux.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <SDL.h>

#include "combat.h"
#include "combat_tactics.h"
#include "actions.h"
#include "art.h"
#include "automap.h"
#include "critter.h"
#include "exploration_ux_policy.h"
#include "game.h"
#include "game_commands.h"
#include "game_config.h"
#include "game_dialog.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "hud_layout.h"
#include "interface.h"
#include "interpreter_extra.h"
#include "inventory.h"
#include "item.h"
#include "light.h"
#include "map.h"
#include "message.h"
#include "mui_draw.h"
#include "mui_focus.h"
#include "mui_map_view.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"
#include "object.h"
#include "party_member.h"
#include "pipboy.h"
#include "platform_compat.h"
#include "player_commands.h"
#include "proto.h"
#include "proto_instance.h"
#include "proto_types.h"
#include "quest_tracker.h"
#include "settings.h"
#include "skill.h"
#include "stat.h"
#include "svga.h"
#include "tile.h"
#include "touch_controls.h"
#include "touch_hud.h"
#include "window_manager.h"
#include "world_view.h"
#include "worldmap.h"

namespace fallout {

namespace {

    constexpr int kAdsorbDefaultMaxTiles = 3;
    constexpr int kAdsorbKeepMaxTiles = 5;
    constexpr int kNearbyListMaxTiles = 22;
    constexpr int kAreaLootRadiusTiles = 4;
    constexpr uint32_t kReloadPromptDurationMs = 5000u;

    bool rectsOverlapWithPad(const MuiRect& a, const MuiRect& b, float pad)
    {
        return a.x < b.right() + pad && a.right() + pad > b.x
            && a.y < b.bottom() + pad && a.bottom() + pad > b.y;
    }

    float hudMinimapSideDp(const MuiContext& ui)
    {
        MuiRect safe = ui.safeRect();
        float scale = std::max(ui.pixelsPerDp, 0.1f);
        float safeWidthDp = safe.w / scale;
        float safeHeightDp = safe.h / scale;
        if (safeWidthDp < 500.0f || safeHeightDp < 350.0f) {
            return 76.0f;
        }
        int szMode = std::clamp(settings.handheld.hud_minimap_size, 0, 2);
        if (safeHeightDp < 380.0f) {
            return szMode == 0 ? 84.0f : (szMode == 1 ? 104.0f : 124.0f);
        }
        if (safeWidthDp >= 900.0f && safeHeightDp >= 560.0f) {
            return szMode == 0 ? 112.0f : (szMode == 1 ? 156.0f : 196.0f);
        }
        return szMode == 0 ? 108.0f : (szMode == 1 ? 134.0f : 162.0f);
    }

    bool computeHudMinimapBox(MuiContext& ui, MuiRect* outBox)
    {
        if (!settings.handheld.hud_minimap || gDude == nullptr || !tileIsValid(gDude->tile)) {
            return false;
        }
        MuiRect rawSafe = ui.safeRect();
        float scale = std::max(ui.pixelsPerDp, 0.1f);
        float safeWidthDp = rawSafe.w / scale;
        float safeHeightDp = rawSafe.h / scale;
        bool compact = safeWidthDp < 500.0f || safeHeightDp < 350.0f;
        MuiRect safe = rawSafe.inset(ui.dp(compact ? 4.0f : 8.0f));
        float side = ui.dp(hudMinimapSideDp(ui));
        float topY = safe.y + ui.dp(compact ? 40.0f : 46.0f);

        bool touchChrome = touchHudIsEnabled() && !gamepadIsActive();
        if (touchChrome) {
            MuiRect mapBtn{};
            if (touchHudGetElementRect(HudElementId::Map, &mapBtn) && mapBtn.h > 0.0f) {
                topY = std::max(topY, mapBtn.bottom() + ui.dp(4.0f));
            }
        }

        MuiRect box = { safe.right() - side, topY, side, side };
        const float pad = ui.dp(4.0f);
        const struct {
            HudElementId id;
            float extraPadDp;
        } kAvoidList[] = {
            { HudElementId::StatusCapsule, 4.0f },
            { HudElementId::Status, 8.0f },
            { HudElementId::Modes, 4.0f },
            { HudElementId::HandLeft, 8.0f },
            { HudElementId::HandRight, 8.0f },
            { HudElementId::EndTurn, 8.0f },
            { HudElementId::EndCombat, 8.0f },
            { HudElementId::TacticalView, 8.0f },
            { HudElementId::Skills, 4.0f },
            { HudElementId::Log, 4.0f },
        };
        auto overlapsAny = [&](const MuiRect& candidate) -> bool {
            for (const auto& avoid : kAvoidList) {
                if ((avoid.id == HudElementId::Skills || avoid.id == HudElementId::Log) && !touchChrome) {
                    continue;
                }
                if ((avoid.id == HudElementId::EndTurn || avoid.id == HudElementId::EndCombat || avoid.id == HudElementId::TacticalView) && !isInCombat()) {
                    continue;
                }
                MuiRect r{};
                if (touchHudGetElementRect(avoid.id, &r) && r.w > 0.0f && r.h > 0.0f) {
                    if (rectsOverlapWithPad(candidate, r, std::max(pad, ui.dp(avoid.extraPadDp)))) {
                        return true;
                    }
                }
            }
            return false;
        };

        if (overlapsAny(box)) {
            MuiRect shifted = box;
            MuiRect statusRect{};
            if (touchHudGetElementRect(HudElementId::StatusCapsule, &statusRect) && statusRect.w > 0.0f
                && rectsOverlapWithPad(shifted, statusRect, pad)) {
                shifted.y = statusRect.bottom() + pad;
            }
            if (overlapsAny(shifted)) {
                if (touchChrome) {
                    return false;
                }
            } else {
                box = shifted;
            }
        }
        if (outBox != nullptr) {
            *outBox = box;
        }
        return true;
    }
    constexpr uint32_t kWorldFeedbackDurationMs = 1650u;
    constexpr uint32_t kUiScanThrottleMs = 200u;
    constexpr size_t kMaxWorldFeedbacks = 4;

    struct WorldFeedbackEntry {
        Object* target = nullptr;
        int tile = -1;
        int map = -1;
        int elevation = 0;
        Rect worldRect = { 0, 0, 0, 0 };
        bool hasWorldRect = false;
        WorldFeedbackKind kind = WorldFeedbackKind::Empty;
        std::u32string text;
        uint32_t startMs = 0;
    };

    Object* gAdsorbedTarget = nullptr;
    bool gAreaInfoOpen = false;
    bool gWasInCombat = false;
    bool gReloadPromptActive = false;
    uint32_t gReloadPromptStartMs = 0;
    std::vector<WorldFeedbackEntry> gWorldFeedbacks;

    // Active Search Sonar Pulse state.
    constexpr uint32_t kSearchPulseDurationMs = 1050u;
    bool gSearchPulseActive = false;
    uint32_t gSearchPulseStartMs = 0;

    // Lock & Trap quick skill assist floating bar state.
    constexpr uint32_t kLockAssistDurationMs = 4500u;
    constexpr uint32_t kLockAssistLongPressMs = 450u;
    Object* gLockAssistTarget = nullptr;
    bool gLockAssistActive = false;
    bool gLockAssistXTracking = false;
    uint32_t gLockAssistStartMs = 0;
    int gLockAssistMap = -1;
    int gLockAssistElevation = 0;

    // Left-edge collapsible party strip state.
    bool gPartyStripCollapsed = true;
    bool gSyncedPartyStripSetting = false;
    bool gLastPartyStripCollapsedSetting = true;
    Object* gExpandedPartyMember = nullptr;
    bool gPartyWaitOrderActive = false;

    // Top quest transition toast banner state.
    struct ActiveQuestToast {
        bool active = false;
        bool isCompleted = false;
        std::u32string text;
        uint32_t startMs = 0;
    };
    ActiveQuestToast gActiveQuestToast;

    // Cached HUD Minimap automap geometry & rich markers.
    AutomapView gMinimapView;
    uint32_t gMinimapLastRefreshMs = 0;
    int gMinimapLastMap = -1;
    int gMinimapLastElev = -1;
    int gMinimapLastDudeTile = -1;
    std::vector<RichMapMarker> gMinimapRichMarkers;
    bool gMinimapRichValid = false;
    uint32_t gMinimapRichLastRefreshMs = 0;
    int gMinimapRichLastMap = -1;
    int gMinimapRichLastElev = -1;
    int gMinimapRichLastDudeTile = -1;
    bool gMinimapRichLastCombat = false;

    // Deferred actions queued during build(MuiContext&) and executed safely in explorationUxUpdateFrame().
    enum class DeferredActionKind {
        None = 0,
        QuickLootSingle,
        QuickLootAll,
        QuickReloadBothHands,
        LockpickSkill,
        LockUseItem,
        PartyTalk,
        PartyBag,
        PartyHeal,
        PartyToggleAllOrder,
        OpenQuestLog,
    };

    struct DeferredOverlayAction {
        DeferredActionKind kind = DeferredActionKind::None;
        Object* target = nullptr;
        Object* item = nullptr;
        Object* actor = nullptr;
    };

    DeferredOverlayAction gDeferredAction;

    std::u32string ceText(int id, const char* fallback)
    {
        return muiDecodeGameText(muiText(id, fallback));
    }

    bool objectExistsAtCurrentElevation(Object* target)
    {
        if (target == nullptr) {
            return false;
        }
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (obj == target) {
                return true;
            }
        }
        return false;
    }

    bool isLockAssistStateValid()
    {
        if (!settings.handheld.lock_trap_assist
            || gLockAssistTarget == nullptr
            || !gLockAssistActive
            || !gGameLoaded
            || isInCombat()
            || touchControlsIsTargetingMode(gameMouseGetMode())) {
            return false;
        }
        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        if ((!gLockAssistXTracking && static_cast<uint32_t>(now - gLockAssistStartMs) >= kLockAssistDurationMs)
            || gLockAssistMap != static_cast<int>(mapGetCurrentMap())
            || gLockAssistElevation != gElevation
            || !objectExistsAtCurrentElevation(gLockAssistTarget)
            || !objectIsLocked(gLockAssistTarget)) {
            gLockAssistTarget = nullptr;
            gLockAssistActive = false;
            gLockAssistXTracking = false;
            gLockAssistStartMs = 0;
            return false;
        }
        return true;
    }

    Object* findBestLockpickActor()
    {
        Object* bestActor = gDude;
        int bestSkill = (gDude != nullptr) ? skillGetValue(gDude, SKILL_LOCKPICK) : 0;
        for (Object* member : get_all_party_members_objects(false)) {
            if (member != nullptr && member != gDude && member->elevation == gElevation && !critterIsDead(member)) {
                int s = skillGetValue(member, SKILL_LOCKPICK);
                if (s > bestSkill) {
                    bestSkill = s;
                    bestActor = member;
                }
            }
        }
        return bestActor;
    }

    bool isExplorableObject(Object* obj, bool includeExitGrids)
    {
        if (obj == nullptr || obj == gDude || obj->elevation != gElevation || (obj->flags & OBJECT_HIDDEN) != 0) {
            return false;
        }
        if (!tileIsValid(obj->tile)) {
            return false;
        }

        switch (FrmId(obj).objectType()) {
        case OBJ_TYPE_CRITTER:
            return true;
        case OBJ_TYPE_ITEM:
            return true;
        case OBJ_TYPE_SCENERY:
            return _obj_action_can_use(obj);
        case OBJ_TYPE_MISC:
            return includeExitGrids && isExitGridProtoId(obj);
        default:
            return false;
        }
    }

    bool isAdsorbableObject(Object* obj)
    {
        if (!isExplorableObject(obj, false)) {
            return false;
        }
        ObjectType type = FrmId(obj).objectType();
        if (type == OBJ_TYPE_CRITTER && critterIsDead(obj) && critterFlagCheck(obj, CRITTER_NO_STEAL)) {
            return false;
        }
        if (type == OBJ_TYPE_ITEM && itemGetType(obj) != ITEM_TYPE_CONTAINER && !_proto_action_can_pickup(ProtoId(obj))) {
            return false;
        }
        return true;
    }

    bool isUnscriptedEmptyContainer(Object* obj)
    {
        if (obj == nullptr || FrmId(obj).objectType() != OBJ_TYPE_ITEM || itemGetType(obj) != ITEM_TYPE_CONTAINER) {
            return false;
        }
        if (objectIsLocked(obj) || obj->sid != -1 || ProtoId(obj) == ItemProtoTypeId::CarTrunk) {
            return false;
        }
        return !explorationUxObjectHasVisibleLoot(obj);
    }

    std::u32string primaryVerbForObject(Object* obj)
    {
        if (obj == nullptr) {
            return std::u32string();
        }
        switch (FrmId(obj).objectType()) {
        case OBJ_TYPE_CRITTER:
            if (critterIsDead(obj)) {
                if (critterFlagCheck(obj, CRITTER_NO_STEAL)) {
                    return ceText(1492, "No loot");
                }
                if (!explorationUxObjectHasVisibleLoot(obj)) {
                    return ceText(1493, "Empty corpse / No items");
                }
                return ceText(1312, "Pick Up / Open");
            }
            if (_obj_action_can_talk_to(obj)) {
                return ceText(1311, "Talk");
            }
            return ceText(1310, "Look");
        case OBJ_TYPE_ITEM:
            if (itemGetType(obj) == ITEM_TYPE_CONTAINER) {
                if (objectIsLocked(obj)) {
                    return ceText(1498, "Locked");
                }
                if (isUnscriptedEmptyContainer(obj)) {
                    return ceText(1494, "Empty container / No items");
                }
            } else if (!_proto_action_can_pickup(ProtoId(obj))) {
                return ceText(1495, "Cannot pick up");
            }
            return ceText(1312, "Pick Up / Open");
        case OBJ_TYPE_SCENERY:
            return ceText(1313, "Use");
        case OBJ_TYPE_MISC:
            if (isExitGridProtoId(obj)) {
                return ceText(1399, "Exit");
            }
            return ceText(1310, "Look");
        default:
            return ceText(1310, "Look");
        }
    }

    std::u32string objectDisplayName(Object* obj)
    {
        if (obj == nullptr) {
            return std::u32string();
        }
        if (FrmId(obj).objectType() == OBJ_TYPE_MISC && isExitGridProtoId(obj)) {
            Map destMap = obj->data.misc.map;
            if (destMap == MAP_TRANSITION) {
                return ceText(1399, "Exit");
            }
            if (mapIsValid(destMap)) {
                char* name = mapGetName(destMap, obj->data.misc.elevation);
                if (name != nullptr && name[0] != '\0') {
                    return muiDecodeGameText(name);
                }
            }
            return ceText(1399, "Exit");
        }
        const char* raw = objectGetName(obj);
        if (raw == nullptr || raw[0] == '\0') {
            return std::u32string();
        }
        return muiDecodeGameText(raw);
    }

    Object* findBestAdsorbedTarget(int maxTiles)
    {
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return nullptr;
        }
        Object* best = nullptr;
        int bestScore = 1000000;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (!isAdsorbableObject(obj)) {
                continue;
            }
            int dist = tileDistanceBetween(gDude->tile, obj->tile);
            if (dist > maxTiles) {
                continue;
            }
            // Slight priority boost for non-party NPCs, loot-filled corpses/containers, items, and usable doors.
            int penalty = 0;
            ObjectType type = FrmId(obj).objectType();
            if (type == OBJ_TYPE_CRITTER && objectIsPartyMember(obj)) {
                penalty = 4;
            } else if ((type == OBJ_TYPE_CRITTER && critterIsDead(obj) && !explorationUxObjectHasVisibleLoot(obj))
                || isUnscriptedEmptyContainer(obj)) {
                penalty = 8;
            }
            int score = dist * 10 + penalty;
            if (score < bestScore) {
                bestScore = score;
                best = obj;
            }
        }
        return best;
    }

    bool handNeedsReload(Object* item)
    {
        if (item == nullptr || gDude == nullptr || itemGetType(item) != ITEM_TYPE_WEAPON) {
            return false;
        }
        int capacity = ammoGetCapacity(item);
        if (capacity <= 0) {
            return false;
        }
        int quantity = ammoGetQuantity(item);
        if (quantity >= capacity) {
            return false;
        }
        if (ProtoId(item) == ItemProtoTypeId::SolarScorcher) {
            return lightGetAmbientIntensity() > LIGHT_INTENSITY_MAX * 0.95;
        }
        int index = -1;
        for (;;) {
            Object* ammo = inventoryFindByType(gDude, ITEM_TYPE_AMMO, &index);
            if (ammo == nullptr) {
                break;
            }
            if (weaponCanBeReloadedWith(item, ammo)) {
                return true;
            }
        }
        return false;
    }

    struct ExitEntry {
        std::u32string label;
        std::u32string direction;
    };

    struct TrackedQuestLine {
        std::u32string city;
        std::u32string text;
    };

    struct AreaInfoCache {
        bool valid = false;
        uint32_t lastRefreshMs = 0;
        int mapId = -1;
        int elevation = -1;
        int dudeTile = -1;
        std::u32string place;
        std::vector<ExitEntry> exits;
        std::vector<std::u32string> localQuests;
        std::vector<TrackedQuestLine> trackedQuests;
    };

    AreaInfoCache gAreaInfoCache;

    std::u32string compassDirection(int fromTile, int toTile)
    {
        int fx = 0, fy = 0, tx = 0, ty = 0;
        if (tileToScreenXY(fromTile, &fx, &fy) != 0 || tileToScreenXY(toTile, &tx, &ty) != 0) {
            return std::u32string();
        }
        float dx = static_cast<float>(tx - fx);
        float dy = static_cast<float>(ty - fy);
        if (std::hypot(dx, dy) < 16.0f) {
            return std::u32string();
        }
        // Screen angle: +X east, +Y south.
        float angle = std::atan2(dy, dx) * 180.0f / 3.14159265f;
        if (angle >= -22.5f && angle < 22.5f) return U"E";
        if (angle >= 22.5f && angle < 67.5f) return U"SE";
        if (angle >= 67.5f && angle < 112.5f) return U"S";
        if (angle >= 112.5f && angle < 157.5f) return U"SW";
        if (angle >= 157.5f || angle < -157.5f) return U"W";
        if (angle >= -157.5f && angle < -112.5f) return U"NW";
        if (angle >= -112.5f && angle < -67.5f) return U"N";
        return U"NE";
    }

    std::vector<ExitEntry> collectMapExits()
    {
        std::vector<ExitEntry> exits;
        if (gDude == nullptr) {
            return exits;
        }

        std::vector<std::pair<int, int>> seenDestinations;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if ((obj->flags & OBJECT_HIDDEN) != 0) {
                continue;
            }

            ObjectType type = FrmId(obj).objectType();
            if (type == OBJ_TYPE_MISC && isExitGridProtoId(obj)) {
                Map destMap = obj->data.misc.map;
                int destElev = obj->data.misc.elevation;
                std::pair<int, int> key = { static_cast<int>(destMap), destElev };
                if (std::find(seenDestinations.begin(), seenDestinations.end(), key) != seenDestinations.end()) {
                    continue;
                }
                seenDestinations.push_back(key);

                std::u32string label;
                if (destMap == MAP_TRANSITION) {
                    label = ceText(320, "World Map");
                } else if (mapIsValid(destMap)) {
                    label = muiPlaceText(destMap, destElev);
                    if (label.empty()) {
                        char* raw = mapGetName(destMap, static_cast<MapElevation>(destElev));
                        if (raw != nullptr) {
                            label = muiDecodeGameText(raw);
                        }
                    }
                }
                if (label.empty()) {
                    label = ceText(1399, "Exit");
                }
                exits.push_back({ label, compassDirection(gDude->tile, obj->tile) });
            } else if (type == OBJ_TYPE_SCENERY) {
                Proto* proto = nullptr;
                if (protoGetProto(ProtoId(obj->pid), &proto) == -1 || proto == nullptr) {
                    continue;
                }
                SceneryType st = proto->scenery.type;
                if (st != SCENERY_TYPE_STAIRS && st != SCENERY_TYPE_LADDER_UP && st != SCENERY_TYPE_LADDER_DOWN && st != SCENERY_TYPE_ELEVATOR) {
                    continue;
                }
                std::u32string label = objectDisplayName(obj);
                if (st == SCENERY_TYPE_STAIRS && mapIsValid(obj->data.scenery.stairs.destinationMap)) {
                    Map destMap = obj->data.scenery.stairs.destinationMap;
                    MapElevation destElev = builtTileGetElevation(obj->data.scenery.stairs.destinationBuiltTile);
                    std::u32string destText = muiPlaceText(destMap, destElev);
                    if (!destText.empty()) {
                        label = destText;
                    }
                } else if (st == SCENERY_TYPE_LADDER_UP || st == SCENERY_TYPE_LADDER_DOWN) {
                    if (mapIsValid(obj->data.scenery.ladder.destinationMap)) {
                        Map destMap = obj->data.scenery.ladder.destinationMap;
                        MapElevation destElev = builtTileGetElevation(obj->data.scenery.ladder.destinationBuiltTile);
                        std::u32string destText = muiPlaceText(destMap, destElev);
                        if (!destText.empty()) {
                            label = destText;
                        }
                    }
                }
                if (label.empty()) {
                    label = ceText(1399, "Exit");
                }
                exits.push_back({ label, compassDirection(gDude->tile, obj->tile) });
            }
        }
        return exits;
    }

    std::vector<std::u32string> collectLocalActiveQuests()
    {
        std::vector<std::u32string> result;
        Map currentMap = mapGetCurrentMap();
        City currentCity = CITY_INVALID;
        if (!mapIsValid(currentMap) || wmMatchAreaContainingMapIdx(currentMap, &currentCity) != 0) {
            return result;
        }

        MessageListItem item;
        item.num = 1500 + currentCity;
        std::string cityName;
        if (messageListGetItem(&gMapMessageList, &item) && item.text != nullptr) {
            cityName = item.text;
        }
        if (cityName.empty()) {
            return result;
        }

        std::vector<PipboyQuestLocation> locations = pipboyGetQuests();
        for (const PipboyQuestLocation& loc : locations) {
            if (loc.activeCount <= 0 || loc.name == nullptr) {
                continue;
            }
            if (compat_stricmp(loc.name, cityName.c_str()) == 0) {
                for (const PipboyQuest& q : loc.quests) {
                    if (!q.completed && q.text != nullptr) {
                        result.push_back(muiDecodeGameText(q.text));
                    }
                }
            }
        }
        return result;
    }

    // MARK: Nearby Interactable Objects Modal

    struct NearbyEntry {
        Object* object = nullptr;
        std::u32string name;
        std::u32string action;
        std::u32string tag;
        int distance = 0;
    };

    bool isExplorationOverlayModalAllowed()
    {
        return gGameLoaded && gDude != nullptr && !isoIsDisabled() && !isInCombat()
            && !gameDialogWindowActive()
            && (GameMode::getCurrentGameMode() & (GameMode::kDialog | GameMode::kWorldmap | GameMode::kPipboy | GameMode::kEditor | GameMode::kOptions | GameMode::kPreferences | GameMode::kSaveGame | GameMode::kLoadGame)) == 0;
    }

    class NearbyListScreen : public MuiScreen {
    public:
        NearbyListScreen()
        {
            modal = true;
        }

        bool isActive() override
        {
            return !finished && isExplorationOverlayModalAllowed();
        }

        void open();
        void build(MuiContext& ui) override;
        void back() override;
        void key(int keyCode) override;

        Object* pendingPrimary = nullptr;
        Object* pendingLook = nullptr;

    private:
        std::vector<NearbyEntry> entries;
        int selected = 0;
        uint32_t lastValidateMs = 0;
        int lastValidateMap = -1;
        int lastValidateElev = -1;
        int lastValidateDudeTile = -1;

        void refreshEntries();
        void triggerSelected(bool lookOnly);
    };

    NearbyListScreen gNearbyListScreen;
    bool gNearbyListPushed = false;

    std::u32string activeTargetingVerb(int mouseMode)
    {
        if (!touchControlsIsTargetingMode(mouseMode)) {
            return std::u32string();
        }
        if (mouseMode == GAME_MOUSE_MODE_USE_CROSSHAIR) {
            Object* activeItem = nullptr;
            if (interfaceGetActiveItem(&activeItem) != -1 && activeItem != nullptr) {
                const char* itemName = itemGetName(activeItem);
                if (itemName != nullptr && itemName[0] != '\0') {
                    return muiDecodeGameText(itemName);
                }
            }
            return ceText(1324, "Use Item");
        }
        Skill sk = gameMouseGetModeSkill(mouseMode);
        if (sk != SKILL_INVALID) {
            const char* skName = skillGetName(sk);
            if (skName != nullptr && skName[0] != '\0') {
                return muiDecodeGameText(skName);
            }
        }
        return std::u32string();
    }

    std::u32string describeNearbyObjectTag(Object* obj)
    {
        std::u32string tag;
        switch (FrmId(obj).objectType()) {
        case OBJ_TYPE_CRITTER:
            if (critterIsDead(obj)) {
                tag = ceText(1481, "[CORPSE]");
                if (critterFlagCheck(obj, CRITTER_NO_STEAL)) {
                    tag += U" " + ceText(1501, "[NO LOOT]");
                } else if (!explorationUxObjectHasVisibleLoot(obj)) {
                    tag += U" " + ceText(1500, "[EMPTY]");
                }
            } else {
                tag = ceText(1482, "[NPC]");
            }
            break;
        case OBJ_TYPE_ITEM:
            if (itemGetType(obj) == ITEM_TYPE_CONTAINER) {
                tag = ceText(1483, "[BOX]");
                if (isUnscriptedEmptyContainer(obj)) {
                    tag += U" " + ceText(1500, "[EMPTY]");
                }
            } else {
                tag = ceText(1484, "[ITEM]");
            }
            break;
        case OBJ_TYPE_SCENERY:
        case OBJ_TYPE_WALL:
            tag = ceText(1485, "[OBJ]");
            break;
        case OBJ_TYPE_MISC:
            tag = isExitGridProtoId(obj) ? ceText(1486, "[EXIT]") : ceText(1485, "[OBJ]");
            break;
        default:
            break;
        }
        return tag;
    }

    void NearbyListScreen::refreshEntries()
    {
        entries.clear();
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return;
        }

        int mouseMode = gameMouseGetMode();
        bool targeting = touchControlsIsTargetingMode(mouseMode);
        std::u32string targetingVerb = activeTargetingVerb(mouseMode);

        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            bool ok = targeting ? touchControlsIsSkillTargetable(obj, mouseMode) : isExplorableObject(obj, true);
            if (!ok) {
                continue;
            }
            int dist = tileDistanceBetween(gDude->tile, obj->tile);
            if (dist > kNearbyListMaxTiles) {
                continue;
            }
            std::u32string name = objectDisplayName(obj);
            if (name.empty()) {
                continue;
            }

            std::u32string tag = describeNearbyObjectTag(obj);
            std::u32string verb = (targeting && !targetingVerb.empty()) ? targetingVerb : primaryVerbForObject(obj);
            entries.push_back({ obj, name, verb, tag, dist });
        }

        std::sort(entries.begin(), entries.end(), [](const NearbyEntry& a, const NearbyEntry& b) {
            if (a.distance != b.distance) {
                return a.distance < b.distance;
            }
            return a.name < b.name;
        });

        // Deduplicate adjacent exit-grid tiles pointing to the same destination map/elevation.
        std::vector<std::pair<int, int>> seenExitDestinations;
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const NearbyEntry& e) {
            Object* obj = e.object;
            if (obj != nullptr && FrmId(obj).objectType() == OBJ_TYPE_MISC && isExitGridProtoId(obj)) {
                std::pair<int, int> destKey = { static_cast<int>(obj->data.misc.map), obj->data.misc.elevation };
                if (std::find(seenExitDestinations.begin(), seenExitDestinations.end(), destKey) != seenExitDestinations.end()) {
                    return true;
                }
                seenExitDestinations.push_back(destKey);
            }
            return false;
        }),
            entries.end());

        if (selected >= static_cast<int>(entries.size())) {
            selected = std::max(0, static_cast<int>(entries.size()) - 1);
        }
    }

    void NearbyListScreen::open()
    {
        finished = false;
        pendingPrimary = nullptr;
        pendingLook = nullptr;
        selected = 0;
        refreshEntries();
        lastValidateMs = static_cast<uint32_t>(SDL_GetTicks());
        lastValidateMap = static_cast<int>(mapGetCurrentMap());
        lastValidateElev = gElevation;
        lastValidateDudeTile = gDude != nullptr ? gDude->tile : -1;
    }

    void NearbyListScreen::back()
    {
        pendingPrimary = nullptr;
        pendingLook = nullptr;
        finished = true;
        muiRemove(this);
        gNearbyListPushed = false;
    }

    void NearbyListScreen::triggerSelected(bool lookOnly)
    {
        if (selected < 0 || selected >= static_cast<int>(entries.size())) {
            return;
        }
        Object* target = entries[selected].object;
        if (!objectExistsAtCurrentElevation(target)) {
            return;
        }
        if (lookOnly) {
            pendingLook = target;
        } else {
            pendingPrimary = target;
        }
        finished = true;
        muiRemove(this);
    }

    void NearbyListScreen::key(int keyCode)
    {
        if (keyCode == 27) { // KEY_ESCAPE
            back();
        }
    }

    void NearbyListScreen::build(MuiContext& ui)
    {
        if (finished || !isExplorationOverlayModalAllowed()) {
            return;
        }
        // Throttle live-object validation (O(N+E) single pass every 200ms or on map/elevation/position change).
        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        int curMap = static_cast<int>(mapGetCurrentMap());
        int dudeTile = gDude != nullptr ? gDude->tile : -1;
        if (curMap != lastValidateMap || gElevation != lastValidateElev) {
            refreshEntries();
            lastValidateMs = now;
            lastValidateMap = curMap;
            lastValidateElev = gElevation;
            lastValidateDudeTile = dudeTile;
        } else if (dudeTile != lastValidateDudeTile || static_cast<uint32_t>(now - lastValidateMs) >= kUiScanThrottleMs) {
            std::unordered_set<Object*> liveObjects;
            for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
                liveObjects.insert(obj);
            }
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const NearbyEntry& e) {
                return liveObjects.find(e.object) == liveObjects.end();
            }),
                entries.end());
            if (selected >= static_cast<int>(entries.size())) {
                selected = std::max(0, static_cast<int>(entries.size()) - 1);
            }
            lastValidateMs = now;
            lastValidateDudeTile = dudeTile;
        }

        ui.dim();

        MuiRect safe = ui.safeRect().inset(ui.dp(10.0f));
        float w = std::min(safe.w, ui.dp(460.0f));
        float h = std::min(safe.h, ui.dp(400.0f));
        MuiRect card = { safe.centerX() - w * 0.5f, safe.centerY() - h * 0.5f, w, h };

        if (ui.tappedOutside(card) || muiFocusPollUiButton(MuiFocusAction::Back)) {
            _gsound_red_butt_press(-1, 0);
            back();
            return;
        }

        const MuiThemePalette& pal = muiSkinPalette();
        const bool retro = muiSkinIsRetroTheme();
        std::u32string title = ceText(1398, "Nearby Objects");
        if (retro) {
            ui.region(card);
            muiSkinDrawSurfacePanel(card, ui.pixelsPerDp, MuiSurfaceVariant::Window, true, title);
        } else {
            ui.panel(card);
        }

        float pad = ui.dp(12.0f);
        float headerH = retro ? ui.dp(32.0f) : ui.dp(36.0f);
        if (!retro) {
            muiDrawTextAligned(title, { card.x + pad, card.y + ui.dp(6.0f), card.w - pad * 2.0f, headerH }, ui.dp(16.0f), muiTheme().accent, MuiAlign::Start, MuiAlign::Center);
        }

        float footerH = ui.dp(38.0f);
        MuiRect listArea = { card.x + pad, card.y + headerH + ui.dp(6.0f), card.w - pad * 2.0f, card.bottom() - (card.y + headerH + ui.dp(6.0f)) - footerH - ui.dp(14.0f) };
        if (retro) {
            muiSkinDrawCrtPanel(listArea, ui.pixelsPerDp, true);
        } else {
            muiFillRoundRect(listArea, ui.dp(6.0f), pal.crtBg);
            muiStrokeRoundRect(listArea, ui.dp(6.0f), ui.dp(1.0f), muiTheme().panelBorder);
        }

        MuiRect inner = listArea.inset(ui.dp(6.0f));
        if (entries.empty()) {
            muiDrawTextAligned(ceText(1401, "Nothing nearby."), inner, ui.dp(14.0f), pal.phosphorDim, MuiAlign::Center, MuiAlign::Center);
        } else {
            float rowH = ui.dp(40.0f);
            float rowGap = ui.dp(4.0f);
            float contentH = entries.size() * (rowH + rowGap);
            float offset = ui.scroll("nearby.list", inner, contentH);
            bool scrolling = ui.isScrolling("nearby.list");

            muiPushClip(inner);
            for (int i = 0; i < static_cast<int>(entries.size()); i++) {
                MuiRect rowRect = { inner.x, inner.y - offset + i * (rowH + rowGap), inner.w, rowH };
                if (rowRect.bottom() < inner.y || rowRect.y > inner.bottom()) {
                    continue;
                }

                std::string rowId = "nearby.item." + std::to_string(i);
                bool focused = ui.isFocused(rowId);
                if (focused) {
                    selected = i;
                }

                bool pressed = false;
                if (ui.touchable(rowId, rowRect, &pressed) && !scrolling) {
                    _gsound_red_butt_press(-1, 0);
                    selected = i;
                    triggerSelected(false);
                    if (finished) {
                        muiPopClip();
                        return;
                    }
                }

                bool active = (i == selected) || focused || pressed;
                if (active) {
                    muiFillRoundRect(rowRect, ui.dp(4.0f), pressed ? pal.selectedFill : pal.panelBg);
                    muiStrokeRoundRect(rowRect, ui.dp(4.0f), ui.dp(1.0f), focused ? pal.focusBracket : pal.phosphorPrimary);
                }

                const NearbyEntry& e = entries[i];
                float textPad = ui.dp(8.0f);
                std::u32string distText = muiDecodeUtf8(std::to_string(e.distance).c_str()) + U"m";
                std::u32string rightLabel = e.action + U" · " + distText;
                float rightSize = ui.dp(11.5f);
                float rightW = muiTextWidth(rightLabel, rightSize) + ui.dp(10.0f);

                std::u32string leftLabel = e.tag.empty() ? e.name : (e.tag + U" " + e.name);
                MuiRect leftRect = { rowRect.x + textPad, rowRect.y, std::max(10.0f, rowRect.w - rightW - textPad * 2.0f), rowRect.h };
                float leftSize = muiFitTextSize(leftLabel, leftRect.w, ui.dp(14.0f), ui.dp(10.0f));
                muiDrawTextAligned(leftLabel, leftRect, leftSize, active ? pal.phosphorBright : pal.phosphorPrimary, MuiAlign::Start, MuiAlign::Center);
                muiDrawTextAligned(rightLabel, { rowRect.x, rowRect.y, rowRect.w - textPad, rowRect.h }, rightSize, active ? pal.warningAccent : pal.phosphorDim, MuiAlign::End, MuiAlign::Center);

                if (focused) {
                    ui.drawFocusBrackets(rowRect);
                }
            }
            muiPopClip();

            if (muiFocusPollUiButton(MuiFocusAction::X)) {
                _gsound_med_butt_press(-1, 0);
                triggerSelected(true);
                if (finished) {
                    return;
                }
            }
        }

        // Footer buttons: Primary Confirm, Look, Close.
        float btnGap = ui.dp(8.0f);
        float btnW = (card.w - pad * 2.0f - btnGap * 2.0f) / 3.0f;
        float btnY = card.bottom() - footerH - ui.dp(8.0f);
        if (ui.button("nearby.confirm", { card.x + pad, btnY, btnW, footerH }, gamepadHintLabel(GamepadHintButton::A) + U" " + ceText(1327, "Confirm"), MuiButtonStyle::Primary)) {
            _gsound_red_butt_press(-1, 0);
            triggerSelected(false);
            return;
        }
        if (ui.button("nearby.look", { card.x + pad + btnW + btnGap, btnY, btnW, footerH }, gamepadHintLabel(GamepadHintButton::X) + U" " + ceText(1310, "Look"), MuiButtonStyle::Normal)) {
            _gsound_med_butt_press(-1, 0);
            triggerSelected(true);
            return;
        }
        if (ui.button("nearby.close", { card.x + pad + (btnW + btnGap) * 2.0f, btnY, btnW, footerH }, gamepadHintLabel(GamepadHintButton::B) + U" " + ceText(1326, "Back"), MuiButtonStyle::Normal)) {
            _gsound_red_butt_press(-1, 0);
            back();
            return;
        }
    }

    // MARK: Overlay drawing helpers

    void drawAdsorbedHint(MuiContext& ui, Object* target)
    {
        if (target == nullptr) {
            return;
        }
        // Let GamepadCursorScreen own the focus brackets & skill/item label during targeting mode.
        if (gamepadIsActive() && touchControlsIsTargetingMode(gameMouseGetMode())) {
            return;
        }
        // Avoid duplicating focus brackets if GamepadCursorScreen is already drawing this exact target.
        Object* gpTarget = nullptr;
        if (touchControlsGetGamepadCursor(nullptr, &gpTarget) && gpTarget == target && gamepadIsActive()) {
            return;
        }

        MuiRect targetRect;
        if (!muiObjectRect(target, &targetRect)) {
            return;
        }

        MuiRect padded = targetRect.inset(-ui.dp(4.0f));
        muiSkinDrawFocusBrackets(padded, ui.pixelsPerDp, ui.now);

        std::u32string name = objectDisplayName(target);
        std::u32string verb = primaryVerbForObject(target);
        std::u32string label = gamepadHintLabel(GamepadHintButton::A);
        if (!verb.empty()) {
            label += U" " + verb;
        }
        if (!name.empty()) {
            label += U": " + name;
        }

        float fontSize = ui.dp(12.0f);
        float padX = ui.dp(8.0f);
        float h = muiLineHeight(fontSize) + ui.dp(6.0f);
        float w = muiTextWidth(label, fontSize) + padX * 2.0f;
        MuiRect safe = ui.safeRect();
        float bx = std::clamp(padded.centerX() - w * 0.5f, safe.x + ui.dp(4.0f), std::max(safe.x + ui.dp(4.0f), safe.right() - w - ui.dp(4.0f)));
        float by = padded.bottom() + ui.dp(6.0f);
        if (by + h > safe.bottom() - ui.dp(24.0f)) {
            by = padded.y - h - ui.dp(6.0f);
        }
        const MuiThemePalette& pal = muiSkinPalette();
        MuiRect pill = { bx, by, w, h };
        muiFillRoundRect(pill, ui.dp(4.0f), pal.crtBg.withAlpha(225));
        muiStrokeRoundRect(pill, ui.dp(4.0f), ui.dp(1.2f), pal.focusBracket);
        muiDrawTextAligned(label, pill, fontSize, pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
    }

    void drawNonOverlappingItemLabels(MuiContext& ui)
    {
        if (!touchHudIsHighlightActive() || gDude == nullptr) {
            return;
        }

        struct LabelCandidate {
            MuiRect rect;
            std::u32string text;
            bool isAdsorbed = false;
            bool isEmpty = false;
            bool isLocked = false;
        };

        MuiRect screen = ui.screenRect();
        MuiRect safe = ui.safeRect().inset(ui.dp(4.0f));
        float fontSize = ui.dp(11.5f);
        float padX = ui.dp(7.0f);
        float padY = ui.dp(3.0f);
        float pillH = muiLineHeight(fontSize) + padY * 2.0f;

        std::vector<LabelCandidate> labels;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (obj->owner != nullptr || (obj->flags & OBJECT_HIDDEN) != 0) {
                continue;
            }
            ObjectType type = FrmId(obj).objectType();
            bool validItem = (type == OBJ_TYPE_ITEM);
            bool validCorpse = (type == OBJ_TYPE_CRITTER && critterIsDead(obj));
            if (!validItem && !validCorpse) {
                continue;
            }
            if (!touchHudHighlightOwns(obj) && !objectHasVisibleOutline(obj)) {
                continue;
            }

            MuiRect objRect;
            if (!muiObjectRect(obj, &objRect)) {
                continue;
            }
            if (objRect.right() < screen.x || objRect.x > screen.right() || objRect.bottom() < screen.y || objRect.y > screen.bottom()) {
                continue;
            }

            std::u32string name = objectDisplayName(obj);
            if (name.empty()) {
                continue;
            }

            bool isLocked = validItem && itemGetType(obj) == ITEM_TYPE_CONTAINER && objectIsLocked(obj);
            bool isEmpty = false;
            if (validCorpse) {
                if (critterFlagCheck(obj, CRITTER_NO_STEAL)) {
                    isEmpty = true;
                    name += U" " + ceText(1501, "[NO LOOT]");
                } else if (!explorationUxObjectHasVisibleLoot(obj)) {
                    isEmpty = true;
                    name += U" " + ceText(1500, "[EMPTY]");
                }
            } else if (isUnscriptedEmptyContainer(obj)) {
                isEmpty = true;
                name += U" " + ceText(1500, "[EMPTY]");
            }

            float w = std::min(muiTextWidth(name, fontSize) + padX * 2.0f, safe.w * 0.48f);
            float cx = objRect.centerX();
            float x = std::clamp(cx - w * 0.5f, safe.x, std::max(safe.x, safe.right() - w));
            float y = std::clamp(objRect.y - pillH - ui.dp(4.0f), safe.y, std::max(safe.y, safe.bottom() - pillH));

            labels.push_back({ { x, y, w, pillH }, name, obj == gAdsorbedTarget, isEmpty, isLocked });
        }

        if (labels.empty()) {
            return;
        }

        // Sort by Y descending (bottom-most first) so lower items anchor near their sprites
        // and higher labels shift upward cleanly without overlapping.
        std::sort(labels.begin(), labels.end(), [](const LabelCandidate& a, const LabelCandidate& b) {
            if (std::fabs(a.rect.y - b.rect.y) > 0.5f) {
                return a.rect.y > b.rect.y;
            }
            return a.rect.x < b.rect.x;
        });

        float gap = ui.dp(3.0f);
        auto rectsOverlap = [](const MuiRect& a, const MuiRect& b) {
            return a.x < b.right() && a.right() > b.x && a.y < b.bottom() && a.bottom() > b.y;
        };

        std::vector<MuiRect> placed;
        placed.reserve(labels.size());
        for (LabelCandidate& cand : labels) {
            bool movedUp = true;
            for (int iter = 0; iter < 16; iter++) {
                bool collided = false;
                for (const MuiRect& p : placed) {
                    if (rectsOverlap(cand.rect, p)) {
                        if (movedUp) {
                            cand.rect.y = p.y - cand.rect.h - gap;
                            if (cand.rect.y < safe.y) {
                                movedUp = false;
                                cand.rect.y = p.bottom() + gap;
                            }
                        } else {
                            cand.rect.y = p.bottom() + gap;
                        }
                        collided = true;
                        break;
                    }
                }
                if (!collided) {
                    break;
                }
            }
            cand.rect.y = std::clamp(cand.rect.y, safe.y, std::max(safe.y, safe.bottom() - cand.rect.h));
            placed.push_back(cand.rect);
        }

        const MuiThemePalette& pal = muiSkinPalette();
        for (const LabelCandidate& cand : labels) {
            MuiColor bg = pal.crtBg.withAlpha(cand.isEmpty ? 200 : 225);
            MuiColor border = cand.isAdsorbed
                ? pal.focusBracket
                : (cand.isLocked ? pal.dangerBorder.withAlpha(215) : (cand.isEmpty ? pal.textMuted.withAlpha(190) : pal.phosphorDim.withAlpha(215)));
            MuiColor textCol = cand.isAdsorbed
                ? pal.warningAccent
                : (cand.isLocked ? pal.dangerFg : (cand.isEmpty ? pal.textMuted : pal.phosphorBright));
            float radius = std::min(cand.rect.h * 0.5f, ui.dp(7.0f));
            muiFillRoundRect(cand.rect, radius, bg);
            muiStrokeRoundRect(cand.rect, radius, ui.dp(1.0f), border);
            float fit = muiFitTextSize(cand.text, cand.rect.w - padX * 1.4f, fontSize, ui.dp(9.0f));
            muiDrawTextAligned(cand.text, cand.rect, fit, textCol, MuiAlign::Center, MuiAlign::Center);
        }
    }

    void drawAreaInfoCard(MuiContext& ui)
    {
        if (!gAreaInfoOpen) {
            return;
        }

        MuiRect safe = ui.safeRect().inset(ui.dp(10.0f));
        float w = std::min(ui.dp(304.0f), safe.w * 0.50f);
        float pad = ui.dp(10.0f);
        float titleSize = ui.dp(13.5f);
        float bodySize = ui.dp(11.5f);
        float lineH = muiLineHeight(bodySize);

        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        int curMap = static_cast<int>(mapGetCurrentMap());
        int dudeTile = gDude != nullptr ? gDude->tile : -1;
        if (!gAreaInfoCache.valid
            || gAreaInfoCache.mapId != curMap
            || gAreaInfoCache.elevation != gElevation
            || gAreaInfoCache.dudeTile != dudeTile
            || static_cast<uint32_t>(now - gAreaInfoCache.lastRefreshMs) >= kUiScanThrottleMs) {
            gAreaInfoCache.place = muiPlaceText(mapGetCurrentMap(), gElevation);
            if (gAreaInfoCache.place.empty()) {
                gAreaInfoCache.place = ceText(1328, "Area Info");
            }
            gAreaInfoCache.exits = collectMapExits();
            gAreaInfoCache.localQuests.clear();
            gAreaInfoCache.trackedQuests.clear();

            std::vector<QuestItemView> activeItems = questTrackerGetItems(QuestFilterTab::Active);
            for (const QuestItemView& qv : activeItems) {
                if (qv.isCurrentCity && !qv.description.empty()) {
                    gAreaInfoCache.localQuests.push_back(muiDecodeGameText(qv.description.c_str()));
                }
                if (qv.pinned && !qv.description.empty()) {
                    gAreaInfoCache.trackedQuests.push_back({
                        muiDecodeGameText(qv.locationName.c_str()),
                        muiDecodeGameText(qv.description.c_str()),
                    });
                }
            }
            if (activeItems.empty()) {
                gAreaInfoCache.localQuests = collectLocalActiveQuests();
            }

            gAreaInfoCache.mapId = curMap;
            gAreaInfoCache.elevation = gElevation;
            gAreaInfoCache.dudeTile = dudeTile;
            gAreaInfoCache.lastRefreshMs = now;
            gAreaInfoCache.valid = true;
        }

        const std::u32string& place = gAreaInfoCache.place;
        const std::vector<ExitEntry>& exits = gAreaInfoCache.exits;
        const std::vector<std::u32string>& localQuests = gAreaInfoCache.localQuests;
        const std::vector<TrackedQuestLine>& trackedQuests = gAreaInfoCache.trackedQuests;

        const MuiThemePalette& pal = muiSkinPalette();
        const bool retro = muiSkinIsRetroTheme();
        std::vector<std::pair<std::u32string, MuiColor>> lines;
        lines.push_back({ ceText(1328, "Area Info") + U": " + place, pal.warningAccent });

        lines.push_back({ U"— " + ceText(1399, "Exits") + U" —", pal.phosphorPrimary });
        if (exits.empty()) {
            lines.push_back({ U"· --", pal.phosphorDim });
        } else {
            for (const ExitEntry& ex : exits) {
                std::u32string line = U"· " + ex.label;
                if (!ex.direction.empty()) {
                    line += U" [" + ex.direction + U"]";
                }
                lines.push_back({ line, pal.phosphorBright });
            }
        }

        lines.push_back({ U"— " + ceText(1646, "Current Area Quests") + U" —", pal.warningAccent });
        if (localQuests.empty()) {
            lines.push_back({ ceText(1401, "No active quests in this area"), pal.phosphorDim });
        } else {
            for (const std::u32string& q : localQuests) {
                for (const std::u32string& wrapped : muiWrapText(U"• " + q, w - pad * 2.0f, bodySize)) {
                    lines.push_back({ wrapped, pal.phosphorBright });
                }
            }
        }

        lines.push_back({ U"— " + ceText(1647, "Tracked Quests") + U" —", pal.warningAccent });
        if (trackedQuests.empty()) {
            lines.push_back({ ceText(1652, "No tracked quests"), pal.phosphorDim });
        } else {
            for (const TrackedQuestLine& tq : trackedQuests) {
                std::u32string prefix = tq.city.empty() ? U"★ " : (U"★ [" + tq.city + U"] ");
                for (const std::u32string& wrapped : muiWrapText(prefix + tq.text, w - pad * 2.0f, bodySize)) {
                    lines.push_back({ wrapped, pal.warningAccent });
                }
            }
        }

        float btnH = ui.dp(28.0f);
        float btnAreaH = btnH + ui.dp(6.0f);
        float contentH = pad * 2.0f + muiLineHeight(titleSize) + ui.dp(4.0f) + (lines.size() - 1) * (lineH + ui.dp(2.0f)) + btnAreaH;
        float maxH = safe.h * 0.76f;
        float h = std::min(contentH, maxH);
        float safeHeightDp = safe.h / std::max(ui.pixelsPerDp, 0.1f);
        float topOffset = ui.dp(safeHeightDp < 380.0f ? 48.0f : 54.0f);
        MuiRect miniBox{};
        if (computeHudMinimapBox(ui, &miniBox)) {
            topOffset = std::max(topOffset, (miniBox.bottom() - safe.y) + ui.dp(6.0f));
        }
        MuiRect card = { safe.right() - w, safe.y + topOffset, w, std::min(h, std::max(ui.dp(92.0f), safe.bottom() - (safe.y + topOffset))) };

        ui.region(card);
        if (retro) {
            muiSkinDrawCrtPanel(card, ui.pixelsPerDp, true);
            muiStrokeRoundRect(card, ui.dp(3.0f), ui.dp(1.2f), pal.phosphorDim);
        } else {
            muiFillRoundRect(card, ui.dp(6.0f), pal.crtBg.withAlpha(225));
            muiStrokeRoundRect(card, ui.dp(6.0f), ui.dp(1.0f), pal.phosphorDim);
        }

        MuiRect btnRect = { card.x + pad, card.bottom() - pad - btnH, card.w - pad * 2.0f, btnH };
        muiPushClip({ card.x + ui.dp(3.0f), card.y + ui.dp(3.0f), card.w - ui.dp(6.0f), std::max(0.0f, btnRect.y - card.y - ui.dp(6.0f)) });
        float y = card.y + pad;
        for (size_t i = 0; i < lines.size(); i++) {
            float sz = i == 0 ? titleSize : bodySize;
            float lh = muiLineHeight(sz);
            if (y + lh > btnRect.y - ui.dp(4.0f)) {
                break;
            }
            float fit = muiFitTextSize(lines[i].first, w - pad * 2.0f, sz, ui.dp(9.5f));
            muiDrawTextShadowed(lines[i].first, card.x + pad, y, fit, lines[i].second);
            y += lh + ui.dp(2.0f);
        }
        muiPopClip();

        bool viewPressed = false;
        if (ui.touchable("areainfo.view_quests", btnRect, &viewPressed)) {
            gDeferredAction = { DeferredActionKind::OpenQuestLog, nullptr, nullptr, gDude };
        }
        std::u32string viewLabel = ceText(1648, "View All Quests");
        if (retro) {
            muiSkinDrawIndustrialButton(btnRect, ui.pixelsPerDp, viewLabel, ui.dp(11.5f), MuiButtonStyle::AccentBorder, viewPressed, false);
        } else {
            muiFillRoundRect(btnRect, ui.dp(4.0f), viewPressed ? pal.selectedFill : pal.panelBg);
            muiStrokeRoundRect(btnRect, ui.dp(4.0f), ui.dp(1.0f), pal.focusBracket);
            muiDrawTextAligned(viewLabel, btnRect, muiFitTextSize(viewLabel, btnRect.w - ui.dp(10.0f), ui.dp(11.5f), ui.dp(9.0f)), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
        }
    }

    constexpr uint32_t kQuestToastFadeInMs = 250u;
    constexpr uint32_t kQuestToastHoldMs = 3200u;
    constexpr uint32_t kQuestToastFadeOutMs = 450u;
    constexpr uint32_t kQuestToastTotalMs = kQuestToastFadeInMs + kQuestToastHoldMs + kQuestToastFadeOutMs;

    void advanceQuestToastBanner(uint32_t now)
    {
        if (gActiveQuestToast.active) {
            uint32_t elapsed = static_cast<uint32_t>(now - gActiveQuestToast.startMs);
            if (elapsed >= kQuestToastTotalMs) {
                gActiveQuestToast.active = false;
            }
        }

        if (!gActiveQuestToast.active) {
            QuestTransitionToast next;
            if (questTrackerPopToast(&next)) {
                char buf[512];
                const char* fmt = muiText(next.isCompleted ? 1635 : 1634,
                    next.isCompleted ? "[Quest Done] %s: %s" : "[New Quest] %s: %s");
                std::snprintf(buf, sizeof(buf), fmt, next.locationName.c_str(), next.description.c_str());
                gActiveQuestToast.text = muiDecodeGameText(buf);
                gActiveQuestToast.isCompleted = next.isCompleted;
                gActiveQuestToast.startMs = now;
                gActiveQuestToast.active = true;
            }
        }
    }

    void drawQuestToastBanner(MuiContext& ui)
    {
        if (!gActiveQuestToast.active || gActiveQuestToast.text.empty()) {
            return;
        }

        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        uint32_t elapsed = static_cast<uint32_t>(now - gActiveQuestToast.startMs);
        if (elapsed >= kQuestToastTotalMs) {
            return;
        }
        float alpha = 1.0f;
        if (elapsed < kQuestToastFadeInMs) {
            alpha = static_cast<float>(elapsed) / static_cast<float>(kQuestToastFadeInMs);
        } else if (elapsed > kQuestToastFadeInMs + kQuestToastHoldMs) {
            alpha = 1.0f - static_cast<float>(elapsed - (kQuestToastFadeInMs + kQuestToastHoldMs)) / static_cast<float>(kQuestToastFadeOutMs);
        }
        alpha = std::clamp(alpha, 0.0f, 1.0f);
        if (alpha <= 0.01f) {
            return;
        }

        MuiRect safe = ui.safeRect();
        float fontSize = ui.dp(12.5f);
        float minW = std::min(safe.w - ui.dp(24.0f), ui.dp(240.0f));
        float maxW = std::min(safe.w - ui.dp(24.0f), ui.dp(460.0f));
        float w = std::clamp(muiTextWidth(gActiveQuestToast.text, fontSize) + ui.dp(30.0f), minW, std::max(minW, maxW));
        float h = ui.dp(32.0f);
        MuiRect banner = { safe.centerX() - w * 0.5f, safe.y + ui.dp(42.0f), w, h };

        const MuiThemePalette& pal = muiSkinPalette();
        MuiColor accent = gActiveQuestToast.isCompleted ? pal.phosphorBright : pal.warningAccent;
        MuiColor border = gActiveQuestToast.isCompleted ? pal.phosphorPrimary : pal.focusBracket;
        Uint8 bgAlpha = static_cast<Uint8>(236.0f * alpha);
        Uint8 fgAlpha = static_cast<Uint8>(255.0f * alpha);

        muiFillRoundRect(banner, ui.dp(5.0f), pal.crtBg.withAlpha(bgAlpha));
        muiStrokeRoundRect(banner, ui.dp(5.0f), ui.dp(1.4f), border.withAlpha(fgAlpha));
        muiFillRect({ banner.x + ui.dp(3.0f), banner.y + ui.dp(4.0f), ui.dp(3.0f), banner.h - ui.dp(8.0f) }, accent.withAlpha(fgAlpha));

        MuiRect textRect = { banner.x + ui.dp(12.0f), banner.y, banner.w - ui.dp(20.0f), banner.h };
        float fit = muiFitTextSize(gActiveQuestToast.text, textRect.w, fontSize, ui.dp(9.5f));
        muiDrawTextAligned(gActiveQuestToast.text, textRect, fit, accent.withAlpha(fgAlpha), MuiAlign::Center, MuiAlign::Center);
    }

    bool drawQuickReloadPrompt(MuiContext& ui)
    {
        if (!gReloadPromptActive) {
            return false;
        }
        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        uint32_t elapsed = static_cast<uint32_t>(now - gReloadPromptStartMs);
        if (elapsed >= kReloadPromptDurationMs) {
            gReloadPromptActive = false;
            gReloadPromptStartMs = 0;
            return false;
        }
        if (isInCombat() || muiHasModal()) {
            return false;
        }

        float remainingRatio = static_cast<float>(kReloadPromptDurationMs - elapsed) / static_cast<float>(kReloadPromptDurationMs);
        remainingRatio = std::clamp(remainingRatio, 0.0f, 1.0f);

        std::u32string label = gamepadHintLabel(GamepadHintButton::X) + U" " + ceText(1396, "Reload Both Hands");
        float fontSize = ui.dp(13.0f);
        float w = std::max(ui.dp(210.0f), muiTextWidth(label, fontSize) + ui.dp(28.0f));
        float h = ui.dp(36.0f);
        MuiRect safe = ui.safeRect();
        MuiRect bar = { safe.centerX() - w * 0.5f, safe.bottom() - h - ui.dp(28.0f), w, h };

        bool pressed = false;
        if (ui.touchable("exploration.quick_reload", bar, &pressed)) {
            gDeferredAction = { DeferredActionKind::QuickReloadBothHands, nullptr, nullptr, gDude };
        }

        const MuiThemePalette& pal = muiSkinPalette();
        if (muiSkinIsRetroTheme()) {
            muiSkinDrawIndustrialButton(bar, ui.pixelsPerDp, label, fontSize, MuiButtonStyle::AccentBorder, pressed, false);
        } else {
            muiFillRoundRect(bar, ui.dp(6.0f), pressed ? pal.selectedFill : pal.crtBg.withAlpha(235));
            muiStrokeRoundRect(bar, ui.dp(6.0f), ui.dp(1.2f), pal.phosphorPrimary);
            muiDrawTextAligned(label, bar, fontSize, pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
        }

        // Countdown progress stripe along the bottom edge.
        MuiRect prog = { bar.x + ui.dp(4.0f), bar.bottom() - ui.dp(4.0f), (bar.w - ui.dp(8.0f)) * remainingRatio, ui.dp(2.5f) };
        muiFillRect(prog, pal.warningAccent);
        return true;
    }

    void pruneExpiredWorldFeedbacks(uint32_t now)
    {
        int currentMap = static_cast<int>(mapGetCurrentMap());
        gWorldFeedbacks.erase(std::remove_if(gWorldFeedbacks.begin(), gWorldFeedbacks.end(), [&](const WorldFeedbackEntry& e) {
            if (e.map != currentMap || e.elevation != gElevation) {
                return true;
            }
            return static_cast<uint32_t>(now - e.startMs) >= kWorldFeedbackDurationMs;
        }),
            gWorldFeedbacks.end());
    }

    void drawWorldFeedbackBubbles(MuiContext& ui)
    {
        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        pruneExpiredWorldFeedbacks(now);
        if (gWorldFeedbacks.empty() || screenGetWidth() <= 0) {
            return;
        }

        float scale = ui.screenRect().w / static_cast<float>(screenGetWidth());
        MuiRect screen = ui.screenRect();
        MuiRect safe = ui.safeRect().inset(ui.dp(6.0f));

        for (WorldFeedbackEntry& e : gWorldFeedbacks) {
            MuiRect anchorRect = { 0.0f, 0.0f, 0.0f, 0.0f };
            bool anchored = false;
            if (e.target != nullptr && objectExistsAtCurrentElevation(e.target) && muiObjectRect(e.target, &anchorRect)) {
                objectGetRect(e.target, &e.worldRect);
                e.hasWorldRect = true;
                anchored = true;
            } else if (e.hasWorldRect) {
                int left = 0, top = 0, right = 0, bottom = 0;
                worldViewWorldToScreen(e.worldRect.left, e.worldRect.top, &left, &top);
                worldViewWorldToScreen(e.worldRect.right, e.worldRect.bottom, &right, &bottom);
                anchorRect = { left * scale, top * scale, (right - left + 1) * scale, (bottom - top + 1) * scale };
                anchored = true;
            }
            if (!anchored) {
                continue;
            }
            if (anchorRect.right() < screen.x - ui.dp(40.0f) || anchorRect.x > screen.right() + ui.dp(40.0f)
                || anchorRect.bottom() < screen.y - ui.dp(40.0f) || anchorRect.y > screen.bottom() + ui.dp(40.0f)) {
                continue;
            }

            uint32_t elapsedMs = static_cast<uint32_t>(now - e.startMs);
            float t = std::clamp(static_cast<float>(elapsedMs) / static_cast<float>(kWorldFeedbackDurationMs), 0.0f, 1.0f);
            float elapsedSec = static_cast<float>(elapsedMs) * 0.001f;

            const MuiThemePalette& pal = muiSkinPalette();
            MuiColor accentColor = pal.warningAccent;
            MuiColor textColor = pal.warningAccent;
            std::u32string badgeGlyph;
            if (e.kind == WorldFeedbackKind::Blocked) {
                accentColor = pal.dangerBorder;
                textColor = pal.dangerFg;
                badgeGlyph = U"!";
            } else if (e.kind == WorldFeedbackKind::Info) {
                accentColor = pal.phosphorPrimary;
                textColor = pal.phosphorBright;
                badgeGlyph = U"\x2022";
            }

            // 1. Expanding pulse ring around the tapped object's mask (first 460 ms).
            if (!muiReduceMotion() && elapsedMs < 460) {
                float pulseT = static_cast<float>(elapsedMs) / 460.0f;
                float easeOut = 1.0f - (1.0f - pulseT) * (1.0f - pulseT);
                Uint8 ringAlpha = static_cast<Uint8>(220.0f * (1.0f - easeOut));
                MuiRect ringRect = anchorRect.inset(-ui.dp(2.0f + 11.0f * easeOut));
                muiStrokeRoundRect(ringRect, ui.dp(5.0f), ui.dp(1.8f), accentColor.withAlpha(ringAlpha));
            }

            // 2. Damped horizontal micro-shake (first 280 ms) + upward float & smooth fade.
            float appear = std::min(1.0f, static_cast<float>(elapsedMs) / 95.0f);
            float fadeOut = t > 0.72f ? std::max(0.0f, 1.0f - (t - 0.72f) / 0.28f) : 1.0f;
            float alphaFactor = appear * fadeOut;
            if (alphaFactor <= 0.01f) {
                continue;
            }

            float shakeX = 0.0f;
            if (!muiReduceMotion() && e.kind != WorldFeedbackKind::Info && elapsedSec < 0.28f) {
                shakeX = std::sin(elapsedSec * 52.0f) * std::exp(-elapsedSec * 11.0f) * ui.dp(5.5f);
            }
            float floatY = muiReduceMotion() ? 0.0f : (-ui.dp(13.0f) * (1.0f - std::pow(1.0f - t, 2.2f)));

            // 3. Capsule badge anchored right beside / above the object's mask.
            float fontSize = ui.dp(12.5f);
            float padX = ui.dp(9.0f);
            float badgeSize = ui.dp(15.0f);
            float gap = ui.dp(6.0f);
            float textW = muiTextWidth(e.text, fontSize);
            float pillH = std::max(muiLineHeight(fontSize) + ui.dp(8.0f), ui.dp(25.0f));
            float pillW = std::min(safe.w, padX * 2.0f + badgeSize + gap + textW);

            // Prefer placing right beside the upper-right of the mask; if clipped, center above or below.
            float px = anchorRect.right() + ui.dp(6.0f) + shakeX;
            float py = anchorRect.y + std::min(anchorRect.h * 0.2f, ui.dp(10.0f)) - pillH * 0.5f + floatY;
            if (px + pillW > safe.right()) {
                px = anchorRect.centerX() - pillW * 0.5f + shakeX;
                py = anchorRect.y - pillH - ui.dp(6.0f) + floatY;
                if (py < safe.y) {
                    py = anchorRect.bottom() + ui.dp(6.0f) + floatY;
                }
            }
            px = std::clamp(px, safe.x, std::max(safe.x, safe.right() - pillW));
            py = std::clamp(py, safe.y, std::max(safe.y, safe.bottom() - pillH));

            MuiRect pill = { px, py, pillW, pillH };
            float radius = pillH * 0.5f;
            Uint8 bgAlpha = static_cast<Uint8>(238.0f * alphaFactor);
            Uint8 fgAlpha = static_cast<Uint8>(255.0f * alphaFactor);

            // Subtle drop shadow + dark CRT body + accent border.
            muiFillRoundRect({ pill.x + ui.dp(1.0f), pill.y + ui.dp(2.0f), pill.w, pill.h }, radius, muiRgb(0x000000, static_cast<Uint8>(135.0f * alphaFactor)));
            muiFillRoundRect(pill, radius, muiRgb(0x09120C, bgAlpha));
            muiStrokeRoundRect(pill, radius, ui.dp(1.4f), accentColor.withAlpha(fgAlpha));

            // Left circular status badge + crisp localized text.
            float badgeCx = pill.x + padX + badgeSize * 0.5f;
            float badgeCy = pill.centerY();
            float badgeR = badgeSize * 0.5f;
            muiFillCircle(badgeCx, badgeCy, badgeR, accentColor.withAlpha(static_cast<Uint8>(55.0f * alphaFactor)));
            muiStrokeCircle(badgeCx, badgeCy, badgeR, ui.dp(1.1f), accentColor.withAlpha(fgAlpha));
            if (badgeGlyph.empty()) {
                float d = badgeR * 0.62f;
                muiDrawLine(badgeCx - d, badgeCy + d, badgeCx + d, badgeCy - d, ui.dp(1.3f), accentColor.withAlpha(fgAlpha));
            } else {
                muiDrawTextAligned(badgeGlyph, { badgeCx - badgeR, pill.y, badgeSize, pill.h }, ui.dp(10.5f), accentColor.withAlpha(fgAlpha), MuiAlign::Center, MuiAlign::Center);
            }

            MuiRect textRect = { pill.x + padX + badgeSize + gap, pill.y, std::max(10.0f, pill.w - (padX * 2.0f + badgeSize + gap)), pill.h };
            float fit = muiFitTextSize(e.text, textRect.w, fontSize, ui.dp(9.5f));
            muiDrawTextAligned(e.text, textRect, fit, textColor.withAlpha(fgAlpha), MuiAlign::Start, MuiAlign::Center);
        }
    }

    // MARK: Overlapping Tap Disambiguator Modal

    class DisambiguatorScreen : public MuiScreen {
    public:
        DisambiguatorScreen()
        {
            modal = true;
        }

        bool isActive() override
        {
            return !finished && isExplorationOverlayModalAllowed();
        }

        void open(const std::vector<NearbyEntry>& list, float anchorUiX, float anchorUiY)
        {
            entries = list;
            anchorX = anchorUiX;
            anchorY = anchorUiY;
            selected = 0;
            chosenTarget = nullptr;
            finished = false;
        }

        void back() override;

        void build(MuiContext& ui) override
        {
            if (finished || !isExplorationOverlayModalAllowed()) {
                return;
            }
            entries.erase(std::remove_if(entries.begin(), entries.end(), [](const NearbyEntry& e) {
                return !objectExistsAtCurrentElevation(e.object);
            }),
                entries.end());
            if (entries.empty()) {
                back();
                return;
            }
            if (selected >= static_cast<int>(entries.size())) {
                selected = static_cast<int>(entries.size()) - 1;
            }

            if (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Back)) {
                _gsound_red_butt_press(-1, 0);
                back();
                return;
            }

            MuiRect safe = ui.safeRect().inset(ui.dp(8.0f));
            float rowH = ui.dp(36.0f);
            float rowGap = ui.dp(4.0f);
            float headerH = ui.dp(26.0f);
            float pad = ui.dp(8.0f);
            float w = std::min(safe.w, ui.dp(248.0f));
            float h = std::min(safe.h, pad * 2.0f + headerH + entries.size() * rowH + (entries.size() - 1) * rowGap);

            float px = std::clamp(anchorX + ui.dp(12.0f), safe.x, std::max(safe.x, safe.right() - w));
            float py = std::clamp(anchorY - h * 0.5f, safe.y, std::max(safe.y, safe.bottom() - h));
            MuiRect card = { px, py, w, h };

            if (touchHudIsEnabled()) {
                const HudElementId kTopHudIds[] = {
                    HudElementId::Menu,
                    HudElementId::QuickSave,
                    HudElementId::QuickLoad,
                    HudElementId::StatusCapsule,
                    HudElementId::Inventory,
                    HudElementId::Character,
                    HudElementId::Pipboy,
                    HudElementId::Map,
                };
                const float hudPad = ui.dp(6.0f);
                bool shifted = true;
                for (int pass = 0; pass < 3 && shifted; pass++) {
                    shifted = false;
                    for (HudElementId id : kTopHudIds) {
                        MuiRect r {};
                        if (!touchHudGetElementRect(id, &r) || r.w <= 0.0f || r.h <= 0.0f || r.centerY() >= safe.centerY()) {
                            continue;
                        }
                        if (rectsOverlapWithPad(card, r, hudPad)) {
                            card.y = r.bottom() + hudPad;
                            shifted = true;
                        }
                    }
                }
                card.y = std::min(card.y, std::max(safe.y, safe.bottom() - h));
            }

            if (ui.tappedOutside(card)) {
                back();
                return;
            }

            const MuiThemePalette& pal = muiSkinPalette();
            ui.region(card);
            if (muiSkinIsRetroTheme()) {
                muiSkinDrawSurfacePanel(card, ui.pixelsPerDp, MuiSurfaceVariant::Window, true, ceText(1543, "Select Target"));
            } else {
                muiFillRoundRect(card, ui.dp(6.0f), pal.crtBg.withAlpha(242));
                muiStrokeRoundRect(card, ui.dp(6.0f), ui.dp(1.2f), pal.focusBracket);
                muiDrawTextAligned(ceText(1543, "Select Target"), { card.x + pad, card.y + ui.dp(3.0f), card.w - pad * 2.0f, headerH }, ui.dp(12.5f), pal.warningAccent, MuiAlign::Start, MuiAlign::Center);
            }

            float y = card.y + headerH + ui.dp(4.0f);
            for (size_t i = 0; i < entries.size(); i++) {
                MuiRect row = { card.x + pad, y, card.w - pad * 2.0f, rowH };
                y += rowH + rowGap;

                std::string id = "disambig.row." + std::to_string(i);
                bool focused = ui.isFocused(id);
                bool pressed = false;
                if (ui.touchable(id, row, &pressed)) {
                    _gsound_red_butt_press(-1, 0);
                    chosenTarget = entries[i].object;
                    finished = true;
                    muiRemove(this);
                    return;
                }
                muiFillRoundRect(row, ui.dp(4.0f), pressed ? pal.selectedFill : (focused ? pal.panelBg : pal.crtShadow));
                muiStrokeRoundRect(row, ui.dp(4.0f), ui.dp(1.0f), focused ? pal.focusBracket : pal.phosphorDim);
                std::u32string label = entries[i].tag.empty() ? entries[i].name : (entries[i].tag + U" " + entries[i].name);
                float fit = muiFitTextSize(label, row.w - ui.dp(12.0f), ui.dp(12.5f), ui.dp(9.5f));
                muiDrawTextAligned(label, { row.x + ui.dp(6.0f), row.y, row.w - ui.dp(12.0f), row.h }, fit, focused ? pal.warningAccent : pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
            }
        }

        Object* chosenTarget = nullptr;

    private:
        std::vector<NearbyEntry> entries;
        float anchorX = 0.0f;
        float anchorY = 0.0f;
        int selected = 0;
    };

    DisambiguatorScreen gDisambiguatorScreen;
    bool gDisambiguatorPushed = false;

    void DisambiguatorScreen::back()
    {
        chosenTarget = nullptr;
        finished = true;
        muiRemove(this);
        gDisambiguatorPushed = false;
    }

    // MARK: Active Search Pulse, Quick-Loot Hover Card, Lock Assist, Party Strip, & HUD Minimap

    void drawSearchPulse(MuiContext& ui)
    {
        if (!gSearchPulseActive || gDude == nullptr) {
            return;
        }
        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        uint32_t elapsedMs = static_cast<uint32_t>(now - gSearchPulseStartMs);
        if (elapsedMs >= kSearchPulseDurationMs) {
            gSearchPulseActive = false;
            gSearchPulseStartMs = 0;
            return;
        }

        MuiRect dudeRect;
        if (!muiObjectRect(gDude, &dudeRect)) {
            return;
        }

        const MuiThemePalette& pal = muiSkinPalette();
        float t = static_cast<float>(elapsedMs) / static_cast<float>(kSearchPulseDurationMs);
        float ease = 1.0f - std::pow(1.0f - t, 2.4f);
        float maxRadius = std::min(ui.screenRect().w, ui.screenRect().h) * 0.46f;
        float rOuter = ui.dp(18.0f) + maxRadius * ease;
        Uint8 alphaOuter = static_cast<Uint8>(215.0f * (1.0f - t));
        muiStrokeCircle(dudeRect.centerX(), dudeRect.centerY(), rOuter, ui.dp(2.2f), pal.phosphorBright.withAlpha(alphaOuter));
        if (t > 0.14f) {
            float t2 = (t - 0.14f) / 0.86f;
            float rInner = ui.dp(14.0f) + maxRadius * 0.78f * (1.0f - std::pow(1.0f - t2, 2.2f));
            Uint8 alphaInner = static_cast<Uint8>(165.0f * (1.0f - t2));
            muiStrokeCircle(dudeRect.centerX(), dudeRect.centerY(), rInner, ui.dp(1.4f), pal.warningAccent.withAlpha(alphaInner));
        }
    }

    bool isQuickLootableTarget(Object* target)
    {
        if (target == nullptr || gDude == nullptr || isInCombat() || !settings.handheld.quick_loot_popup) {
            return false;
        }
        if (tileDistanceBetween(gDude->tile, target->tile) > 2) {
            return false;
        }
        ObjectType type = FrmId(target).objectType();
        if (type == OBJ_TYPE_CRITTER) {
            if (!critterIsDead(target) || critterFlagCheck(target, CRITTER_NO_STEAL) || objectIsPartyMember(target)) {
                return false;
            }
        } else if (type == OBJ_TYPE_ITEM) {
            if (itemGetType(target) != ITEM_TYPE_CONTAINER || objectIsLocked(target) || target->sid != -1) {
                return false;
            }
        } else {
            return false;
        }
        return explorationUxObjectHasVisibleLoot(target);
    }

    bool drawQuickLootCard(MuiContext& ui)
    {
        Object* target = explorationUxGetAdsorbedTarget();
        if (!isQuickLootableTarget(target)) {
            return false;
        }

        MuiRect targetRect;
        if (!muiObjectRect(target, &targetRect)) {
            return false;
        }

        struct QuickItem {
            Object* item;
            int qty;
        };
        std::vector<QuickItem> visibleItems;
        const Inventory& inv = target->data.inventory;
        for (int i = inv.length - 1; i >= 0 && visibleItems.size() < 4; i--) {
            if (inv.items[i].item != nullptr && inv.items[i].quantity > 0 && !itemIsHidden(inv.items[i].item)) {
                visibleItems.push_back({ inv.items[i].item, inv.items[i].quantity });
            }
        }
        if (visibleItems.empty()) {
            return false;
        }

        MuiRect safe = ui.safeRect().inset(ui.dp(6.0f));
        float pad = ui.dp(6.0f);
        float headerH = ui.dp(24.0f);
        float rowH = ui.dp(28.0f);
        float rowGap = ui.dp(3.0f);
        float cardW = std::min(safe.w * 0.46f, ui.dp(196.0f));
        float cardH = pad * 2.0f + headerH + ui.dp(4.0f) + visibleItems.size() * rowH + (visibleItems.size() - 1) * rowGap;

        float cx = targetRect.right() + ui.dp(10.0f);
        if (cx + cardW > safe.right()) {
            cx = targetRect.x - cardW - ui.dp(10.0f);
        }
        cx = std::clamp(cx, safe.x, std::max(safe.x, safe.right() - cardW));
        float cy = std::clamp(targetRect.centerY() - cardH * 0.5f, safe.y + ui.dp(46.0f), std::max(safe.y + ui.dp(46.0f), safe.bottom() - cardH - ui.dp(40.0f)));
        MuiRect card = { cx, cy, cardW, cardH };

        const MuiThemePalette& pal = muiSkinPalette();
        ui.region(card);
        muiFillRoundRect(card, ui.dp(6.0f), pal.crtBg.withAlpha(232));
        muiStrokeRoundRect(card, ui.dp(6.0f), ui.dp(1.3f), pal.focusBracket);

        std::u32string title = ceText(1542, "Quick Loot");
        float takeBtnW = ui.dp(66.0f);
        MuiRect titleRect = { card.x + pad, card.y + pad, std::max(ui.dp(30.0f), card.w - pad * 2.0f - takeBtnW - ui.dp(4.0f)), headerH };
        muiDrawTextAligned(title, titleRect, muiFitTextSize(title, titleRect.w, ui.dp(11.5f), ui.dp(9.0f)), pal.warningAccent, MuiAlign::Start, MuiAlign::Center);

        MuiRect takeAllRect = { card.right() - pad - takeBtnW, card.y + pad, takeBtnW, headerH };
        std::u32string takeAllLabel = (gamepadIsActive() ? (gamepadHintLabel(GamepadHintButton::X) + U" ") : U"") + ceText(1541, "Take All");
        bool takeAllPressed = false;
        if (ui.touchable("quickloot.takeall", takeAllRect, &takeAllPressed)) {
            gDeferredAction = { DeferredActionKind::QuickLootAll, target, nullptr, gDude };
        }
        muiFillRoundRect(takeAllRect, ui.dp(4.0f), takeAllPressed ? pal.selectedFill : pal.panelBg);
        muiStrokeRoundRect(takeAllRect, ui.dp(4.0f), ui.dp(1.0f), pal.phosphorPrimary);
        muiDrawTextAligned(takeAllLabel, takeAllRect, muiFitTextSize(takeAllLabel, takeAllRect.w - ui.dp(6.0f), ui.dp(10.5f), ui.dp(8.0f)), pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);

        float y = card.y + pad + headerH + ui.dp(4.0f);
        for (size_t i = 0; i < visibleItems.size(); i++) {
            MuiRect row = { card.x + pad, y, card.w - pad * 2.0f, rowH };
            y += rowH + rowGap;

            bool rowPressed = false;
            if (ui.touchable("quickloot.item." + std::to_string(i), row, &rowPressed)) {
                gDeferredAction = { DeferredActionKind::QuickLootSingle, target, visibleItems[i].item, gDude };
            }
            muiFillRoundRect(row, ui.dp(3.5f), rowPressed ? pal.selectedFill : pal.crtShadow);
            muiStrokeRoundRect(row, ui.dp(3.5f), ui.dp(1.0f), pal.phosphorDim.withAlpha(185));

            MuiRect iconBox = { row.x + ui.dp(3.0f), row.y + ui.dp(2.0f), row.h - ui.dp(4.0f), row.h - ui.dp(4.0f) };
            int aw = 0, ah = 0;
            SDL_Texture* tex = muiArtTexture(itemGetInventoryFrmId(visibleItems[i].item), 0, &aw, &ah);
            if (tex != nullptr && aw > 0 && ah > 0) {
                muiDrawTexture(tex, muiFitRect(iconBox, static_cast<float>(aw), static_cast<float>(ah)));
            }

            std::u32string qtyStr = U"x" + muiDecodeUtf8(std::to_string(visibleItems[i].qty).c_str());
            float qtyW = muiTextWidth(qtyStr, ui.dp(10.5f)) + ui.dp(6.0f);
            MuiRect nameRect = { iconBox.right() + ui.dp(5.0f), row.y, std::max(ui.dp(20.0f), row.right() - qtyW - iconBox.right() - ui.dp(8.0f)), row.h };
            std::u32string itemName = objectDisplayName(visibleItems[i].item);
            muiDrawTextAligned(itemName, nameRect, muiFitTextSize(itemName, nameRect.w, ui.dp(11.5f), ui.dp(8.5f)), pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
            muiDrawTextAligned(qtyStr, { row.right() - qtyW - ui.dp(4.0f), row.y, qtyW, row.h }, ui.dp(10.5f), pal.warningAccent, MuiAlign::End, MuiAlign::Center);
        }
        return true;
    }

    bool drawLockAssistBar(MuiContext& ui)
    {
        if (!isLockAssistStateValid()) {
            return false;
        }

        MuiRect targetRect;
        if (!muiObjectRect(gLockAssistTarget, &targetRect)) {
            return false;
        }

        Object* bestActor = findBestLockpickActor();
        int bestSkill = (bestActor != nullptr) ? skillGetValue(bestActor, SKILL_LOCKPICK) : 0;

        std::u32string actorTag;
        if (bestActor != nullptr && bestActor != gDude) {
            actorTag = objectDisplayName(bestActor) + U" ";
        }
        std::u32string pickPrefix = gamepadIsActive() ? (gamepadHintLabel(GamepadHintButton::X) + U" ") : U"";
        std::u32string pickLabel = pickPrefix + ceText(1554, "Lockpick") + U" (" + actorTag + muiDecodeUtf8(std::to_string(bestSkill).c_str()) + U"%)";
        std::u32string itemLabel = ceText(1555, "Use Item");

        MuiRect safe = ui.safeRect().inset(ui.dp(6.0f));
        float font = ui.dp(11.5f);
        float h = ui.dp(28.0f);
        float gap = ui.dp(5.0f);
        float w1 = std::min(safe.w * 0.55f, muiTextWidth(pickLabel, font) + ui.dp(18.0f));
        float w2 = muiTextWidth(itemLabel, font) + ui.dp(18.0f);
        float totalW = w1 + gap + w2;

        float bx = std::clamp(targetRect.centerX() - totalW * 0.5f, safe.x, std::max(safe.x, safe.right() - totalW));
        float by = targetRect.bottom() + ui.dp(8.0f);
        if (by + h > safe.bottom() - ui.dp(20.0f)) {
            by = std::max(safe.y, targetRect.y - h - ui.dp(34.0f));
        }

        MuiRect btnPick = { bx, by, w1, h };
        MuiRect btnItem = { bx + w1 + gap, by, w2, h };
        bool p1 = false, p2 = false;
        if (ui.touchable("lockassist.pick", btnPick, &p1)) {
            gDeferredAction = { DeferredActionKind::LockpickSkill, gLockAssistTarget, nullptr, bestActor };
            gLockAssistActive = false;
            gLockAssistXTracking = false;
            gLockAssistStartMs = 0;
        }
        if (ui.touchable("lockassist.item", btnItem, &p2)) {
            gDeferredAction = { DeferredActionKind::LockUseItem, gLockAssistTarget, nullptr, gDude };
            gLockAssistActive = false;
            gLockAssistXTracking = false;
            gLockAssistStartMs = 0;
        }

        bool xHolding = gLockAssistXTracking && gamepadIsActive() && gamepadPressed(GamepadButton::X);
        float xHoldRatio = xHolding
            ? std::clamp(static_cast<float>(gamepadHeldMs(GamepadButton::X)) / static_cast<float>(kLockAssistLongPressMs), 0.0f, 1.0f)
            : 0.0f;

        const MuiThemePalette& pal = muiSkinPalette();
        muiFillRoundRect(btnPick, h * 0.5f, (p1 || xHolding) ? pal.selectedFill : pal.panelBg.withAlpha(238));
        muiStrokeRoundRect(btnPick, h * 0.5f, ui.dp(1.2f), pal.focusBracket);
        muiDrawTextAligned(pickLabel, btnPick, muiFitTextSize(pickLabel, btnPick.w - ui.dp(10.0f), font, ui.dp(9.0f)), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);

        muiFillRoundRect(btnItem, h * 0.5f, p2 ? pal.selectedFill : pal.crtBg.withAlpha(238));
        if (xHoldRatio > 0.0f) {
            float barW = std::max(ui.dp(6.0f), (btnItem.w - ui.dp(8.0f)) * xHoldRatio);
            muiFillRoundRect({ btnItem.x + ui.dp(4.0f), btnItem.bottom() - ui.dp(4.0f), barW, ui.dp(2.5f) }, ui.dp(1.0f), pal.phosphorBright);
        }
        muiStrokeRoundRect(btnItem, h * 0.5f, ui.dp(1.2f), xHolding ? pal.phosphorBright : pal.phosphorPrimary);
        muiDrawTextAligned(itemLabel, btnItem, font, pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
        return true;
    }

    void drawPartyPortraitStrip(MuiContext& ui)
    {
        if (!settings.handheld.party_portrait_strip || gDude == nullptr) {
            return;
        }

        if (!gSyncedPartyStripSetting || gLastPartyStripCollapsedSetting != settings.handheld.party_strip_collapsed) {
            gPartyStripCollapsed = settings.handheld.party_strip_collapsed;
            gLastPartyStripCollapsedSetting = settings.handheld.party_strip_collapsed;
            gSyncedPartyStripSetting = true;
            if (gPartyStripCollapsed) {
                gExpandedPartyMember = nullptr;
            }
        }

        std::vector<Object*> companions;
        for (Object* m : get_all_party_members_objects(false)) {
            if (m != nullptr && m != gDude && m->elevation == gElevation && !critterIsDead(m) && (m->flags & OBJECT_HIDDEN) == 0) {
                companions.push_back(m);
            }
        }
        if (companions.empty()) {
            gExpandedPartyMember = nullptr;
            return;
        }

        const MuiThemePalette& pal = muiSkinPalette();
        MuiRect safe = ui.safeRect();
        float safeWidthDp = safe.w / std::max(ui.pixelsPerDp, 0.1f);
        float safeHeightDp = safe.h / std::max(ui.pixelsPerDp, 0.1f);
        bool compact = safeWidthDp < 540.0f || safeHeightDp < 380.0f;
        bool touchChrome = touchHudIsEnabled() && !gamepadIsActive();

        float x = safe.x + ui.dp(6.0f);
        if (touchChrome) {
            MuiRect toolsRect{};
            if (touchHudGetElementRect(HudElementId::Skills, &toolsRect) && toolsRect.w > 0.0f) {
                x = std::max(x, toolsRect.right() + ui.dp(6.0f));
            } else {
                x = safe.x + ui.dp(58.0f);
            }
        }

        float headerH = ui.dp(compact ? 22.0f : 24.0f);
        float cardW = ui.dp(compact ? 98.0f : 116.0f);
        float cardH = ui.dp(compact ? 30.0f : 36.0f);
        float gap = ui.dp(4.0f);
        float minTopY = safe.y + ui.dp(62.0f);
        MuiRect statusRect{};
        if (touchHudGetElementRect(HudElementId::StatusCapsule, &statusRect) && statusRect.h > 0.0f
            && statusRect.x < safe.x + ui.dp(260.0f)) {
            minTopY = std::max(minTopY, statusRect.bottom() + ui.dp(6.0f));
        }

        size_t maxShown = 5;
        if (compact) {
            float availH = std::max(cardH + gap, (safe.bottom() - ui.dp(62.0f)) - minTopY - headerH - ui.dp(26.0f));
            maxShown = std::clamp<size_t>(static_cast<size_t>(availH / (cardH + gap)), 1, 4);
        }
        size_t shownCount = std::min<size_t>(companions.size(), maxShown);
        float totalH = headerH + (gPartyStripCollapsed ? 0.0f : (gap + shownCount * (cardH + gap) + ui.dp(24.0f)));
        float startY = compact
            ? minTopY
            : std::clamp(safe.centerY() - totalH * 0.5f, minTopY, std::max(minTopY, safe.bottom() - totalH - ui.dp(62.0f)));

        char partyBuf[64];
        std::snprintf(partyBuf, sizeof(partyBuf), muiText(1674, "Party (%d)"), static_cast<int>(companions.size()));
        std::u32string toggleLabel = (gPartyStripCollapsed ? U"> " : U"< ") + muiDecodeGameText(partyBuf);
        float toggleW = gPartyStripCollapsed ? std::min(cardW, muiTextWidth(toggleLabel, ui.dp(11.0f)) + ui.dp(16.0f)) : cardW;
        MuiRect toggleRect = { x, startY, toggleW, headerH };
        bool togglePressed = false;
        if (ui.touchable("partystrip.toggle", toggleRect, &togglePressed)) {
            _gsound_med_butt_press(-1, 0);
            gPartyStripCollapsed = !gPartyStripCollapsed;
            if (gPartyStripCollapsed) {
                gExpandedPartyMember = nullptr;
            }
        }
        muiFillRoundRect(toggleRect, ui.dp(5.0f), togglePressed ? pal.selectedFill : pal.crtBg.withAlpha(222));
        muiStrokeRoundRect(toggleRect, ui.dp(5.0f), ui.dp(1.1f), pal.phosphorPrimary);
        muiDrawTextAligned(toggleLabel, toggleRect, ui.dp(compact ? 10.0f : 11.0f), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);

        if (gPartyStripCollapsed) {
            return;
        }

        float y = toggleRect.bottom() + gap;
        for (size_t i = 0; i < shownCount; i++) {
            Object* comp = companions[i];
            MuiRect row = { x, y, cardW, cardH };
            y += cardH + gap;

            bool selected = (gExpandedPartyMember == comp);
            bool pressed = false;
            if (ui.touchable("partystrip.member." + std::to_string(i), row, &pressed)) {
                _gsound_med_butt_press(-1, 0);
                gExpandedPartyMember = selected ? nullptr : comp;
            }

            muiFillRoundRect(row, ui.dp(5.0f), pressed ? pal.selectedFill : pal.crtBg.withAlpha(224));
            muiStrokeRoundRect(row, ui.dp(5.0f), ui.dp(1.1f), selected ? pal.focusBracket : pal.phosphorDim);

            MuiRect avatar = { row.x + ui.dp(3.0f), row.y + ui.dp(3.0f), row.h - ui.dp(6.0f), row.h - ui.dp(6.0f) };
            int aw = 0, ah = 0;
            SDL_Texture* tex = muiArtTexture(FrmId(comp->fid), 0, &aw, &ah, comp->rotation);
            if (tex != nullptr && aw > 0 && ah > 0) {
                muiDrawTexture(tex, muiFitRect(avatar, static_cast<float>(aw), static_cast<float>(ah)));
            }

            int hp = std::max(critterGetHitPoints(comp), 0);
            int maxHp = std::max(critterGetStat(comp, STAT_MAXIMUM_HIT_POINTS), 1);
            float hpRatio = std::clamp(static_cast<float>(hp) / static_cast<float>(maxHp), 0.0f, 1.0f);

            std::u32string cname = objectDisplayName(comp);
            std::u32string statusFlags;
            if (critterGetPoison(comp) > 0) statusFlags += ceText(1566, "P");
            if (critterGetRadiation(comp) > 0) statusFlags += ceText(1567, "R");
            if (objectGetInventoryWeight(comp) > critterGetStat(comp, STAT_CARRY_WEIGHT)) statusFlags += ceText(1568, "H");

            float textX = avatar.right() + ui.dp(4.0f);
            float textW = std::max(ui.dp(24.0f), row.right() - textX - ui.dp(5.0f));
            MuiRect nameRect = { textX, row.y + ui.dp(2.0f), textW, ui.dp(compact ? 14.0f : 17.0f) };
            std::u32string headerLine = statusFlags.empty() ? cname : (cname + U" [" + statusFlags + U"]");
            muiDrawTextAligned(headerLine, nameRect, muiFitTextSize(headerLine, nameRect.w, ui.dp(10.5f), ui.dp(8.0f)), statusFlags.empty() ? pal.phosphorBright : pal.warningAccent, MuiAlign::Start, MuiAlign::Center);

            MuiRect barBg = { textX, row.bottom() - ui.dp(10.0f), textW, ui.dp(6.5f) };
            muiFillRoundRect(barBg, ui.dp(2.0f), pal.crtShadow);
            MuiColor hpCol = hpRatio > 0.6f ? pal.phosphorPrimary : (hpRatio > 0.3f ? pal.warningAccent : pal.dangerBorder);
            if (hpRatio > 0.0f) {
                muiFillRoundRect({ barBg.x + 1.0f, barBg.y + 1.0f, std::max(2.0f, (barBg.w - 2.0f) * hpRatio), barBg.h - 2.0f }, ui.dp(1.5f), hpCol);
            }

            if (selected && !isInCombat()) {
                float qW = ui.dp(46.0f);
                float qGap = ui.dp(3.0f);
                const struct {
                    DeferredActionKind kind;
                    int labelId;
                    const char* fallback;
                } qBtns[3] = {
                    { DeferredActionKind::PartyTalk, 1549, "Talk" },
                    { DeferredActionKind::PartyBag, 1550, "Bag" },
                    { DeferredActionKind::PartyHeal, 1551, "Heal" },
                };
                for (int b = 0; b < 3; b++) {
                    MuiRect qb = { row.right() + ui.dp(4.0f) + b * (qW + qGap), row.y + ui.dp(4.0f), qW, row.h - ui.dp(8.0f) };
                    bool qp = false;
                    if (ui.touchable("partystrip.act." + std::to_string(i) + "." + std::to_string(b), qb, &qp)) {
                        gDeferredAction = { qBtns[b].kind, comp, nullptr, gDude };
                        gExpandedPartyMember = nullptr;
                    }
                    muiFillRoundRect(qb, ui.dp(4.0f), qp ? pal.selectedFill : pal.panelBg.withAlpha(238));
                    muiStrokeRoundRect(qb, ui.dp(4.0f), ui.dp(1.0f), pal.focusBracket);
                    std::u32string ql = ceText(qBtns[b].labelId, qBtns[b].fallback);
                    muiDrawTextAligned(ql, qb, muiFitTextSize(ql, qb.w - ui.dp(4.0f), ui.dp(10.5f), ui.dp(8.0f)), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
                }
            }
        }

        if (!isInCombat()) {
            MuiRect orderBtn = { x, y, cardW, ui.dp(22.0f) };
            bool op = false;
            if (ui.touchable("partystrip.all_order", orderBtn, &op)) {
                gDeferredAction = { DeferredActionKind::PartyToggleAllOrder, nullptr, nullptr, gDude };
            }
            std::u32string orderLabel = gPartyWaitOrderActive ? ceText(1553, "All Follow") : ceText(1552, "All Wait");
            muiFillRoundRect(orderBtn, ui.dp(4.0f), op ? pal.selectedFill : pal.crtBg.withAlpha(222));
            muiStrokeRoundRect(orderBtn, ui.dp(4.0f), ui.dp(1.0f), pal.phosphorDim);
            muiDrawTextAligned(orderLabel, orderBtn, ui.dp(10.0f), pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
        }
    }

    void drawHudMinimap(MuiContext& ui)
    {
        if (!settings.handheld.hud_minimap || gDude == nullptr || !tileIsValid(gDude->tile)) {
            return;
        }

        uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
        int curMap = static_cast<int>(mapGetCurrentMap());
        if (gMinimapLastMap != curMap || gMinimapLastElev != gElevation
            || gMinimapLastDudeTile != gDude->tile || static_cast<uint32_t>(now - gMinimapLastRefreshMs) >= 350u) {
            automapGetView(gElevation, &gMinimapView);
            gMinimapLastMap = curMap;
            gMinimapLastElev = gElevation;
            gMinimapLastDudeTile = gDude->tile;
            gMinimapLastRefreshMs = now;
        }
        if (gMinimapView.dudeX < 0 || gMinimapView.tiles.size() != static_cast<size_t>(HEX_GRID_WIDTH * HEX_GRID_HEIGHT)) {
            return;
        }

        const MuiThemePalette& pal = muiSkinPalette();
        MuiRect box{};
        if (!computeHudMinimapBox(ui, &box)) {
            return;
        }

        float closeS = ui.dp(18.0f);
        MuiRect closeRect = { box.right() - closeS - ui.dp(3.0f), box.y + ui.dp(3.0f), closeS, closeS };

        muiFillRoundRect(box, ui.dp(7.0f), pal.crtBg.withAlpha(212));
        muiStrokeRoundRect(box, ui.dp(7.0f), ui.dp(1.3f), pal.phosphorDim);

        MuiRect inner = box.inset(ui.dp(4.0f));
        muiPushClip(inner);

        constexpr int kRadarSpan = 26;
        float pxPerTile = inner.w / static_cast<float>(kRadarSpan * 2 + 1);
        int cxTile = gMinimapView.dudeX;
        int cyTile = gMinimapView.dudeY;
        float centerX = inner.centerX();
        float centerY = inner.centerY();

        // Subtle radar crosshair lines
        muiDrawLine(inner.x, centerY, inner.right(), centerY, 1.0f, pal.divider.withAlpha(130));
        muiDrawLine(centerX, inner.y, centerX, inner.bottom(), 1.0f, pal.divider.withAlpha(130));

        int minX = std::max(0, cxTile - kRadarSpan);
        int maxX = std::min(HEX_GRID_WIDTH - 1, cxTile + kRadarSpan);
        int minY = std::max(0, cyTile - kRadarSpan);
        int maxY = std::min(HEX_GRID_HEIGHT - 1, cyTile + kRadarSpan);
        float wallDot = std::max(1.4f, pxPerTile * 0.85f);

        for (int ty = minY; ty <= maxY; ty++) {
            for (int tx = minX; tx <= maxX; tx++) {
                unsigned char t = gMinimapView.tiles[ty * HEX_GRID_WIDTH + tx];
                if (t == MUI_MAP_TILE_EMPTY) {
                    continue;
                }
                float sx = centerX + (tx - cxTile) * pxPerTile;
                float sy = centerY + (ty - cyTile) * pxPerTile;
                if (t == MUI_MAP_TILE_WALL) {
                    muiFillRect({ sx - wallDot * 0.5f, sy - wallDot * 0.5f, wallDot, wallDot }, pal.phosphorPrimary.withAlpha(210));
                } else {
                    muiFillRect({ sx - wallDot * 0.35f, sy - wallDot * 0.35f, wallDot * 0.7f, wallDot * 0.7f }, pal.phosphorDim.withAlpha(155));
                }
            }
        }

        for (const auto& ex : gMinimapView.exits) {
            if (std::abs(ex.first - cxTile) <= kRadarSpan && std::abs(ex.second - cyTile) <= kRadarSpan) {
                muiFillCircle(centerX + (ex.first - cxTile) * pxPerTile, centerY + (ex.second - cyTile) * pxPerTile, ui.dp(2.3f), pal.warningAccent);
            }
        }

        if (settings.handheld.automap_rich_markers) {
            bool inCombat = isInCombat();
            bool dudeMovedFar = (gMinimapRichLastDudeTile < 0)
                || (tileDistanceBetween(gMinimapRichLastDudeTile, gDude->tile) >= 3);
            if (!gMinimapRichValid
                || gMinimapRichLastMap != curMap
                || gMinimapRichLastElev != gElevation
                || gMinimapRichLastCombat != inCombat
                || (dudeMovedFar && static_cast<uint32_t>(now - gMinimapRichLastRefreshMs) >= 250u)
                || static_cast<uint32_t>(now - gMinimapRichLastRefreshMs) >= 500u) {
                if (gMinimapRichMarkers.capacity() < 64) {
                    gMinimapRichMarkers.reserve(64);
                }
                explorationUxCollectRichMapMarkers(gElevation, true, true, true, &gMinimapRichMarkers);
                gMinimapRichLastMap = curMap;
                gMinimapRichLastElev = gElevation;
                gMinimapRichLastDudeTile = gDude->tile;
                gMinimapRichLastCombat = inCombat;
                gMinimapRichLastRefreshMs = now;
                gMinimapRichValid = true;
            }
            for (const RichMapMarker& m : gMinimapRichMarkers) {
                if (std::fabs(m.x - cxTile) <= kRadarSpan && std::fabs(m.y - cyTile) <= kRadarSpan) {
                    muiFillCircle(centerX + (m.x - cxTile) * pxPerTile, centerY + (m.y - cyTile) * pxPerTile, ui.dp(std::min(m.radiusDp, 2.6f)), m.color);
                }
            }
        }

        for (const HandheldMapPin& pin : handheldPinsGetAll()) {
            if (pin.mapId == curMap && pin.elevation == gElevation
                && std::fabs(pin.x - cxTile) <= kRadarSpan && std::fabs(pin.y - cyTile) <= kRadarSpan) {
                muiFillCircle(centerX + (pin.x - cxTile) * pxPerTile, centerY + (pin.y - cyTile) * pxPerTile, ui.dp(2.8f), muiRgb(0x4FC3F7));
            }
        }

        // Player pulsing center marker
        muiFillCircle(centerX, centerY, ui.dp(4.8f), muiRgb(0xFFFFFF, 65));
        muiFillCircle(centerX, centerY, ui.dp(2.6f), muiRgb(0xFF5A4A));

        muiPopClip();

        // Register close button BEFORE minimap body so close tap takes priority at top-right corner.
        bool closePressed = false;
        if (ui.touchable("minimap.close", closeRect, &closePressed)) {
            _gsound_med_butt_press(-1, 0);
            settings.handheld.hud_minimap = false;
            settingsSave();
            muiNotify(muiText(1759, "Minimap hidden (long-press Map button or use Control Center to restore)"), MuiNoticeKind::Log);
            return;
        }
        muiFillRoundRect(closeRect, ui.dp(3.0f), closePressed ? pal.dangerPressedFill : pal.crtBg.withAlpha(220));
        muiStrokeRoundRect(closeRect, ui.dp(3.0f), ui.dp(1.0f), pal.phosphorDim);
        muiDrawTextAligned(U"x", closeRect, ui.dp(10.0f), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);

        bool bodyPressed = false;
        if (ui.touchable("minimap.open_automap", box, &bodyPressed)) {
            _gsound_red_butt_press(-1, 0);
            gameCommandPost(GameCommandType::Automap);
        }
    }

    bool executeDeferredOverlayAction()
    {
        if (gDeferredAction.kind == DeferredActionKind::None) {
            return false;
        }
        DeferredOverlayAction act = gDeferredAction;
        gDeferredAction = DeferredOverlayAction {};

        if (gDude == nullptr) {
            return false;
        }

        switch (act.kind) {
        case DeferredActionKind::QuickLootSingle: {
            if (!objectExistsAtCurrentElevation(act.target) || !isQuickLootableTarget(act.target) || act.item == nullptr) {
                break;
            }
            int qty = itemGetQuantity(act.target, act.item);
            if (qty <= 0) {
                break;
            }
            int freeW = critterGetStat(gDude, STAT_CARRY_WEIGHT) - objectGetInventoryWeight(gDude);
            int unitW = itemGetWeight(act.item);
            int moveQty = unitW > 0 ? std::min(qty, std::max(0, freeW / unitW)) : qty;
            if (moveQty <= 0 || itemMove(act.target, gDude, act.item, moveQty) != 0) {
                soundPlayFile("iisxxxx1");
                explorationUxShowWorldFeedback(act.target, -1, WorldFeedbackKind::Blocked, 1499, "Overencumbered", false);
            } else {
                _gsound_red_butt_press(-1, 0);
                interfaceUpdateItems(false, INTERFACE_ITEM_ACTION_DEFAULT, INTERFACE_ITEM_ACTION_DEFAULT);
            }
            break;
        }
        case DeferredActionKind::QuickLootAll: {
            if (!objectExistsAtCurrentElevation(act.target) || !isQuickLootableTarget(act.target)) {
                break;
            }
            bool movedAny = false;
            bool overweight = false;
            Inventory* inv = &(act.target->data.inventory);
            for (int i = inv->length - 1; i >= 0; i = std::min(i - 1, inv->length - 1)) {
                if (i >= inv->length) {
                    continue;
                }
                Object* item = inv->items[i].item;
                int qty = inv->items[i].quantity;
                if (item == nullptr || qty <= 0 || itemIsHidden(item)) {
                    continue;
                }
                int freeW = critterGetStat(gDude, STAT_CARRY_WEIGHT) - objectGetInventoryWeight(gDude);
                int unitW = itemGetWeight(item);
                int moveQty = unitW > 0 ? std::min(qty, std::max(0, freeW / unitW)) : qty;
                if (moveQty <= 0) {
                    overweight = true;
                    continue;
                }
                if (itemMove(act.target, gDude, item, moveQty) == 0) {
                    movedAny = true;
                    if (moveQty < qty) {
                        overweight = true;
                    }
                } else {
                    overweight = true;
                }
            }
            if (movedAny) {
                _gsound_red_butt_press(-1, 0);
                interfaceUpdateItems(false, INTERFACE_ITEM_ACTION_DEFAULT, INTERFACE_ITEM_ACTION_DEFAULT);
            }
            if (overweight) {
                soundPlayFile("iisxxxx1");
                explorationUxShowWorldFeedback(act.target, -1, WorldFeedbackKind::Blocked, 1499, "Overencumbered", false);
            }
            break;
        }
        case DeferredActionKind::QuickReloadBothHands: {
            explorationUxTryQuickReloadBothHands();
            break;
        }
        case DeferredActionKind::LockpickSkill: {
            if (objectExistsAtCurrentElevation(act.target) && !isInCombat()) {
                Object* actor = (act.actor != nullptr && objectExistsAtCurrentElevation(act.actor) && !critterIsDead(act.actor))
                    ? act.actor
                    : gDude;
                actionUseSkill(actor, act.target, SKILL_LOCKPICK);
            }
            break;
        }
        case DeferredActionKind::LockUseItem: {
            if (objectExistsAtCurrentElevation(act.target) && !isInCombat()) {
                inventoryOpenUseItemOn(act.target);
            }
            break;
        }
        case DeferredActionKind::PartyTalk: {
            if (objectExistsAtCurrentElevation(act.target) && !isInCombat()) {
                actionTalk(gDude, act.target);
            }
            break;
        }
        case DeferredActionKind::PartyBag: {
            if (objectExistsAtCurrentElevation(act.target) && !isInCombat()) {
                actionUseSkill(gDude, act.target, SKILL_STEAL);
            }
            break;
        }
        case DeferredActionKind::PartyHeal: {
            if (!objectExistsAtCurrentElevation(act.target) || isInCombat()) {
                break;
            }
            Object* med = objectGetCarriedObjectByProtoId(gDude, ProtoId(ItemProtoTypeId::Stimpak));
            if (med == nullptr) {
                med = objectGetCarriedObjectByProtoId(gDude, ProtoId(ItemProtoTypeId::SuperStimpak));
            }
            if (med != nullptr) {
                _action_use_an_item_on_object(gDude, act.target, med);
            } else {
                touchHudInvokePartyOrder("SETTINGS|HealingOrderKey");
            }
            break;
        }
        case DeferredActionKind::PartyToggleAllOrder: {
            gPartyWaitOrderActive = !gPartyWaitOrderActive;
            const char* key = gPartyWaitOrderActive ? "SETTINGS|SpreadOrderKey" : "SETTINGS|RegroupOrderKey";
            if (!touchHudInvokePartyOrder(key)) {
                _gsound_med_butt_press(-1, 0);
            }
            break;
        }
        case DeferredActionKind::OpenQuestLog: {
            gAreaInfoOpen = false;
            PipboyUnavailable reason = pipboyUnavailableReason();
            if (reason != PipboyUnavailable::None) {
                pipboyShowUnavailable(reason);
            } else {
                soundPlayFile("ib1p1xx1");
                pipboyOpen(PIPBOY_OPEN_INTENT_QUESTS);
            }
            break;
        }
        default:
            break;
        }
        return true;
    }

    int gLastSeenMap = -1;
    int gLastSeenElevation = -1;

} // namespace

void explorationUxReset()
{
    gAdsorbedTarget = nullptr;
    gAreaInfoOpen = false;
    gAreaInfoCache = AreaInfoCache {};
    gWasInCombat = false;
    gReloadPromptActive = false;
    gReloadPromptStartMs = 0;
    gWorldFeedbacks.clear();
    gSearchPulseActive = false;
    gSearchPulseStartMs = 0;
    gLockAssistTarget = nullptr;
    gLockAssistActive = false;
    gLockAssistXTracking = false;
    gLockAssistStartMs = 0;
    gLockAssistMap = -1;
    gLockAssistElevation = 0;
    gPartyStripCollapsed = settings.handheld.party_strip_collapsed;
    gLastPartyStripCollapsedSetting = settings.handheld.party_strip_collapsed;
    gSyncedPartyStripSetting = true;
    gExpandedPartyMember = nullptr;
    gPartyWaitOrderActive = false;
    gActiveQuestToast = ActiveQuestToast {};
    gMinimapLastRefreshMs = 0;
    gMinimapLastMap = -1;
    gMinimapLastElev = -1;
    gMinimapLastDudeTile = -1;
    gMinimapRichMarkers.clear();
    gMinimapRichValid = false;
    gMinimapRichLastRefreshMs = 0;
    gMinimapRichLastMap = -1;
    gMinimapRichLastElev = -1;
    gMinimapRichLastDudeTile = -1;
    gMinimapRichLastCombat = false;
    gDeferredAction = DeferredOverlayAction {};
    gLastSeenMap = -1;
    gLastSeenElevation = -1;

    explorationUxCloseModals();
}

void explorationUxCloseModals()
{
    gDeferredAction = DeferredOverlayAction {};
    if (gDisambiguatorPushed) {
        gDisambiguatorScreen.chosenTarget = nullptr;
        gDisambiguatorScreen.finished = true;
        muiRemove(&gDisambiguatorScreen);
        gDisambiguatorPushed = false;
    } else if (!gDisambiguatorScreen.finished) {
        gDisambiguatorScreen.chosenTarget = nullptr;
        gDisambiguatorScreen.finished = true;
        muiRemove(&gDisambiguatorScreen);
    }
    if (gNearbyListPushed) {
        gNearbyListScreen.pendingPrimary = nullptr;
        gNearbyListScreen.pendingLook = nullptr;
        gNearbyListScreen.finished = true;
        muiRemove(&gNearbyListScreen);
        gNearbyListPushed = false;
    } else if (!gNearbyListScreen.finished) {
        gNearbyListScreen.pendingPrimary = nullptr;
        gNearbyListScreen.pendingLook = nullptr;
        gNearbyListScreen.finished = true;
        muiRemove(&gNearbyListScreen);
    }
}

void explorationUxUpdateFrame()
{
    if (gGameLoaded) {
        int curMap = static_cast<int>(mapGetCurrentMap());
        if (gLastSeenMap != curMap || gLastSeenElevation != gElevation) {
            gLastSeenMap = curMap;
            gLastSeenElevation = gElevation;
            gAdsorbedTarget = nullptr;
            gAreaInfoCache = AreaInfoCache {};
            gMinimapRichMarkers.clear();
            gMinimapRichValid = false;
            gLockAssistTarget = nullptr;
            gLockAssistActive = false;
            gLockAssistXTracking = false;
            gLockAssistStartMs = 0;
            gExpandedPartyMember = nullptr;
            gWorldFeedbacks.clear();
            explorationUxCloseModals();
        }
    }

    if (gDisambiguatorPushed && gDisambiguatorScreen.finished) {
        Object* chosen = gDisambiguatorScreen.chosenTarget;
        gDisambiguatorScreen.chosenTarget = nullptr;
        muiRemove(&gDisambiguatorScreen);
        gDisambiguatorPushed = false;
        if (chosen != nullptr && objectExistsAtCurrentElevation(chosen)) {
            if (!touchControlsApplyActiveTargetingOn(chosen)) {
                if (FrmId(chosen).objectType() == OBJ_TYPE_MISC && isExitGridProtoId(chosen)) {
                    playerMoveTo(chosen->tile, false);
                } else {
                    gAdsorbedTarget = chosen;
                    playerPrimaryAction(chosen);
                }
            }
        }
    }

    if (gNearbyListPushed && gNearbyListScreen.finished) {
        Object* primary = gNearbyListScreen.pendingPrimary;
        Object* look = gNearbyListScreen.pendingLook;
        gNearbyListScreen.pendingPrimary = nullptr;
        gNearbyListScreen.pendingLook = nullptr;
        muiRemove(&gNearbyListScreen);
        gNearbyListPushed = false;

        if (primary != nullptr && objectExistsAtCurrentElevation(primary)) {
            if (!touchControlsApplyActiveTargetingOn(primary)) {
                if (FrmId(primary).objectType() == OBJ_TYPE_MISC && isExitGridProtoId(primary)) {
                    playerMoveTo(primary->tile, false);
                } else {
                    gAdsorbedTarget = primary;
                    playerPrimaryAction(primary);
                }
            }
        } else if (look != nullptr && objectExistsAtCurrentElevation(look)) {
            gAdsorbedTarget = look;
            playerLook(look);
        }
    }

    bool combatNow = isInCombat();
    if (gWasInCombat && !combatNow) {
        explorationUxNotifyCombatEnded();
    }
    gWasInCombat = combatNow;

    explorationUxUpdateQuestToast();

    if (!gGameLoaded || gDude == nullptr || isoIsDisabled() || combatNow) {
        if (combatNow || !gGameLoaded) {
            gAdsorbedTarget = nullptr;
            gReloadPromptActive = false;
            gReloadPromptStartMs = 0;
            gLockAssistTarget = nullptr;
            gLockAssistActive = false;
            gLockAssistXTracking = false;
            gLockAssistStartMs = 0;
            gDeferredAction = DeferredOverlayAction {};
        }
        return;
    }

    bool ranDeferred = false;
    if (!muiHasModal() && !windowIsModalShown() && !gNearbyListPushed && !gDisambiguatorPushed && isExplorationOverlayModalAllowed()) {
        ranDeferred = executeDeferredOverlayAction();
    }
    bool canHandleExploreShortcut = !ranDeferred
        && !touchControlsIsTargetingMode(gameMouseGetMode())
        && !touchControlsGamepadHandledTargetingFrame()
        && !explorationUxIsLockAssistActive();

    uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
    if (gReloadPromptActive && static_cast<uint32_t>(now - gReloadPromptStartMs) >= kReloadPromptDurationMs) {
        gReloadPromptActive = false;
        gReloadPromptStartMs = 0;
    }

    if (canHandleExploreShortcut && !muiHasModal() && !windowIsModalShown() && gameMouseIsMapInputEnabled() && !gameUiIsDisabledByScript()) {
        if (gamepadIsActive() && gamepadJustPressed(GamepadButton::X)) {
            if (isQuickLootableTarget(gAdsorbedTarget)) {
                gDeferredAction = { DeferredActionKind::QuickLootAll, gAdsorbedTarget, nullptr, gDude };
                executeDeferredOverlayAction();
            } else if (gReloadPromptActive) {
                explorationUxTryQuickReloadBothHands();
            }
        }
    }

    if (gAdsorbedTarget != nullptr) {
        if (!objectExistsAtCurrentElevation(gAdsorbedTarget)
            || !isAdsorbableObject(gAdsorbedTarget)
            || tileDistanceBetween(gDude->tile, gAdsorbedTarget->tile) > kAdsorbKeepMaxTiles) {
            gAdsorbedTarget = nullptr;
        }
    }

    if (gAdsorbedTarget == nullptr) {
        gAdsorbedTarget = findBestAdsorbedTarget(kAdsorbDefaultMaxTiles);
    }
}

void explorationUxUpdateQuestToast()
{
    if (!gGameLoaded || gDude == nullptr || isoIsDisabled()) {
        return;
    }
    if ((GameMode::getCurrentGameMode() & (GameMode::kWorldmap | GameMode::kDialog | GameMode::kEditor | GameMode::kOptions | GameMode::kPreferences | GameMode::kSaveGame | GameMode::kLoadGame | GameMode::kPipboy)) != 0) {
        return;
    }
    if (muiHasModal() || windowIsModalShown()) {
        return;
    }
    advanceQuestToastBanner(static_cast<uint32_t>(SDL_GetTicks()));
}

void explorationUxClearQuestToast()
{
    gActiveQuestToast = ActiveQuestToast {};
}

void explorationUxDrawOverlay(MuiContext& ui)
{
    if (!gGameLoaded || gDude == nullptr || isoIsDisabled()) {
        return;
    }
    if ((GameMode::getCurrentGameMode() & (GameMode::kWorldmap | GameMode::kDialog | GameMode::kEditor | GameMode::kOptions | GameMode::kPreferences | GameMode::kSaveGame | GameMode::kLoadGame)) != 0) {
        return;
    }

    if (!muiHasModal() && !windowIsModalShown()) {
        drawSearchPulse(ui);
        if (!isInCombat()) {
            drawNonOverlappingItemLabels(ui);
            Object* target = explorationUxGetAdsorbedTarget();
            if (target != nullptr) {
                drawAdsorbedHint(ui, target);
            }
        }
        drawWorldFeedbackBubbles(ui);
    }
}

void explorationUxDrawHudInteractive(MuiContext& ui)
{
    if (!gGameLoaded || gDude == nullptr || isoIsDisabled()) {
        return;
    }
    if ((GameMode::getCurrentGameMode() & (GameMode::kWorldmap | GameMode::kDialog | GameMode::kEditor | GameMode::kOptions | GameMode::kPreferences | GameMode::kSaveGame | GameMode::kLoadGame)) != 0) {
        return;
    }

    if (!muiHasModal() && !windowIsModalShown()) {
        drawQuestToastBanner(ui);
        if (!isInCombat()) {
            if (!gDisambiguatorPushed) {
                bool drewCentralCard = drawLockAssistBar(ui);
                if (!drewCentralCard) {
                    drewCentralCard = drawQuickLootCard(ui);
                }
                if (!drewCentralCard) {
                    drawQuickReloadPrompt(ui);
                }
            }
            drawHudMinimap(ui);
            drawAreaInfoCard(ui);
        } else {
            drawHudMinimap(ui);
        }
        drawPartyPortraitStrip(ui);
    }
}

Object* explorationUxGetAdsorbedTarget()
{
    if (!gGameLoaded || gDude == nullptr || isInCombat() || isoIsDisabled()) {
        return nullptr;
    }
    if (gAdsorbedTarget != nullptr) {
        if (!objectExistsAtCurrentElevation(gAdsorbedTarget)
            || !isAdsorbableObject(gAdsorbedTarget)
            || tileDistanceBetween(gDude->tile, gAdsorbedTarget->tile) > kAdsorbKeepMaxTiles) {
            gAdsorbedTarget = nullptr;
        }
    }
    if (gAdsorbedTarget == nullptr) {
        gAdsorbedTarget = findBestAdsorbedTarget(kAdsorbDefaultMaxTiles);
    }
    return gAdsorbedTarget;
}

void explorationUxCycleAdsorbedTarget(int dir)
{
    if (!gGameLoaded || gDude == nullptr || isInCombat() || isoIsDisabled()) {
        return;
    }

    struct Candidate {
        Object* obj;
        int sx;
        int dist;
    };

    std::vector<Candidate> list;
    for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
        if (!isAdsorbableObject(obj)) {
            continue;
        }
        int dist = tileDistanceBetween(gDude->tile, obj->tile);
        if (dist > kAdsorbKeepMaxTiles) {
            continue;
        }
        int wx = 0, wy = 0, sx = 0, sy = 0;
        if (tileToScreenXY(obj->tile, &wx, &wy) == 0) {
            worldViewWorldToScreen(wx, wy, &sx, &sy);
        }
        list.push_back({ obj, sx, dist });
    }

    if (list.empty()) {
        gAdsorbedTarget = nullptr;
        return;
    }

    std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) {
        if (a.sx != b.sx) {
            return a.sx < b.sx;
        }
        return a.dist < b.dist;
    });

    int currentIndex = -1;
    for (int i = 0; i < static_cast<int>(list.size()); i++) {
        if (list[i].obj == gAdsorbedTarget) {
            currentIndex = i;
            break;
        }
    }

    int count = static_cast<int>(list.size());
    int step = dir >= 0 ? 1 : -1;
    int nextIndex = currentIndex == -1 ? (step > 0 ? 0 : count - 1) : (currentIndex + step + count) % count;
    gAdsorbedTarget = list[nextIndex].obj;
    _gsound_med_butt_press(-1, 0);
}

void explorationUxOpenNearbyList()
{
    if (!isExplorationOverlayModalAllowed() || muiHasModal() || windowIsModalShown()) {
        return;
    }
    gDeferredAction = DeferredOverlayAction {};
    gNearbyListScreen.open();
    if (!gNearbyListPushed) {
        muiPush(&gNearbyListScreen);
        gNearbyListPushed = true;
    }
    _gsound_red_butt_press(-1, 0);
}

void explorationUxToggleAreaInfo()
{
    if (!gGameLoaded || isoIsDisabled()) {
        return;
    }
    gAreaInfoOpen = !gAreaInfoOpen;
    if (gAreaInfoOpen) {
        gAreaInfoCache.valid = false;
    }
    _gsound_med_butt_press(-1, 0);
}

void explorationUxNotifyCombatEnded()
{
    if (!settings.handheld.auto_reload_prompt || !gGameLoaded || gDude == nullptr || isInCombat()) {
        return;
    }

    Object* leftItem = critterGetItem1(gDude);
    Object* rightItem = critterGetItem2(gDude);
    if (handNeedsReload(leftItem) || handNeedsReload(rightItem)) {
        gReloadPromptActive = true;
        gReloadPromptStartMs = static_cast<uint32_t>(SDL_GetTicks());
    }
}

bool explorationUxIsReloadPromptActive()
{
    if (!gReloadPromptActive) {
        return false;
    }
    uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
    return static_cast<uint32_t>(now - gReloadPromptStartMs) < kReloadPromptDurationMs;
}

bool explorationUxTryQuickReloadBothHands()
{
    if (!gGameLoaded || gDude == nullptr || isInCombat()) {
        return false;
    }

    bool reloaded = false;
    Object* lastReloadedWeapon = nullptr;
    for (Object* weapon : { critterGetItem1(gDude), critterGetItem2(gDude) }) {
        if (!handNeedsReload(weapon)) {
            continue;
        }
        for (int guard = 0; guard < 20; guard++) {
            if (!handNeedsReload(weapon)) {
                break;
            }
            if (weaponAttemptReload(gDude, weapon) == -1) {
                break;
            }
            reloaded = true;
            lastReloadedWeapon = weapon;
        }
    }

    if (!reloaded) {
        return false;
    }

    gReloadPromptActive = false;
    gReloadPromptStartMs = 0;
    interfaceUpdateItems(false, INTERFACE_ITEM_ACTION_DEFAULT, INTERFACE_ITEM_ACTION_DEFAULT);
    if (lastReloadedWeapon != nullptr) {
        const char* sfx = sfxBuildWeaponName(WeaponSoundEffect::Ready, lastReloadedWeapon, HIT_MODE_RIGHT_WEAPON_PRIMARY, nullptr);
        if (sfx != nullptr && sfx[0] != '\0') {
            soundPlayFile(sfx);
        }
    }
    muiNotify(muiText(1397, "Weapons Reloaded"), MuiNoticeKind::Log);
    return true;
}

bool explorationUxQuestMarksCity(int area, const std::string& cityName)
{
    if (!gGameLoaded) {
        return false;
    }

    std::string areaName;
    if (cityIsValid(area)) {
        MessageListItem item;
        item.num = 1500 + area;
        if (messageListGetItem(&gMapMessageList, &item) && item.text != nullptr) {
            areaName = item.text;
        }
    }

    std::vector<PipboyQuestLocation> locations = pipboyGetQuests();
    for (const PipboyQuestLocation& loc : locations) {
        if (loc.activeCount <= 0 || loc.name == nullptr) {
            continue;
        }
        if (!cityName.empty() && compat_stricmp(loc.name, cityName.c_str()) == 0) {
            return true;
        }
        if (!areaName.empty() && compat_stricmp(loc.name, areaName.c_str()) == 0) {
            return true;
        }
    }
    return false;
}

bool explorationUxObjectHasVisibleLoot(const Object* object)
{
    if (object == nullptr) {
        return false;
    }
    const Inventory& inv = object->data.inventory;
    for (int i = 0; i < inv.length; i++) {
        const InventoryItem& entry = inv.items[i];
        if (entry.item != nullptr && entry.quantity > 0 && !itemIsHidden(entry.item)) {
            return true;
        }
    }
    return false;
}

bool explorationUxHasNearbyAreaLootFor(Object* target)
{
    if (target == nullptr || gDude == nullptr || isInCombat() || !settings.handheld.area_loot || objectIsPartyMember(target)) {
        return false;
    }
    if (FrmId(target).objectType() == OBJ_TYPE_ITEM && (objectIsLocked(target) || target->sid != -1)) {
        return false;
    }
    if (!tileIsValid(target->tile)) {
        return false;
    }

    for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
        if (obj == gDude || obj == target || (obj->flags & OBJECT_HIDDEN) != 0 || !tileIsValid(obj->tile)) {
            continue;
        }
        // Dude stands within 1 hex of [target] when LootScreen opens, so check radius + 1 from [target].
        if (tileDistanceBetween(target->tile, obj->tile) > kAreaLootRadiusTiles + 1) {
            continue;
        }
        ObjectType objType = FrmId(obj).objectType();
        if (objType == OBJ_TYPE_CRITTER) {
            if (!critterIsDead(obj) || critterFlagCheck(obj, CRITTER_NO_STEAL) || objectIsPartyMember(obj)) {
                continue;
            }
            if (explorationUxObjectHasVisibleLoot(obj)) {
                return true;
            }
        } else if (objType == OBJ_TYPE_ITEM) {
            if (obj->sid != -1 || itemGetType(obj) == ITEM_TYPE_CONTAINER) {
                continue;
            }
            if (_proto_action_can_pickup(ProtoId(obj)) != 0 && !explosiveIsActiveExplosive(ProtoId(obj))) {
                return true;
            }
        }
    }
    return false;
}

void explorationUxShowWorldFeedback(Object* target, int tile, WorldFeedbackKind kind, int msgId, const char* fallback, bool playSound)
{
    if (!gGameLoaded || isoIsDisabled()) {
        return;
    }

    uint32_t now = static_cast<uint32_t>(SDL_GetTicks());
    pruneExpiredWorldFeedbacks(now);

    std::u32string text = ceText(msgId, fallback);
    if (text.empty()) {
        return;
    }

    Rect worldRect = { 0, 0, 0, 0 };
    bool hasWorldRect = false;
    if (target != nullptr) {
        objectGetRect(target, &worldRect);
        hasWorldRect = true;
    } else if (tileIsValid(tile)) {
        int wx = 0, wy = 0;
        if (tileToScreenXY(tile, &wx, &wy) == 0) {
            worldRect = { wx, wy - 8, wx + 32, wy + 12 };
            hasWorldRect = true;
        }
    }
    if (!hasWorldRect) {
        return;
    }

    int currentMap = static_cast<int>(mapGetCurrentMap());
    for (WorldFeedbackEntry& existing : gWorldFeedbacks) {
        bool sameTarget = (target != nullptr && existing.target == target)
            || (target == nullptr && existing.target == nullptr && tile != -1 && existing.tile == tile);
        if (sameTarget) {
            existing.kind = kind;
            existing.text = text;
            existing.worldRect = worldRect;
            existing.hasWorldRect = true;
            existing.map = currentMap;
            existing.elevation = gElevation;
            existing.startMs = now;
            if (playSound) {
                _gsound_med_butt_press(-1, 0);
            }
            return;
        }
    }

    if (gWorldFeedbacks.size() >= kMaxWorldFeedbacks) {
        gWorldFeedbacks.erase(gWorldFeedbacks.begin());
    }

    WorldFeedbackEntry entry;
    entry.target = target;
    entry.tile = tile;
    entry.map = currentMap;
    entry.elevation = gElevation;
    entry.worldRect = worldRect;
    entry.hasWorldRect = hasWorldRect;
    entry.kind = kind;
    entry.text = text;
    entry.startMs = now;
    gWorldFeedbacks.push_back(std::move(entry));

    if (playSound) {
        _gsound_med_butt_press(-1, 0);
    }
}

bool explorationUxHasActiveWorldFeedback()
{
    if (gSearchPulseActive || settings.handheld.hud_minimap || settings.handheld.party_portrait_strip) {
        return true;
    }
    if (gWorldFeedbacks.empty()) {
        return false;
    }
    pruneExpiredWorldFeedbacks(static_cast<uint32_t>(SDL_GetTicks()));
    return !gWorldFeedbacks.empty();
}

void explorationUxTriggerSearchPulse()
{
    if (!gGameLoaded || gDude == nullptr || isoIsDisabled() || !settings.handheld.active_search_pulse) {
        return;
    }
    gSearchPulseActive = true;
    gSearchPulseStartMs = static_cast<uint32_t>(SDL_GetTicks());
    touchHudSetHighlight(true);
    _gsound_med_butt_press(-1, 0);
    gamepadRumble(0.20f, 0.35f, 75);
}

bool explorationUxTryDisambiguateTap(int screenX, int screenY)
{
    if (!settings.handheld.tap_disambiguator || !isExplorationOverlayModalAllowed() || muiHasModal() || windowIsModalShown()) {
        return false;
    }

    int outW = 0, outH = 0;
    float scale = 1.0f;
    if (gSdlRenderer != nullptr && SDL_GetRendererOutputSize(gSdlRenderer, &outW, &outH) == 0 && screenGetWidth() > 0) {
        scale = std::max(1.0f, static_cast<float>(outW) / static_cast<float>(screenGetWidth()));
    }
    // Convert dp slop into game logical screen coordinates (sr / screenX / screenY are logical pixels).
    float slopPx = std::clamp((10.0f * hudGetPixelsPerDp()) / scale, 4.0f, 14.0f);
    struct HitCand {
        NearbyEntry entry;
        float centerDistSq;
    };
    std::vector<HitCand> hits;

    int mouseMode = gameMouseGetMode();
    bool targeting = touchControlsIsTargetingMode(mouseMode);
    std::u32string targetingVerb = activeTargetingVerb(mouseMode);

    for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
        if (targeting) {
            if (!touchControlsIsSkillTargetable(obj, mouseMode)) {
                continue;
            }
        } else {
            if (!isExplorableObject(obj, true)) {
                continue;
            }
            ObjectType type = FrmId(obj).objectType();
            if (type == OBJ_TYPE_CRITTER && critterIsDead(obj) && critterFlagCheck(obj, CRITTER_NO_STEAL)) {
                continue;
            }
            if (type == OBJ_TYPE_ITEM && itemGetType(obj) != ITEM_TYPE_CONTAINER && !_proto_action_can_pickup(ProtoId(obj))) {
                continue;
            }
        }

        Rect worldRect;
        objectGetRect(obj, &worldRect);
        Rect sr;
        worldViewWorldToScreen(worldRect.left, worldRect.top, &sr.left, &sr.top);
        worldViewWorldToScreen(worldRect.right, worldRect.bottom, &sr.right, &sr.bottom);

        if (screenX < sr.left - slopPx || screenX > sr.right + slopPx || screenY < sr.top - slopPx || screenY > sr.bottom + slopPx) {
            continue;
        }

        std::u32string name = objectDisplayName(obj);
        if (name.empty()) {
            continue;
        }

        std::u32string tag = describeNearbyObjectTag(obj);
        std::u32string verb = (targeting && !targetingVerb.empty()) ? targetingVerb : primaryVerbForObject(obj);

        float cx = (sr.left + sr.right) * 0.5f;
        float cy = (sr.top + sr.bottom) * 0.5f;
        float dx = screenX - cx;
        float dy = screenY - cy;
        hits.push_back({ { obj, name, verb, tag, tileDistanceBetween(gDude->tile, obj->tile) }, dx * dx + dy * dy });
    }

    if (hits.size() < 2) {
        return false;
    }

    std::sort(hits.begin(), hits.end(), [](const HitCand& a, const HitCand& b) {
        return a.centerDistSq < b.centerDistSq;
    });

    // Deduplicate adjacent exit-grid tiles pointing to the same destination map/elevation.
    std::vector<std::pair<int, int>> seenExitDestinations;
    std::vector<NearbyEntry> entries;
    entries.reserve(std::min<size_t>(hits.size(), 6));
    for (HitCand& h : hits) {
        Object* obj = h.entry.object;
        if (obj != nullptr && FrmId(obj).objectType() == OBJ_TYPE_MISC && isExitGridProtoId(obj)) {
            std::pair<int, int> destKey = { static_cast<int>(obj->data.misc.map), obj->data.misc.elevation };
            if (std::find(seenExitDestinations.begin(), seenExitDestinations.end(), destKey) != seenExitDestinations.end()) {
                continue;
            }
            seenExitDestinations.push_back(destKey);
        }
        entries.push_back(std::move(h.entry));
        if (entries.size() >= 6) {
            break;
        }
    }

    if (entries.size() < 2) {
        return false;
    }

    gDeferredAction = DeferredOverlayAction {};
    gDisambiguatorScreen.open(entries, screenX * scale, screenY * scale);
    if (!gDisambiguatorPushed) {
        muiPush(&gDisambiguatorScreen);
        gDisambiguatorPushed = true;
    }
    _gsound_med_butt_press(-1, 0);
    return true;
}

void explorationUxShowLockAssist(Object* target)
{
    if (!settings.handheld.lock_trap_assist || target == nullptr || !gGameLoaded || isInCombat()) {
        return;
    }
    gLockAssistTarget = target;
    gLockAssistActive = true;
    gLockAssistXTracking = false;
    gLockAssistStartMs = static_cast<uint32_t>(SDL_GetTicks());
    gLockAssistMap = static_cast<int>(mapGetCurrentMap());
    gLockAssistElevation = gElevation;
}

bool explorationUxIsLockAssistActive()
{
    return isLockAssistStateValid();
}

bool explorationUxTryTriggerLockAssist()
{
    if (!gamepadIsActive()
        || muiHasModal()
        || windowIsModalShown()
        || !gameMouseIsMapInputEnabled()
        || gameUiIsDisabledByScript()
        || !isLockAssistStateValid()) {
        gLockAssistXTracking = false;
        return false;
    }

    if (gamepadJustPressed(GamepadButton::X)) {
        gLockAssistXTracking = true;
        return true;
    }

    if (gLockAssistXTracking && gamepadPressed(GamepadButton::X)) {
        if (gamepadHeldMs(GamepadButton::X) >= kLockAssistLongPressMs) {
            gDeferredAction = { DeferredActionKind::LockUseItem, gLockAssistTarget, nullptr, gDude };
            gLockAssistXTracking = false;
            gLockAssistActive = false;
            gLockAssistStartMs = 0;
            _gsound_med_butt_press(-1, 0);
        }
        return true;
    }

    if (gLockAssistXTracking && gamepadJustReleased(GamepadButton::X)) {
        Object* bestActor = findBestLockpickActor();
        gDeferredAction = { DeferredActionKind::LockpickSkill, gLockAssistTarget, nullptr, bestActor };
        gLockAssistXTracking = false;
        gLockAssistActive = false;
        gLockAssistStartMs = 0;
        _gsound_med_butt_press(-1, 0);
        return true;
    }

    gLockAssistXTracking = false;
    return false;
}

std::vector<int> explorationUxGetPinnedWheelPids()
{
    std::vector<int> pids;
    const char* p = settings.handheld.wheel_pinned_pids.c_str();
    while (*p != '\0' && pids.size() < 4) {
        while (*p == ' ' || *p == ',') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        char* endPtr = nullptr;
        long val = std::strtol(p, &endPtr, 10);
        if (endPtr == p) {
            break;
        }
        if (val > 0 && std::find(pids.begin(), pids.end(), static_cast<int>(val)) == pids.end()) {
            pids.push_back(static_cast<int>(val));
        }
        p = endPtr;
    }
    return pids;
}

bool explorationUxIsPidPinnedToWheel(int pid)
{
    if (pid <= 0) {
        return false;
    }
    std::vector<int> pids = explorationUxGetPinnedWheelPids();
    return std::find(pids.begin(), pids.end(), pid) != pids.end();
}

bool explorationUxTogglePinPidToWheel(int pid)
{
    if (pid <= 0) {
        return false;
    }
    std::vector<int> pids = explorationUxGetPinnedWheelPids();
    auto it = std::find(pids.begin(), pids.end(), pid);
    bool nowPinned = false;
    if (it != pids.end()) {
        pids.erase(it);
        nowPinned = false;
    } else {
        if (pids.size() >= 4) {
            pids.erase(pids.begin());
        }
        pids.push_back(pid);
        nowPinned = true;
    }

    std::string serialized;
    for (size_t i = 0; i < pids.size(); i++) {
        if (i > 0) {
            serialized.push_back(',');
        }
        serialized += std::to_string(pids[i]);
    }
    settings.handheld.wheel_pinned_pids = serialized;
    settingsSave();
    return nowPinned;
}

void explorationUxExecutePinnedWheelPid(int pid)
{
    if (pid <= 0 || gDude == nullptr || !gGameLoaded || critterIsDead(gDude)) {
        return;
    }
    bool inCombat = isInCombat();
    if (inCombat && (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0) {
        return;
    }
    Object* item = objectGetCarriedObjectByProtoId(gDude, ProtoId(pid));
    if (item == nullptr) {
        return;
    }

    int apCost = inCombat ? inventoryGetInvenApCost() : 0;
    ItemType type = itemGetType(item);
    if (type == ITEM_TYPE_DRUG) {
        if (inCombat) {
            if (gDude->data.critter.combat.ap < apCost) {
                explorationUxShowWorldFeedback(gDude, -1, WorldFeedbackKind::Blocked, 1497, "Not enough AP");
                return;
            }
            if (_action_use_an_item_on_object(gDude, gDude, item) != -1) {
                combatTacticsInvalidateMoveUndo();
                gDude->data.critter.combat.ap = std::max(0, gDude->data.critter.combat.ap - apCost);
                interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
            }
        } else {
            _action_use_an_item_on_object(gDude, gDude, item);
        }
        return;
    }

    if (type == ITEM_TYPE_ARMOR) {
        Object* oldArmor = critterGetArmor(gDude);
        if (oldArmor == item) {
            return;
        }
        if (inCombat && gDude->data.critter.combat.ap < apCost) {
            explorationUxShowWorldFeedback(gDude, -1, WorldFeedbackKind::Blocked, 1497, "Not enough AP");
            return;
        }

        int equipRc = inventoryEquip(gDude, item, HAND_LEFT);
        Object* curArmor = critterGetArmor(gDude);
        if (curArmor == oldArmor) {
            return;
        }

        adjustCritterStatsOnArmorChange(gDude, oldArmor, curArmor);
        if (equipRc != 0 && !isoIsDisabled()) {
            CritterFrameId baseFrameId = critterGetStat(gDude, STAT_GENDER) == GENDER_FEMALE
                ? armorGetFemaleFrameId(curArmor)
                : armorGetMaleFrameId(curArmor);
            if (baseFrameId == CritterFrameId::Invalid) {
                baseFrameId = CritterFrameId::First;
            }
            const CritterFrmId frmId(baseFrameId, ANIM_STAND, FrmId(gDude).weaponAnimation(), gDude->rotation + 1);
            Rect rect;
            objectSetFrmId(gDude, frmId, &rect);
            tileWindowRefreshRect(&rect, gElevation);
        }
        interfaceRenderArmorClass(false);

        if (inCombat) {
            combatTacticsInvalidateMoveUndo();
            gDude->data.critter.combat.ap = std::max(0, gDude->data.critter.combat.ap - apCost);
            interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
        }
        interfaceUpdateItems(false, INTERFACE_ITEM_ACTION_DEFAULT, INTERFACE_ITEM_ACTION_DEFAULT);
        return;
    }

    Hand hand = static_cast<Hand>(interfaceGetCurrentHand());
    Hand otherHand = (hand == HAND_RIGHT) ? HAND_LEFT : HAND_RIGHT;
    Object* prevHandItem = (hand == HAND_RIGHT) ? critterGetItem2(gDude) : critterGetItem1(gDude);
    if (prevHandItem == item) {
        if (type != ITEM_TYPE_WEAPON && _proto_action_can_use_on(ProtoId(item))) {
            gameMouseSetMode(GAME_MOUSE_MODE_USE_CROSSHAIR);
        }
        return;
    }

    if (inCombat && gDude->data.critter.combat.ap < apCost) {
        explorationUxShowWorldFeedback(gDude, -1, WorldFeedbackKind::Blocked, 1497, "Not enough AP");
        return;
    }

    Object* otherHandItem = (otherHand == HAND_RIGHT) ? critterGetItem2(gDude) : critterGetItem1(gDude);
    bool unequippedOther = false;
    if (otherHandItem == item) {
        if (inventoryUnequipFunc(gDude, otherHand, false) != 0) {
            return;
        }
        unequippedOther = true;
    }

    int equipRc = inventoryEquip(gDude, item, hand);
    Object* curHandItem = (hand == HAND_RIGHT) ? critterGetItem2(gDude) : critterGetItem1(gDude);
    if (equipRc != 0 && curHandItem != item) {
        if (unequippedOther) {
            inventoryEquipFunc(gDude, item, otherHand, false);
        }
        return;
    }

    if (inCombat) {
        combatTacticsInvalidateMoveUndo();
        gDude->data.critter.combat.ap = std::max(0, gDude->data.critter.combat.ap - apCost);
        interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
    }

    interfaceUpdateItems(false, INTERFACE_ITEM_ACTION_DEFAULT, INTERFACE_ITEM_ACTION_DEFAULT);
    if (type != ITEM_TYPE_WEAPON && _proto_action_can_use_on(ProtoId(item))) {
        gameMouseSetMode(GAME_MOUSE_MODE_USE_CROSSHAIR);
    }
}

void explorationUxCollectRichMapMarkers(
    int elevation,
    bool includeLoot,
    bool includeInteract,
    bool includeNpcs,
    std::vector<RichMapMarker>* outMarkers)
{
    if (outMarkers == nullptr) {
        return;
    }
    outMarkers->clear();
    if (!gGameLoaded || gDude == nullptr) {
        return;
    }

    for (Object* obj = objectFindFirstAtElevation(static_cast<MapElevation>(elevation)); obj != nullptr; obj = objectFindNextAtElevation()) {
        if (obj == gDude || !tileIsValid(obj->tile) || (obj->flags & OBJECT_HIDDEN) != 0) {
            continue;
        }

        int mx = HEX_GRID_WIDTH - 1 - (obj->tile % HEX_GRID_WIDTH);
        int my = obj->tile / HEX_GRID_WIDTH;
        ObjectType type = FrmId(obj).objectType();
        bool seenOrNear = (obj->flags & OBJECT_SEEN) != 0 || tileDistanceBetween(gDude->tile, obj->tile) <= 18;

        if (type == OBJ_TYPE_CRITTER) {
            if (critterIsDead(obj)) {
                if (includeLoot && seenOrNear && !critterFlagCheck(obj, CRITTER_NO_STEAL) && explorationUxObjectHasVisibleLoot(obj)) {
                    outMarkers->push_back({ static_cast<float>(mx), static_cast<float>(my), muiRgb(0xFFD54F), 2.5f, RichMarkerCategory::Loot });
                }
            } else if (includeNpcs && seenOrNear) {
                bool party = objectIsPartyMember(obj);
                bool hostile = !party && isInCombat() && combatTacticsIsEnemy(obj);
                MuiColor col = party ? muiRgb(0x4ADE80) : (hostile ? muiRgb(0xFF3B30) : muiRgb(0x38BDF8));
                outMarkers->push_back({ static_cast<float>(mx), static_cast<float>(my), col, party ? 3.2f : 2.8f, hostile ? RichMarkerCategory::Hostile : RichMarkerCategory::Npc });
            }
        } else if (type == OBJ_TYPE_ITEM && includeLoot && seenOrNear) {
            if (itemGetType(obj) == ITEM_TYPE_CONTAINER) {
                if (objectIsLocked(obj) || explorationUxObjectHasVisibleLoot(obj)) {
                    outMarkers->push_back({ static_cast<float>(mx), static_cast<float>(my), objectIsLocked(obj) ? muiRgb(0xFF8A65) : muiRgb(0xFFD54F), 2.5f, RichMarkerCategory::Loot });
                }
            } else if (_proto_action_can_pickup(ProtoId(obj)) != 0) {
                outMarkers->push_back({ static_cast<float>(mx), static_cast<float>(my), muiRgb(0xFFE082), 2.2f, RichMarkerCategory::Loot });
            }
        } else if (type == OBJ_TYPE_SCENERY && includeInteract && seenOrNear) {
            if (_obj_action_can_use(obj)) {
                outMarkers->push_back({ static_cast<float>(mx), static_cast<float>(my), muiRgb(0x2DD4BF), 2.3f, RichMarkerCategory::Interact });
            }
        }
    }
}

namespace {

    std::vector<HandheldMapPin> gPins;
    bool gPinsLoaded = false;

    std::string pinsFilePath()
    {
        const char* internalDir = nullptr;
#ifdef __ANDROID__
        internalDir = SDL_AndroidGetInternalStoragePath();
#endif
        return explorationUxResolvePinsPath(gGameConfigFilePath, internalDir);
    }

    void savePinsToIni()
    {
        std::string path = pinsFilePath();
        std::string tempPath = path + ".tmp";
        FILE* f = compat_fopen(tempPath.c_str(), "wt");
        if (f == nullptr) {
            return;
        }
        fprintf(f, "[pins]\n");
        fprintf(f, "count=%d\n", static_cast<int>(gPins.size()));
        for (size_t i = 0; i < gPins.size(); i++) {
            const HandheldMapPin& p = gPins[i];
            std::string cleanNote = p.note;
            for (char& ch : cleanNote) {
                if (ch == '\r' || ch == '\n') {
                    ch = ' ';
                }
            }
            fprintf(f, "pin%zu=%d,%d,%.2f,%.2f,%d,%s\n",
                i, p.mapId, p.elevation, p.x, p.y, static_cast<int>(p.type), cleanNote.c_str());
        }
        if (fclose(f) != 0) {
            compat_remove(tempPath.c_str());
            return;
        }
        if (compat_rename(tempPath.c_str(), path.c_str()) != 0) {
            compat_remove(tempPath.c_str());
        }
    }

    void loadPinsFromIni()
    {
        gPinsLoaded = true;
        gPins.clear();
        std::string path = pinsFilePath();
        FILE* f = compat_fopen(path.c_str(), "rt");
        if (f == nullptr) {
            return;
        }
        char line[512];
        while (compat_fgets(line, sizeof(line), f) != nullptr) {
            if (strncmp(line, "pin", 3) != 0) {
                continue;
            }
            const char* eq = strchr(line, '=');
            if (eq == nullptr) {
                continue;
            }
            int mapId = -1;
            int elev = 0;
            float x = 0.0f;
            float y = 0.0f;
            int typeVal = 2;
            char noteBuf[256] = {};
            int matched = sscanf(eq + 1, "%d,%d,%f,%f,%d,%255[^\r\n]", &mapId, &elev, &x, &y, &typeVal, noteBuf);
            if (matched >= 5) {
                HandheldMapPin pin;
                pin.mapId = mapId;
                pin.elevation = elev;
                pin.x = x;
                pin.y = y;
                pin.type = static_cast<HandheldPinType>(std::clamp(typeVal, 0, 2));
                if (matched >= 6) {
                    pin.note = noteBuf;
                }
                gPins.push_back(pin);
            }
        }
        fclose(f);
    }

} // namespace

const std::vector<HandheldMapPin>& handheldPinsGetAll()
{
    if (!gPinsLoaded) {
        loadPinsFromIni();
    }
    return gPins;
}

void handheldPinsAdd(const HandheldMapPin& pin)
{
    if (!gPinsLoaded) {
        loadPinsFromIni();
    }
    gPins.push_back(pin);
    savePinsToIni();
}

bool handheldPinsRemoveNearest(int mapId, int elevation, float x, float y, float maxDist)
{
    if (!gPinsLoaded) {
        loadPinsFromIni();
    }
    int bestIdx = -1;
    float bestDist = maxDist;
    for (int i = 0; i < static_cast<int>(gPins.size()); i++) {
        const HandheldMapPin& p = gPins[i];
        if (p.mapId != mapId || p.elevation != elevation) {
            continue;
        }
        float d = std::hypot(p.x - x, p.y - y);
        if (d <= bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    if (bestIdx == -1) {
        return false;
    }
    gPins.erase(gPins.begin() + bestIdx);
    savePinsToIni();
    return true;
}

bool explorationUxIsItemLocked(const Object* item)
{
    if (!settings.handheld.item_lock_junk || item == nullptr) {
        return false;
    }
    int rawPid = item->pid & 0xFFFFFF;
    return rawPid > 0 && handheldCsvContainsPid(settings.handheld.locked_item_pids, rawPid);
}

bool explorationUxIsItemJunk(const Object* item)
{
    if (!settings.handheld.item_lock_junk || item == nullptr) {
        return false;
    }
    int rawPid = item->pid & 0xFFFFFF;
    if (rawPid <= 0 || ProtoId(item) == ItemProtoTypeId::Money) {
        return false;
    }
    return handheldCsvContainsPid(settings.handheld.junk_item_pids, rawPid);
}

bool explorationUxToggleItemLock(const Object* item)
{
    if (item == nullptr) {
        return false;
    }
    int rawPid = item->pid & 0xFFFFFF;
    bool nowLocked = handheldToggleItemLockLists(rawPid, &settings.handheld.locked_item_pids, &settings.handheld.junk_item_pids);
    settingsSave();
    return nowLocked;
}

JunkToggleResult explorationUxToggleItemJunk(const Object* item)
{
    if (item == nullptr) {
        return JunkToggleResult::RejectedMoney;
    }
    int rawPid = item->pid & 0xFFFFFF;
    int capsPid = static_cast<int>(ItemProtoTypeId::Money) & 0xFFFFFF;
    JunkToggleResult res = handheldToggleItemJunkLists(rawPid, capsPid, &settings.handheld.locked_item_pids, &settings.handheld.junk_item_pids);
    if (res != JunkToggleResult::RejectedMoney) {
        settingsSave();
    }
    return res;
}

HandheldLoadoutSlot explorationUxGetLoadoutSlot(int slotIndex)
{
    HandheldLoadoutSlot slots[3];
    handheldParseLoadoutPresets(settings.handheld.loadout_presets, slots);
    int idx = std::clamp(slotIndex, 0, 2);
    return slots[idx];
}

void explorationUxSaveLoadoutSlot(int slotIndex, const Object* armor, const Object* leftHand, const Object* rightHand)
{
    HandheldLoadoutSlot slots[3];
    handheldParseLoadoutPresets(settings.handheld.loadout_presets, slots);
    int idx = std::clamp(slotIndex, 0, 2);
    slots[idx].armorPid = armor != nullptr ? (armor->pid & 0xFFFFFF) : 0;
    slots[idx].leftPid = leftHand != nullptr ? (leftHand->pid & 0xFFFFFF) : 0;
    slots[idx].rightPid = rightHand != nullptr ? (rightHand->pid & 0xFFFFFF) : 0;
    settings.handheld.loadout_presets = handheldSerializeLoadoutPresets(slots);
    settings.handheld.active_loadout = idx;
    settingsSave();
}

void explorationUxApplyLoadoutNow(int slotIndex)
{
    if (!settings.handheld.loadout_presets_enabled || !gGameLoaded || gDude == nullptr || critterIsDead(gDude)) {
        return;
    }

    HandheldLoadoutSlot slots[3];
    handheldParseLoadoutPresets(settings.handheld.loadout_presets, slots);

    int targetIdx = slotIndex;
    if (targetIdx < 0 || targetIdx > 2) {
        int cur = std::clamp(settings.handheld.active_loadout, 0, 2);
        targetIdx = -1;
        for (int step = 1; step <= 3; step++) {
            int cand = (cur + step) % 3;
            if (!slots[cand].isEmpty()) {
                targetIdx = cand;
                break;
            }
        }
        if (targetIdx == -1) {
            // No preset configured yet: save current gear into slot 0.
            explorationUxSaveLoadoutSlot(0, critterGetArmor(gDude), critterGetItem1(gDude), critterGetItem2(gDude));
            muiNotify(muiText(1602, "Preset empty (saved current gear)"), MuiNoticeKind::Log);
            _gsound_med_butt_press(-1, 0);
            return;
        }
    }

    const HandheldLoadoutSlot& slot = slots[targetIdx];
    const int kPresetNameIds[3] = { 1596, 1597, 1598 };
    const char* kPresetNameFallbacks[3] = { "Combat", "Speech", "Tech" };

    if (slot.isEmpty()) {
        explorationUxSaveLoadoutSlot(targetIdx, critterGetArmor(gDude), critterGetItem1(gDude), critterGetItem2(gDude));
        muiNotify(muiText(1602, "Preset empty (saved current gear)"), MuiNoticeKind::Log);
        _gsound_med_butt_press(-1, 0);
        return;
    }

    bool inCombat = isInCombat();
    if (inCombat && (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0) {
        return;
    }

    auto findCarriedByRawPid = [](int rawPid, bool requireArmor, const Object* excludeObj) -> Object* {
        if (rawPid <= 0) {
            return nullptr;
        }
        Inventory* inv = &(gDude->data.inventory);
        for (int i = 0; i < inv->length; i++) {
            Object* cand = inv->items[i].item;
            if (cand == nullptr || inv->items[i].quantity <= 0) {
                continue;
            }
            if (cand == excludeObj && inv->items[i].quantity <= 1) {
                continue;
            }
            if ((cand->pid & 0xFFFFFF) != rawPid) {
                continue;
            }
            bool isArmor = itemGetType(cand) == ITEM_TYPE_ARMOR;
            if (requireArmor != isArmor) {
                continue;
            }
            return cand;
        }
        return nullptr;
    };

    auto countCarriedByRawPid = [](int rawPid, bool requireArmor) -> int {
        if (rawPid <= 0) {
            return 0;
        }
        int total = 0;
        Inventory* inv = &(gDude->data.inventory);
        for (int i = 0; i < inv->length; i++) {
            Object* cand = inv->items[i].item;
            if (cand == nullptr || inv->items[i].quantity <= 0 || (cand->pid & 0xFFFFFF) != rawPid) {
                continue;
            }
            bool isArmor = itemGetType(cand) == ITEM_TYPE_ARMOR;
            if (requireArmor != isArmor) {
                continue;
            }
            total += inv->items[i].quantity;
        }
        return total;
    };

    Object* oldArmor = critterGetArmor(gDude);
    int curArmorPid = oldArmor != nullptr ? (oldArmor->pid & 0xFFFFFF) : 0;
    Object* origLeft = critterGetItem1(gDude);
    int curLeftPid = origLeft != nullptr ? (origLeft->pid & 0xFFFFFF) : 0;
    Object* origRight = critterGetItem2(gDude);
    int curRightPid = origRight != nullptr ? (origRight->pid & 0xFFFFFF) : 0;

    int sameHandPidCount = (slot.leftPid > 0 && slot.leftPid == slot.rightPid)
        ? countCarriedByRawPid(slot.leftPid, false)
        : 0;
    bool armorTargetAvail = (slot.armorPid <= 0) || (curArmorPid == slot.armorPid) || (countCarriedByRawPid(slot.armorPid, true) >= 1);
    bool leftTargetAvail = (slot.leftPid <= 0)
        || (curLeftPid == slot.leftPid)
        || (slot.leftPid == slot.rightPid
                ? sameHandPidCount >= (curRightPid == slot.rightPid ? 2 : 1)
                : countCarriedByRawPid(slot.leftPid, false) >= 1);
    bool rightTargetAvail = (slot.rightPid <= 0)
        || (curRightPid == slot.rightPid)
        || (slot.rightPid == slot.leftPid
                ? sameHandPidCount >= ((curLeftPid == slot.leftPid || leftTargetAvail) ? 2 : 1)
                : countCarriedByRawPid(slot.rightPid, false) >= 1);

    bool changeArmor = armorTargetAvail && (curArmorPid != slot.armorPid);
    bool changeLeft = leftTargetAvail && (curLeftPid != slot.leftPid);
    bool changeRight = rightTargetAvail && (curRightPid != slot.rightPid);
    if (changeLeft && !changeRight && slot.leftPid > 0 && curRightPid == slot.leftPid && countCarriedByRawPid(slot.leftPid, false) < 2) {
        changeLeft = false;
    }
    if (changeRight && !changeLeft && slot.rightPid > 0 && curLeftPid == slot.rightPid && countCarriedByRawPid(slot.rightPid, false) < 2) {
        changeRight = false;
    }

    if (!changeArmor && !changeLeft && !changeRight) {
        settings.handheld.active_loadout = targetIdx;
        settingsSave();
        return;
    }

    int apCost = inCombat ? inventoryGetInvenApCost() : 0;
    if (inCombat && gDude->data.critter.combat.ap < apCost) {
        explorationUxShowWorldFeedback(gDude, -1, WorldFeedbackKind::Blocked, 1497, "Not enough AP");
        return;
    }

    bool changedAny = false;

    // 1. Armor slot
    if (changeArmor) {
        if (slot.armorPid <= 0) {
            if (oldArmor != nullptr && inventoryUnwieldSlot(gDude, InvenSlot::Armor) == 0) {
                changedAny = true;
            }
        } else {
            Object* newArmor = findCarriedByRawPid(slot.armorPid, true, oldArmor);
            if (newArmor != nullptr) {
                int equipRc = inventoryEquipFunc(gDude, newArmor, HAND_LEFT, true);
                Object* curArmor = critterGetArmor(gDude);
                if (curArmor != oldArmor) {
                    adjustCritterStatsOnArmorChange(gDude, oldArmor, curArmor);
                    if (equipRc != 0 && curArmor != nullptr && !isoIsDisabled()) {
                        CritterFrameId baseFrameId = critterGetStat(gDude, STAT_GENDER) == GENDER_FEMALE
                            ? armorGetFemaleFrameId(curArmor)
                            : armorGetMaleFrameId(curArmor);
                        if (baseFrameId == CritterFrameId::Invalid) {
                            baseFrameId = CritterFrameId::First;
                        }
                        const CritterFrmId frmId(baseFrameId, ANIM_STAND, FrmId(gDude).weaponAnimation(), gDude->rotation + 1);
                        Rect rect;
                        objectSetFrmId(gDude, frmId, &rect);
                        tileWindowRefreshRect(&rect, gElevation);
                    }
                    interfaceRenderArmorClass(false);
                    changedAny = true;
                }
            }
        }
    }

    // 2. Unequip mismatched hands first so left<->right swaps and dual identical weapons succeed.
    if (changeLeft && origLeft != nullptr) {
        if (inventoryUnequipFunc(gDude, HAND_LEFT, false) == 0) {
            changedAny = true;
        }
    }
    if (changeRight && origRight != nullptr) {
        if (inventoryUnequipFunc(gDude, HAND_RIGHT, false) == 0) {
            changedAny = true;
        }
    }

    if (changeLeft && slot.leftPid > 0) {
        Object* newLeft = findCarriedByRawPid(slot.leftPid, false, critterGetItem2(gDude));
        if (newLeft != nullptr && inventoryEquipFunc(gDude, newLeft, HAND_LEFT, false) == 0) {
            changedAny = true;
        }
    }

    if (changeRight && slot.rightPid > 0) {
        Object* newRight = findCarriedByRawPid(slot.rightPid, false, critterGetItem1(gDude));
        if (newRight != nullptr && inventoryEquipFunc(gDude, newRight, HAND_RIGHT, false) == 0) {
            changedAny = true;
        }
    }

    if (!changedAny) {
        return;
    }

    if (inCombat) {
        combatTacticsInvalidateMoveUndo();
        gDude->data.critter.combat.ap = std::max(0, gDude->data.critter.combat.ap - apCost);
        interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
    }

    settings.handheld.active_loadout = targetIdx;
    settingsSave();

    interfaceUpdateItems(false, INTERFACE_ITEM_ACTION_DEFAULT, INTERFACE_ITEM_ACTION_DEFAULT);
    _gsound_med_butt_press(-1, 0);

    char msg[192];
    snprintf(msg, sizeof(msg), muiText(1601, "Equipped [%s] preset"), muiText(kPresetNameIds[targetIdx], kPresetNameFallbacks[targetIdx]));
    muiNotify(msg, MuiNoticeKind::Log);
}

} // namespace fallout
