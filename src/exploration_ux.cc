#include "exploration_ux.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <SDL.h>

#include "combat.h"
#include "critter.h"
#include "exploration_ux_policy.h"
#include "game.h"
#include "game_config.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "interface.h"
#include "inventory.h"
#include "item.h"
#include "light.h"
#include "map.h"
#include "message.h"
#include "mui_draw.h"
#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"
#include "object.h"
#include "party_member.h"
#include "pipboy.h"
#include "platform_compat.h"
#include "player_commands.h"
#include "proto.h"
#include "proto_types.h"
#include "settings.h"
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
    constexpr unsigned int kReloadPromptDurationMs = 5000;

    Object* gAdsorbedTarget = nullptr;
    bool gAreaInfoOpen = false;
    bool gWasInCombat = false;
    unsigned int gReloadPromptExpireMs = 0;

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

    std::u32string primaryVerbForObject(Object* obj)
    {
        if (obj == nullptr) {
            return std::u32string();
        }
        switch (FrmId(obj).objectType()) {
        case OBJ_TYPE_CRITTER:
            if (critterIsDead(obj)) {
                return ceText(1312, "Pick Up / Open");
            }
            if (_obj_action_can_talk_to(obj)) {
                return ceText(1311, "Talk");
            }
            return ceText(1310, "Look");
        case OBJ_TYPE_ITEM:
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
            if (!isExplorableObject(obj, false)) {
                continue;
            }
            int dist = tileDistanceBetween(gDude->tile, obj->tile);
            if (dist > maxTiles) {
                continue;
            }
            // Slight priority boost for non-party NPCs, containers, items, and usable doors.
            int penalty = 0;
            if (FrmId(obj).objectType() == OBJ_TYPE_CRITTER && objectIsPartyMember(obj)) {
                penalty = 4;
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
                    label = muiDecodeUtf8("世界大地图");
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

    class NearbyListScreen : public MuiScreen {
    public:
        NearbyListScreen()
        {
            modal = true;
        }

        void open();
        void build(MuiContext& ui) override;
        void back() override { finished = true; }
        void key(int keyCode) override;

        Object* pendingPrimary = nullptr;
        Object* pendingLook = nullptr;

    private:
        std::vector<NearbyEntry> entries;
        int selected = 0;

        void refreshEntries();
        void triggerSelected(bool lookOnly);
    };

    NearbyListScreen gNearbyListScreen;
    bool gNearbyListPushed = false;

    void NearbyListScreen::refreshEntries()
    {
        entries.clear();
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return;
        }

        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (!isExplorableObject(obj, true)) {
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

            std::u32string tag;
            switch (FrmId(obj).objectType()) {
            case OBJ_TYPE_CRITTER:
                tag = critterIsDead(obj) ? ceText(1481, "[CORPSE]") : ceText(1482, "[NPC]");
                break;
            case OBJ_TYPE_ITEM:
                tag = itemGetType(obj) == ITEM_TYPE_CONTAINER ? ceText(1483, "[BOX]") : ceText(1484, "[ITEM]");
                break;
            case OBJ_TYPE_SCENERY:
                tag = ceText(1485, "[OBJ]");
                break;
            case OBJ_TYPE_MISC:
                tag = ceText(1486, "[EXIT]");
                break;
            default:
                break;
            }

            entries.push_back({ obj, name, primaryVerbForObject(obj), tag, dist });
        }

        std::sort(entries.begin(), entries.end(), [](const NearbyEntry& a, const NearbyEntry& b) {
            if (a.distance != b.distance) {
                return a.distance < b.distance;
            }
            return a.name < b.name;
        });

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
    }

    void NearbyListScreen::key(int keyCode)
    {
        if (keyCode == 27) { // KEY_ESCAPE
            back();
        }
    }

    void NearbyListScreen::build(MuiContext& ui)
    {
        // Keep entries fresh & remove vanished objects safely.
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](const NearbyEntry& e) {
            return !objectExistsAtCurrentElevation(e.object);
        }),
            entries.end());
        if (selected >= static_cast<int>(entries.size())) {
            selected = std::max(0, static_cast<int>(entries.size()) - 1);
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

        std::u32string title = ceText(1398, "Nearby Objects");
        if (settings.handheld.industrial_skin) {
            ui.region(card);
            muiSkinDrawMetalPanel(card, ui.pixelsPerDp, true, true, title);
        } else {
            ui.panel(card);
        }

        float pad = ui.dp(12.0f);
        float headerH = settings.handheld.industrial_skin ? ui.dp(32.0f) : ui.dp(36.0f);
        if (!settings.handheld.industrial_skin) {
            muiDrawTextAligned(title, { card.x + pad, card.y + ui.dp(6.0f), card.w - pad * 2.0f, headerH }, ui.dp(16.0f), muiTheme().accent, MuiAlign::Start, MuiAlign::Center);
        }

        float footerH = ui.dp(38.0f);
        MuiRect listArea = { card.x + pad, card.y + headerH + ui.dp(6.0f), card.w - pad * 2.0f, card.bottom() - (card.y + headerH + ui.dp(6.0f)) - footerH - ui.dp(14.0f) };
        if (settings.handheld.industrial_skin) {
            muiSkinDrawCrtPanel(listArea, ui.pixelsPerDp, true);
        } else {
            muiFillRoundRect(listArea, ui.dp(6.0f), kSkinCrtBg);
            muiStrokeRoundRect(listArea, ui.dp(6.0f), ui.dp(1.0f), muiTheme().panelBorder);
        }

        MuiRect inner = listArea.inset(ui.dp(6.0f));
        if (entries.empty()) {
            muiDrawTextAligned(ceText(1401, "Nothing nearby."), inner, ui.dp(14.0f), kSkinCrtGreenDim, MuiAlign::Center, MuiAlign::Center);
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
                }

                bool active = (i == selected) || focused || pressed;
                if (active) {
                    muiFillRoundRect(rowRect, ui.dp(4.0f), pressed ? muiRgb(0x284D2B) : muiRgb(0x163219));
                    muiStrokeRoundRect(rowRect, ui.dp(4.0f), ui.dp(1.0f), focused ? kSkinFocusGold : kSkinCrtGreen);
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
                muiDrawTextAligned(leftLabel, leftRect, leftSize, active ? kSkinCrtGreenBright : kSkinCrtGreen, MuiAlign::Start, MuiAlign::Center);
                muiDrawTextAligned(rightLabel, { rowRect.x, rowRect.y, rowRect.w - textPad, rowRect.h }, rightSize, active ? kSkinAmber : kSkinCrtGreenDim, MuiAlign::End, MuiAlign::Center);

                if (focused) {
                    ui.drawFocusBrackets(rowRect);
                }
            }
            muiPopClip();

            if (muiFocusPollUiButton(MuiFocusAction::X)) {
                _gsound_med_butt_press(-1, 0);
                triggerSelected(true);
            }
        }

        // Footer buttons: Primary Confirm, Look, Close.
        float btnGap = ui.dp(8.0f);
        float btnW = (card.w - pad * 2.0f - btnGap * 2.0f) / 3.0f;
        float btnY = card.bottom() - footerH - ui.dp(8.0f);
        if (ui.button("nearby.confirm", { card.x + pad, btnY, btnW, footerH }, gamepadHintLabel(GamepadHintButton::A) + U" " + ceText(1327, "Confirm"), MuiButtonStyle::Primary)) {
            _gsound_red_butt_press(-1, 0);
            triggerSelected(false);
        }
        if (ui.button("nearby.look", { card.x + pad + btnW + btnGap, btnY, btnW, footerH }, gamepadHintLabel(GamepadHintButton::X) + U" " + ceText(1310, "Look"), MuiButtonStyle::Normal)) {
            _gsound_med_butt_press(-1, 0);
            triggerSelected(true);
        }
        if (ui.button("nearby.close", { card.x + pad + (btnW + btnGap) * 2.0f, btnY, btnW, footerH }, gamepadHintLabel(GamepadHintButton::B) + U" " + ceText(1326, "Back"), MuiButtonStyle::Normal)) {
            _gsound_red_butt_press(-1, 0);
            back();
        }
    }

    // MARK: Overlay drawing helpers

    void drawAdsorbedHint(MuiContext& ui, Object* target)
    {
        if (target == nullptr) {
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
        MuiRect pill = { bx, by, w, h };
        muiFillRoundRect(pill, ui.dp(4.0f), kSkinCrtBg.withAlpha(225));
        muiStrokeRoundRect(pill, ui.dp(4.0f), ui.dp(1.2f), kSkinFocusGold);
        muiDrawTextAligned(label, pill, fontSize, kSkinAmber, MuiAlign::Center, MuiAlign::Center);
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
            if (FrmId(obj).objectType() != OBJ_TYPE_ITEM) {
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

            float w = std::min(muiTextWidth(name, fontSize) + padX * 2.0f, safe.w * 0.45f);
            float cx = objRect.centerX();
            float x = std::clamp(cx - w * 0.5f, safe.x, std::max(safe.x, safe.right() - w));
            float y = std::clamp(objRect.y - pillH - ui.dp(4.0f), safe.y, std::max(safe.y, safe.bottom() - pillH));

            labels.push_back({ { x, y, w, pillH }, name, obj == gAdsorbedTarget });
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

        for (const LabelCandidate& cand : labels) {
            MuiColor bg = kSkinCrtBg.withAlpha(222);
            MuiColor border = cand.isAdsorbed ? kSkinFocusGold : kSkinCrtGreenDim.withAlpha(210);
            MuiColor textCol = cand.isAdsorbed ? kSkinAmber : kSkinCrtGreenBright;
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
        float w = std::min(ui.dp(290.0f), safe.w * 0.48f);
        float pad = ui.dp(10.0f);
        float titleSize = ui.dp(13.5f);
        float bodySize = ui.dp(11.5f);
        float lineH = muiLineHeight(bodySize);

        std::u32string place = muiPlaceText(mapGetCurrentMap(), gElevation);
        if (place.empty()) {
            place = ceText(1328, "Area Info");
        }

        std::vector<ExitEntry> exits = collectMapExits();
        std::vector<std::u32string> quests = collectLocalActiveQuests();

        std::vector<std::pair<std::u32string, MuiColor>> lines;
        lines.push_back({ ceText(1328, "Area Info") + U": " + place, kSkinAmber });

        lines.push_back({ U"— " + ceText(1399, "Exits") + U" —", kSkinCrtGreen });
        if (exits.empty()) {
            lines.push_back({ U"· --", kSkinCrtGreenDim });
        } else {
            for (const ExitEntry& ex : exits) {
                std::u32string line = U"· " + ex.label;
                if (!ex.direction.empty()) {
                    line += U" [" + ex.direction + U"]";
                }
                lines.push_back({ line, kSkinCrtGreenBright });
            }
        }

        lines.push_back({ U"— " + ceText(1400, "Active Quests Here") + U" —", kSkinAmber });
        if (quests.empty()) {
            lines.push_back({ ceText(1401, "No active quests in this area"), kSkinCrtGreenDim });
        } else {
            for (const std::u32string& q : quests) {
                for (const std::u32string& wrapped : muiWrapText(U"• " + q, w - pad * 2.0f, bodySize)) {
                    lines.push_back({ wrapped, kSkinCrtGreenBright });
                }
            }
        }

        float contentH = pad * 2.0f + muiLineHeight(titleSize) + ui.dp(4.0f) + (lines.size() - 1) * (lineH + ui.dp(2.0f));
        float maxH = safe.h * 0.72f;
        float h = std::min(contentH, maxH);
        MuiRect card = { safe.right() - w, safe.y + ui.dp(54.0f), w, h };

        if (settings.handheld.industrial_skin) {
            muiSkinDrawCrtPanel(card, ui.pixelsPerDp, true);
            muiStrokeRoundRect(card, ui.dp(3.0f), ui.dp(1.2f), kSkinCrtGreenDim);
        } else {
            muiFillRoundRect(card, ui.dp(6.0f), kSkinCrtBg.withAlpha(225));
            muiStrokeRoundRect(card, ui.dp(6.0f), ui.dp(1.0f), kSkinCrtGreenDim);
        }

        muiPushClip(card.inset(ui.dp(3.0f)));
        float y = card.y + pad;
        for (size_t i = 0; i < lines.size(); i++) {
            float sz = i == 0 ? titleSize : bodySize;
            float lh = muiLineHeight(sz);
            if (y + lh > card.bottom() - ui.dp(4.0f)) {
                break;
            }
            float fit = muiFitTextSize(lines[i].first, w - pad * 2.0f, sz, ui.dp(9.5f));
            muiDrawTextShadowed(lines[i].first, card.x + pad, y, fit, lines[i].second);
            y += lh + ui.dp(2.0f);
        }
        muiPopClip();
    }

    void drawQuickReloadPrompt(MuiContext& ui)
    {
        unsigned int now = SDL_GetTicks();
        if (gReloadPromptExpireMs == 0 || now >= gReloadPromptExpireMs) {
            gReloadPromptExpireMs = 0;
            return;
        }
        if (isInCombat() || muiHasModal()) {
            return;
        }

        float remainingRatio = static_cast<float>(gReloadPromptExpireMs - now) / static_cast<float>(kReloadPromptDurationMs);
        remainingRatio = std::clamp(remainingRatio, 0.0f, 1.0f);

        std::u32string label = gamepadHintLabel(GamepadHintButton::X) + U" " + ceText(1396, "Reload Both Hands");
        float fontSize = ui.dp(13.0f);
        float w = std::max(ui.dp(210.0f), muiTextWidth(label, fontSize) + ui.dp(28.0f));
        float h = ui.dp(36.0f);
        MuiRect safe = ui.safeRect();
        MuiRect bar = { safe.centerX() - w * 0.5f, safe.bottom() - h - ui.dp(28.0f), w, h };

        bool pressed = false;
        if (ui.touchable("exploration.quick_reload", bar, &pressed)) {
            explorationUxTryQuickReloadBothHands();
            return;
        }

        if (settings.handheld.industrial_skin) {
            muiSkinDrawIndustrialButton(bar, ui.pixelsPerDp, label, fontSize, MuiButtonStyle::AccentBorder, pressed, false);
        } else {
            muiFillRoundRect(bar, ui.dp(6.0f), pressed ? muiRgb(0x204024) : kSkinCrtBg.withAlpha(235));
            muiStrokeRoundRect(bar, ui.dp(6.0f), ui.dp(1.2f), kSkinCrtGreen);
            muiDrawTextAligned(label, bar, fontSize, kSkinCrtGreenBright, MuiAlign::Center, MuiAlign::Center);
        }

        // Countdown progress stripe along the bottom edge.
        MuiRect prog = { bar.x + ui.dp(4.0f), bar.bottom() - ui.dp(4.0f), (bar.w - ui.dp(8.0f)) * remainingRatio, ui.dp(2.5f) };
        muiFillRect(prog, kSkinAmber);
    }

} // namespace

void explorationUxUpdateFrame()
{
    if (gNearbyListPushed && gNearbyListScreen.finished) {
        Object* primary = gNearbyListScreen.pendingPrimary;
        Object* look = gNearbyListScreen.pendingLook;
        gNearbyListScreen.pendingPrimary = nullptr;
        gNearbyListScreen.pendingLook = nullptr;
        muiRemove(&gNearbyListScreen);
        gNearbyListPushed = false;

        if (primary != nullptr && objectExistsAtCurrentElevation(primary)) {
            if (FrmId(primary).objectType() == OBJ_TYPE_MISC && isExitGridProtoId(primary)) {
                playerMoveTo(primary->tile, false);
            } else {
                gAdsorbedTarget = primary;
                playerPrimaryAction(primary);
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

    if (!gGameLoaded || gDude == nullptr || isoIsDisabled() || combatNow) {
        if (combatNow) {
            gAdsorbedTarget = nullptr;
            gReloadPromptExpireMs = 0;
        }
        return;
    }

    unsigned int now = SDL_GetTicks();
    if (gReloadPromptExpireMs != 0) {
        if (now >= gReloadPromptExpireMs) {
            gReloadPromptExpireMs = 0;
        } else if (!muiHasModal() && !windowIsModalShown() && gameMouseIsMapInputEnabled() && !gameUiIsDisabledByScript()) {
            if (gamepadIsActive() && gamepadJustPressed(GamepadButton::X)) {
                explorationUxTryQuickReloadBothHands();
            }
        }
    }

    if (gAdsorbedTarget != nullptr) {
        if (!objectExistsAtCurrentElevation(gAdsorbedTarget)
            || !isExplorableObject(gAdsorbedTarget, false)
            || tileDistanceBetween(gDude->tile, gAdsorbedTarget->tile) > kAdsorbKeepMaxTiles) {
            gAdsorbedTarget = nullptr;
        }
    }

    if (gAdsorbedTarget == nullptr) {
        gAdsorbedTarget = findBestAdsorbedTarget(kAdsorbDefaultMaxTiles);
    }
}

void explorationUxDrawOverlay(MuiContext& ui)
{
    if (!gGameLoaded || gDude == nullptr || isoIsDisabled()) {
        return;
    }
    if ((GameMode::getCurrentGameMode() & (GameMode::kWorldmap | GameMode::kDialog | GameMode::kEditor | GameMode::kOptions | GameMode::kPreferences | GameMode::kSaveGame | GameMode::kLoadGame)) != 0) {
        return;
    }

    if (!isInCombat() && !muiHasModal() && !windowIsModalShown()) {
        drawNonOverlappingItemLabels(ui);
        Object* target = explorationUxGetAdsorbedTarget();
        if (target != nullptr) {
            drawAdsorbedHint(ui, target);
        }
        drawAreaInfoCard(ui);
        drawQuickReloadPrompt(ui);
    }
}

Object* explorationUxGetAdsorbedTarget()
{
    if (!gGameLoaded || gDude == nullptr || isInCombat() || isoIsDisabled()) {
        return nullptr;
    }
    if (gAdsorbedTarget != nullptr) {
        if (!objectExistsAtCurrentElevation(gAdsorbedTarget)
            || !isExplorableObject(gAdsorbedTarget, false)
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
        if (!isExplorableObject(obj, false)) {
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
    if (!gGameLoaded || gDude == nullptr || isoIsDisabled()) {
        return;
    }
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
        gReloadPromptExpireMs = SDL_GetTicks() + kReloadPromptDurationMs;
    }
}

bool explorationUxIsReloadPromptActive()
{
    return gReloadPromptExpireMs != 0 && SDL_GetTicks() < gReloadPromptExpireMs;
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

    gReloadPromptExpireMs = 0;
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
        compat_rename(tempPath.c_str(), path.c_str());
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

} // namespace fallout
