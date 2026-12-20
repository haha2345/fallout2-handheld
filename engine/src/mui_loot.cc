#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "animation.h"
#include "combat.h"
#include "critter.h"
#include "game.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "inventory.h"
#include "item.h"
#include "kb.h"
#include "mui_icons.h"
#include "object.h"
#include "party_member.h"
#include "proto.h"
#include "proto_instance.h"
#include "proto_types.h"
#include "settings.h"
#include "stat.h"
#include "tile.h"

namespace fallout {

namespace {

    // Texts in `game\ce.msg`.
    constexpr int kTextTakeAll = 158;
    constexpr int kTextGiveAll = 159;
    constexpr int kTextAreaLoot = 1393;
    constexpr int kTextCurrentContainer = 1394;

    constexpr int kAreaLootMaxTileRadius = 4;

    const MuiColor kBackground = muiRgb(0x07100A);
    const MuiColor kListBackground = muiRgb(0x0B120D);

    enum Side {
        SIDE_LEFT,
        SIDE_RIGHT,
        SIDE_COUNT,
    };

    const char* const kListIds[SIDE_COUNT] = {
        "loot.left",
        "loot.right",
    };

    // Drag payload: side and index in its list.
    constexpr int kPayloadSideStride = 100000;

    std::u32string number(int value)
    {
        return muiDecodeUtf8(std::to_string(value).c_str());
    }

    struct AreaLootEntry {
        Object* item = nullptr;
        int quantity = 0;
        // Source container/corpse, or nullptr for a loose item on the ground.
        Object* source = nullptr;
    };

    struct PendingAreaLootAction {
        bool takeAll = false;
        std::vector<AreaLootEntry> entries;
    };

    std::vector<PendingAreaLootAction> gPendingAreaLootActions;

    bool objectExistsAtElevation(Object* target, MapElevation elevation)
    {
        if (target == nullptr) {
            return false;
        }
        for (Object* obj = objectFindFirstAtElevation(elevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (obj == target) {
                return true;
            }
        }
        return false;
    }

    void queueAreaMove(const AreaLootEntry& entry)
    {
        PendingAreaLootAction action;
        action.takeAll = false;
        action.entries.push_back(entry);
        gPendingAreaLootActions.push_back(std::move(action));
    }

    void queueAreaTakeAll(const std::vector<AreaLootEntry>& entries)
    {
        if (entries.empty()) {
            return;
        }
        PendingAreaLootAction action;
        action.takeAll = true;
        action.entries = entries;
        gPendingAreaLootActions.push_back(std::move(action));
    }

    bool hasClearAreaLootLos(Object* obj)
    {
        if (gDude == nullptr || obj == nullptr) {
            return false;
        }
        if (obj->tile == gDude->tile) {
            return true;
        }
        Object* obstacle = nullptr;
        _make_straight_path_func(gDude, gDude->tile, obj->tile, nullptr, &obstacle, 0, _obj_sight_blocking_at);
        if (obstacle != nullptr && obstacle != obj && obstacle->tile != obj->tile) {
            return false;
        }
        obstacle = nullptr;
        _make_straight_path_func(gDude, gDude->tile, obj->tile, nullptr, &obstacle, 32, _obj_shoot_blocking_at);
        if (obstacle != nullptr && obstacle != obj && obstacle->tile != obj->tile) {
            ObjectType obsType = FrmId(obstacle).objectType();
            if (obsType == OBJ_TYPE_WALL || obsType == OBJ_TYPE_SCENERY) {
                return false;
            }
        }
        return true;
    }

    bool isAreaLootEligible(const LootView& view)
    {
        if (isInCombat() || view.steal || !settings.handheld.area_loot) {
            return false;
        }
        if (view.target == nullptr || view.rightContainer != nullptr) {
            return false;
        }
        if (objectIsPartyMember(view.target)) {
            return false;
        }
        if (FrmId(view.target).objectType() == OBJ_TYPE_ITEM) {
            if (objectIsLocked(view.target) || view.target->sid != -1) {
                return false;
            }
        }
        return true;
    }

    void notifyCannotCarryMore(Object* who)
    {
        const char* name = (who != nullptr) ? objectGetName(who) : "";
        char buf[256];
        std::snprintf(buf, sizeof(buf), muiText(1000, "%s cannot pick up the item."), name != nullptr ? name : "");
        muiNotify(buf, MuiNoticeKind::Warning);
    }

    class LootScreen : public MuiScreen {
    public:
        LootScreen()
        {
            modal = true;
        }

        bool coversScreen() override { return !muiUsesWindows(); }
        bool isGameScreen() override { return true; }

        bool isActive() override
        {
            LootView view;
            bool active = muiIsEnabled() && lootGetView(&view);
            if (!active || !wasActive) {
                gPendingAreaLootActions.clear();
            }
            if (active && !wasActive) {
                filters[SIDE_LEFT] = MuiItemFilterState();
                filters[SIDE_RIGHT] = MuiItemFilterState();
                areaLootMode = true;
                snapSide = -1;
                focusedSide = SIDE_RIGHT;
            }
            wasActive = active;
            return active;
        }

        void build(MuiContext& ui) override;
        void back() override { lootRequestClose(); }
        void flushDeferredActions();

    private:
        bool wasActive = false;
        bool areaLootMode = true;
        int areaSourceCount = 1;
        int snapSide = -1;
        int focusedSide = SIDE_RIGHT;
        Object* focusedItem = nullptr;
        Side focusedItemSide = SIDE_RIGHT;
        int focusedItemIndex = -1;

        MuiItemFilterState filters[SIDE_COUNT];
        std::vector<MuiListItem> lists[SIDE_COUNT];
        std::vector<AreaLootEntry> rightAreaItems;
        // Tablet windows: the roomy sizes (`muiIsTallContent`).
        bool tall = false;
        MuiRect listRects[SIDE_COUNT];
        std::vector<MuiRect> partyTabRects;

        void collectRightItems(const LootView& view);
        bool moveAreaEntryToLooter(const LootView& view, const AreaLootEntry& entry, bool notifyOverweight, bool* outOverweight = nullptr);
        void performAreaTakeAll(const LootView& view, const std::vector<AreaLootEntry>& snapshot);
        void buildHeader(MuiContext& ui, const LootView& view, Side side, const MuiRect& rect);
        void buildPartyTabs(MuiContext& ui, const LootView& view, const MuiRect& rect);
        void buildTargetName(MuiContext& ui, const LootView& view, const MuiRect& rect);
        void buildContainer(MuiContext& ui, Side side, Object* container, const MuiRect& rect);
        void buildList(MuiContext& ui, const LootView& view, Side side, const MuiRect& rect, bool suppressFocus);
        void buildBottom(MuiContext& ui, const LootView& view, Side side, const MuiRect& rect);
        void handleDrop(MuiContext& ui, const LootView& view);
        void drawDragged(MuiContext& ui);

        void queue(LootActionType type, Object* item, bool fromTarget, int index = 0);
    };

    LootScreen gLootScreen;
    bool gLootScreenPushed = false;

    void LootScreen::queue(LootActionType type, Object* item, bool fromTarget, int index)
    {
        LootAction action;
        action.type = type;
        action.item = item;
        action.fromTarget = fromTarget;
        action.index = index;
        lootQueueAction(action);
    }

    void LootScreen::collectRightItems(const LootView& view)
    {
        lists[SIDE_RIGHT].clear();
        rightAreaItems.clear();
        areaSourceCount = 1;

        for (const MuiListItem& entry : muiInventoryItems(view.rightOwner, filters[SIDE_RIGHT])) {
            lists[SIDE_RIGHT].push_back(entry);
            rightAreaItems.push_back({ entry.item, entry.quantity, view.rightOwner });
        }

        if (!areaLootMode || !isAreaLootEligible(view) || gDude == nullptr) {
            return;
        }

        std::vector<Object*> extraCorpses;
        std::vector<Object*> groundItems;

        for (Object* obj = objectFindFirstAtElevation(gDude->elevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (obj == nullptr || obj == gDude || obj == view.target || obj == view.rightOwner) {
                continue;
            }
            if ((obj->flags & OBJECT_HIDDEN) != 0) {
                continue;
            }
            if (tileDistanceBetween(gDude->tile, obj->tile) > kAreaLootMaxTileRadius) {
                continue;
            }

            ObjectType objType = FrmId(obj).objectType();
            if (objType == OBJ_TYPE_CRITTER) {
                if (!critterIsDead(obj) || critterFlagCheck(obj, CRITTER_NO_STEAL) || objectIsPartyMember(obj)) {
                    continue;
                }
                if (obj->data.inventory.length <= 0) {
                    continue;
                }
                if (!hasClearAreaLootLos(obj)) {
                    continue;
                }
                extraCorpses.push_back(obj);
            } else if (objType == OBJ_TYPE_ITEM) {
                if (obj->sid != -1 || itemGetType(obj) == ITEM_TYPE_CONTAINER) {
                    continue;
                }
                if (_proto_action_can_pickup(ProtoId(obj)) == 0 || explosiveIsActiveExplosive(ProtoId(obj))) {
                    continue;
                }
                if (!hasClearAreaLootLos(obj)) {
                    continue;
                }
                groundItems.push_back(obj);
            }
        }

        for (Object* corpse : extraCorpses) {
            bool addedAny = false;
            Inventory* inv = &(corpse->data.inventory);
            for (int index = inv->length - 1; index >= 0; index--) {
                InventoryItem* invItem = &(inv->items[index]);
                if (invItem->item == nullptr || itemIsHidden(invItem->item)) {
                    continue;
                }
                if (!muiItemMatchesFilter(invItem->item, filters[SIDE_RIGHT])) {
                    continue;
                }
                lists[SIDE_RIGHT].push_back({ invItem->item, invItem->quantity });
                rightAreaItems.push_back({ invItem->item, invItem->quantity, corpse });
                addedAny = true;
            }
            if (addedAny) {
                areaSourceCount++;
            }
        }

        if (!groundItems.empty()) {
            bool addedGround = false;
            for (Object* groundItem : groundItems) {
                if (!muiItemMatchesFilter(groundItem, filters[SIDE_RIGHT])) {
                    continue;
                }
                int qty = ProtoId(groundItem) == ItemProtoTypeId::Money ? std::max(1, itemGetMoney(groundItem)) : 1;
                lists[SIDE_RIGHT].push_back({ groundItem, qty });
                rightAreaItems.push_back({ groundItem, qty, nullptr });
                addedGround = true;
            }
            if (addedGround) {
                areaSourceCount++;
            }
        }
    }

    bool LootScreen::moveAreaEntryToLooter(const LootView& view, const AreaLootEntry& entry, bool notifyOverweight, bool* outOverweight)
    {
        if (outOverweight != nullptr) {
            *outOverweight = false;
        }
        if (entry.item == nullptr || view.looter == nullptr || view.leftOwner == nullptr) {
            return false;
        }

        if (entry.source == nullptr) {
            // Re-validate loose ground item existence before dereferencing in
            // case an earlier queued action or script destroyed it.
            if (!objectExistsAtElevation(entry.item, view.looter->elevation)) {
                return false;
            }
            if (entry.item->tile == -1 || entry.item->owner != nullptr) {
                return false;
            }
            int itemWeight = itemStackWeight(entry.item, 1);
            int maxCarry = critterGetStat(view.looter, STAT_CARRY_WEIGHT);
            int curWeight = objectGetInventoryWeight(view.looter);
            if (itemWeight > maxCarry - curWeight) {
                if (outOverweight != nullptr) {
                    *outOverweight = true;
                }
                if (notifyOverweight) {
                    notifyCannotCarryMore(view.looter);
                    soundPlayFile("iisxxxx1");
                }
                return false;
            }

            if (view.leftContainer != nullptr) {
                int cap = containerGetMaxSize(view.leftContainer) - containerGetTotalSize(view.leftContainer);
                if (itemGetSize(entry.item) > cap) {
                    if (outOverweight != nullptr) {
                        *outOverweight = true;
                    }
                    if (notifyOverweight) {
                        notifyCannotCarryMore(view.looter);
                        soundPlayFile("iisxxxx1");
                    }
                    return false;
                }
            }

            ProtoId itemPid = ProtoId(entry.item);
            objectPickup(view.looter, entry.item);
            // objectPickup() may execute a pickup script that destroys entry.item,
            // so validate existence without dereferencing entry.item directly.
            if (objectExistsAtElevation(entry.item, view.looter->elevation)) {
                return false;
            }
            if (view.leftContainer != nullptr && itemPid != ItemProtoTypeId::Money) {
                Object* picked = objectGetCarriedObjectByProtoId(view.looter, itemPid);
                if (picked != nullptr) {
                    itemMove(view.looter, view.leftContainer, picked, 1);
                }
            }
            return true;
        }

        if (entry.source != view.rightOwner && !objectExistsAtElevation(entry.source, view.looter->elevation)) {
            return false;
        }

        int qty = itemGetQuantity(entry.source, entry.item);
        if (qty <= 0) {
            return false;
        }

        int freeWeight = critterGetStat(view.looter, STAT_CARRY_WEIGHT) - objectGetInventoryWeight(view.looter);
        int unitWeight = itemGetWeight(entry.item);
        int maxQtyByWeight = unitWeight > 0 ? std::max(0, freeWeight / unitWeight) : qty;
        int moveQty = std::min(qty, maxQtyByWeight);

        if (view.leftContainer != nullptr) {
            int cap = containerGetMaxSize(view.leftContainer) - containerGetTotalSize(view.leftContainer);
            int unitSize = itemGetSize(entry.item);
            int maxQtyBySize = unitSize > 0 ? std::max(0, cap / unitSize) : qty;
            moveQty = std::min(moveQty, maxQtyBySize);
        }

        if (moveQty <= 0) {
            if (outOverweight != nullptr) {
                *outOverweight = true;
            }
            if (notifyOverweight) {
                notifyCannotCarryMore(view.looter);
                soundPlayFile("iisxxxx1");
            }
            return false;
        }

        if (itemMove(entry.source, view.leftOwner, entry.item, moveQty) != 0) {
            if (outOverweight != nullptr) {
                *outOverweight = true;
            }
            if (notifyOverweight) {
                notifyCannotCarryMore(view.looter);
                soundPlayFile("iisxxxx1");
            }
            return false;
        }

        return true;
    }

    void LootScreen::performAreaTakeAll(const LootView& view, const std::vector<AreaLootEntry>& snapshot)
    {
        if (view.steal || snapshot.empty()) {
            return;
        }

        int movedCount = 0;
        for (const AreaLootEntry& entry : snapshot) {
            bool overweight = false;
            if (moveAreaEntryToLooter(view, entry, true, &overweight)) {
                movedCount++;
            } else if (overweight) {
                break;
            }
        }
        if (movedCount > 0) {
            soundPlayFile("ib1p1xx1");
        }
    }

    void LootScreen::flushDeferredActions()
    {
        if (gPendingAreaLootActions.empty()) {
            return;
        }

        std::vector<PendingAreaLootAction> pending;
        pending.swap(gPendingAreaLootActions);

        for (const PendingAreaLootAction& action : pending) {
            LootView view;
            if (!lootGetView(&view) || view.steal) {
                break;
            }
            if (action.takeAll) {
                performAreaTakeAll(view, action.entries);
            } else if (!action.entries.empty()) {
                if (moveAreaEntryToLooter(view, action.entries.front(), true)) {
                    soundPlayFile("iputdown");
                }
            }
        }
    }

    void LootScreen::build(MuiContext& ui)
    {
        LootView view;
        if (!lootGetView(&view)) {
            return;
        }

        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool skin = muiSkinIsRetroTheme();

        // Opaque over the map, or a window over it.
        MuiScreenFrame frame = muiScreenFrame(ui, skin ? pal.screenBg : kBackground);
        const MuiRect& content = frame.content;
        const MuiRect& tabs = frame.tabs;

        MuiRect back = { tabs.x, tabs.y, tabs.w, tabs.w };
        bool backPressed;
        if (ui.touchable("loot.back", back, &backPressed) || frame.tappedOutside) {
            lootRequestClose();
        }
        if (skin) {
            muiSkinDrawIndustrialButton(back, ui.pixelsPerDp, U"", 0.0f, MuiButtonStyle::Normal, backPressed, false);
            muiDrawIcon(MuiIcon::Back, back.centerX(), back.centerY(), back.w * 0.46f, pal.warningAccent);
        } else {
            muiFillRoundRect(back, ui.dp(theme.radius), backPressed ? theme.buttonPressed : theme.button);
            muiStrokeRoundRect(back, ui.dp(theme.radius), ui.dp(theme.borderWidth), backPressed ? theme.accent : theme.buttonBorder);
            muiDrawIcon(MuiIcon::Back, back.centerX(), back.centerY(), back.w * 0.46f, theme.accent);
        }

        lists[SIDE_LEFT] = muiInventoryItems(view.leftOwner, filters[SIDE_LEFT]);
        collectRightItems(view);

        bool areaEligible = isAreaLootEligible(view);

        if (ui.interactive()) {
            if (muiFocusPollUiButton(MuiFocusAction::LB) && !lists[SIDE_LEFT].empty()) {
                snapSide = SIDE_LEFT;
                focusedSide = SIDE_LEFT;
                muiSkinPlayButtonSound(false);
            } else if (muiFocusPollUiButton(MuiFocusAction::RB) && !lists[SIDE_RIGHT].empty()) {
                snapSide = SIDE_RIGHT;
                focusedSide = SIDE_RIGHT;
                muiSkinPlayButtonSound(false);
            } else if (muiFocusPollUiButton(MuiFocusAction::Y)) {
                int targetSide = focusedSide == SIDE_LEFT ? SIDE_LEFT : SIDE_RIGHT;
                int nextFilter = (static_cast<int>(filters[targetSide].filter) + 1) % static_cast<int>(MuiItemFilter::Count);
                filters[targetSide].filter = static_cast<MuiItemFilter>(nextFilter);
                filters[targetSide].gunsOnly = false;
                muiSkinPlayButtonSound(false);
            }
        }

        focusedItem = nullptr;
        focusedItemIndex = -1;

        tall = muiIsTallContent(ui);
        float gap = ui.dp(12.0f);
        float sideWidth = (content.w - gap) / 2.0f;
        float areaBarHeight = areaEligible ? ui.dp(tall ? 32.0f : 26.0f) : 0.0f;
        float rowGap = ui.dp(tall ? 8.0f : 5.0f);
        float headerHeight = ui.dp(tall ? 36.0f : 30.0f);
        float filterHeight = ui.dp(tall ? 40.0f : 30.0f);
        float bottomHeight = ui.dp(tall ? 44.0f : 34.0f);

        float columnsTop = content.y;
        if (areaEligible) {
            // Top-left Area Loot vs Current Container switch.
            float toggleW = std::min(sideWidth, ui.dp(240.0f));
            MuiRect toggleRect = { content.x, content.y, toggleW, areaBarHeight };
            std::u32string modeLabel = areaLootMode
                ? muiDecodeGameText(muiText(kTextAreaLoot, "Area Loot")) + U" (" + number(areaSourceCount) + U")"
                : muiDecodeGameText(muiText(kTextCurrentContainer, "Current Container"));
            if (ui.button("loot.area_toggle", toggleRect, modeLabel, areaLootMode ? MuiButtonStyle::AccentBorder : MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                areaLootMode = !areaLootMode;
            }
            columnsTop += areaBarHeight + rowGap;
        }

        for (int side = 0; side < SIDE_COUNT; side++) {
            float x = content.x + side * (sideWidth + gap);
            MuiRect colPanel = { x, columnsTop, sideWidth, content.bottom() - columnsTop };
            if (skin) {
                muiSkinDrawMetalPanel(colPanel, ui.pixelsPerDp, true, false);
            }
            MuiRect colInner = skin ? colPanel.inset(ui.dp(6.0f)) : colPanel;

            float y = colInner.y;
            buildHeader(ui, view, static_cast<Side>(side), { colInner.x, y, colInner.w, headerHeight });
            y += headerHeight + rowGap;

            std::string filterId = side == SIDE_LEFT ? "loot.filter.left" : "loot.filter.right";
            muiItemFilterRow(ui, filterId, { colInner.x, y, colInner.w, filterHeight }, &filters[side]);
            y += filterHeight + rowGap;

            float listHeight = colInner.bottom() - bottomHeight - rowGap - y;
            bool suppressThisSide = (snapSide != -1 && snapSide != side);
            buildList(ui, view, static_cast<Side>(side), { colInner.x, y, colInner.w, listHeight }, suppressThisSide);
            buildBottom(ui, view, static_cast<Side>(side), { colInner.x, colInner.bottom() - bottomHeight, colInner.w, bottomHeight });
        }

        snapSide = -1;

        // Handle X button: quick-move focused item stack, or Take All when not on a single item.
        int dragPayload = 0;
        if (ui.interactive() && !ui.dragging(&dragPayload) && muiFocusPollUiButton(MuiFocusAction::X)) {
            bool mutatedDirectly = false;
            if (focusedItem != nullptr && focusedItemIndex >= 0) {
                muiSkinPlayButtonSound(false);
                if (focusedItemSide == SIDE_RIGHT) {
                    if (areaLootMode && areaEligible && focusedItemIndex < static_cast<int>(rightAreaItems.size())) {
                        const AreaLootEntry& entry = rightAreaItems[focusedItemIndex];
                        if (entry.source == view.rightOwner && view.steal) {
                            queue(LootActionType::Move, entry.item, true);
                        } else {
                            queueAreaMove(entry);
                        }
                    } else if (view.steal) {
                        queue(LootActionType::Move, focusedItem, true);
                    } else {
                        int qty = itemGetQuantity(view.rightOwner, focusedItem);
                        if (qty > 0) {
                            queueAreaMove({ focusedItem, qty, view.rightOwner });
                        }
                    }
                } else {
                    if (view.steal) {
                        queue(LootActionType::Move, focusedItem, false);
                    } else {
                        int qty = itemGetQuantity(view.leftOwner, focusedItem);
                        if (qty > 0) {
                            if (itemMove(view.leftOwner, view.rightOwner, focusedItem, qty) == -1) {
                                notifyCannotCarryMore(view.rightOwner);
                                soundPlayFile("iisxxxx1");
                            } else {
                                soundPlayFile("iputdown");
                            }
                            mutatedDirectly = true;
                        }
                    }
                }
            } else if (!view.steal && !lists[SIDE_RIGHT].empty()) {
                muiSkinPlayButtonSound(false);
                if (areaLootMode && areaEligible) {
                    queueAreaTakeAll(rightAreaItems);
                } else {
                    LootAction action;
                    action.type = LootActionType::TakeAll;
                    for (const MuiListItem& entry : lists[SIDE_RIGHT]) {
                        action.items.push_back(entry.item);
                    }
                    lootQueueAction(action);
                }
            }
            if (mutatedDirectly) {
                return;
            }
        }

        drawDragged(ui);
        handleDrop(ui, view);
    }

    // Left: party tabs or the looter's name; right: what is looted. An open
    // container replaces them with a way back.
    void LootScreen::buildHeader(MuiContext& ui, const LootView& view, Side side, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        Object* container = side == SIDE_LEFT ? view.leftContainer : view.rightContainer;
        if (container != nullptr) {
            buildContainer(ui, side, container, rect);
            return;
        }

        bool tabsHere = view.party.size() > 1 && (side == SIDE_RIGHT) == view.partySwitchesTarget;
        if (tabsHere) {
            buildPartyTabs(ui, view, rect);
        } else if (side == SIDE_LEFT) {
            muiDrawTextAligned(muiDecodeGameText(objectGetName(view.looter)), rect, ui.dp(tall ? 16.0f : 14.0f), theme.accent, MuiAlign::Start, MuiAlign::Center);
        } else {
            buildTargetName(ui, view, rect);
        }
    }

    // Party members; the looter side (or the looted one when stealing from
    // party members) shows the chosen one. Player's items dropped on a tab go
    // to that member.
    void LootScreen::buildPartyTabs(MuiContext& ui, const LootView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        partyTabRects.clear();

        int dragPayload;
        bool dragFromLeft = !view.partySwitchesTarget && ui.dragging(&dragPayload) && dragPayload / kPayloadSideStride == SIDE_LEFT;

        float gap = ui.dp(3.0f);
        int count = static_cast<int>(view.party.size());
        float width = (rect.w - gap * (count - 1)) / count;
        for (int index = 0; index < count; index++) {
            MuiRect tab = { rect.x + index * (width + gap), rect.y, width, rect.h };
            partyTabRects.push_back(tab);

            bool active = index == view.partyIndex;
            bool pressed;
            bool tapped = ui.touchable("loot.party." + std::to_string(index), tab, &pressed);

            bool reachable = inventoryPartyMemberIsReachable(view.party[index]);
            bool target = dragFromLeft && !active && reachable;
            MuiColor fill = pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button);
            MuiColor color = active && !pressed ? theme.buttonPrimaryText : theme.accent;
            muiFillRoundRect(tab, ui.dp(5.0f), fill);
            muiStrokeRoundRect(tab, ui.dp(5.0f), ui.dp(target ? 2.0f : 1.0f), target || active ? theme.accent : theme.buttonBorder);

            MuiRect label = tab.inset(ui.dp(4.0f), 0.0f);
            muiPushClip(label);
            muiDrawTextAligned(muiDecodeGameText(objectGetName(view.party[index])), label, ui.dp(tall ? 14.0f : 12.0f), color, MuiAlign::Center, MuiAlign::Center);
            muiPopClip();
            if (!reachable) {
                muiDrawUnavailableOverlay(ui, tab, 5.0f);
            }

            if (tapped && !active) {
                if (reachable) {
                    queue(LootActionType::SelectPartyMember, nullptr, false, index);
                } else {
                    muiNotifyPartyMemberOutOfReach(view.party[index]);
                }
            }
        }
    }

    // Name of what is looted, arrows between dead critters at the tile.
    void LootScreen::buildTargetName(MuiContext& ui, const LootView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        MuiRect label = rect;

        if (view.targetCount > 1) {
            float arrow = rect.h * 1.2f;
            MuiRect previous = { rect.x, rect.y, arrow, rect.h };
            MuiRect next = { rect.right() - arrow, rect.y, arrow, rect.h };
            if (ui.button("loot.target.previous", previous, U"‹")) {
                queue(LootActionType::SwitchTarget, nullptr, true, -1);
            }
            if (ui.button("loot.target.next", next, U"›")) {
                queue(LootActionType::SwitchTarget, nullptr, true, 1);
            }
            label = { previous.right() + ui.dp(8.0f), rect.y, next.x - previous.right() - ui.dp(16.0f), rect.h };
        }

        muiPushClip(label);
        muiDrawTextAligned(muiDecodeGameText(objectGetName(view.target)), label, ui.dp(tall ? 16.0f : 14.0f), theme.accent, view.targetCount > 1 ? MuiAlign::Center : MuiAlign::Start, MuiAlign::Center);
        muiPopClip();
    }

    void LootScreen::buildContainer(MuiContext& ui, Side side, Object* container, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        bool pressed;
        if (ui.touchable(side == SIDE_LEFT ? "loot.container.left" : "loot.container.right", rect, &pressed)) {
            queue(LootActionType::CloseContainer, nullptr, side == SIDE_RIGHT);
        }

        muiFillRoundRect(rect, ui.dp(5.0f), pressed ? theme.buttonPressed : theme.button);
        muiStrokeRoundRect(rect, ui.dp(5.0f), ui.dp(1.0f), pressed ? theme.accent : theme.buttonBorder);
        float iconSize = rect.h * 0.5f;
        muiDrawIcon(MuiIcon::Back, rect.x + ui.dp(8.0f) + iconSize / 2.0f, rect.centerY(), iconSize, theme.accent);
        MuiRect label = { rect.x + iconSize + ui.dp(16.0f), rect.y, rect.w - iconSize - ui.dp(20.0f), rect.h };
        muiPushClip(label);
        muiDrawTextAligned(muiDecodeGameText(objectGetName(container)), label, ui.dp(14.0f), theme.accent, MuiAlign::Start, MuiAlign::Center);
        muiPopClip();
    }

    void LootScreen::buildList(MuiContext& ui, const LootView& view, Side side, const MuiRect& rect, bool suppressFocus)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool skin = muiSkinIsRetroTheme();
        listRects[side] = rect;

        // The other side's items go here.
        int dragPayload;
        bool target = ui.dragging(&dragPayload) && dragPayload / kPayloadSideStride != side;

        if (skin) {
            muiSkinDrawCrtPanel(rect, ui.pixelsPerDp, false);
            if (target) {
                muiStrokeRoundRect(rect, ui.dp(4.0f), ui.dp(2.0f), pal.focusBracket);
            }
        } else {
            muiFillRoundRect(rect, ui.dp(6.0f), kListBackground);
            muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(target ? 2.0f : 1.0f), target ? theme.accent : theme.panelBorder);
        }

        float gap = ui.dp(tall ? 6.0f : 4.0f);
        MuiRect area = rect.inset(gap);
        int columns = muiItemColumns(ui, area.w, gap, tall);
        float cell = (area.w - gap * (columns - 1)) / columns;
        const std::vector<MuiListItem>& items = lists[side];
        int rows = (static_cast<int>(items.size()) + columns - 1) / columns;
        float contentHeight = rows * (cell + gap);

        std::string id = kListIds[side];
        float offset = ui.scroll(id, area, contentHeight);
        bool scrolling = ui.isScrolling(id);
        // Vertical moves scroll only a list that doesn't fit.
        bool scrollable = contentHeight > area.h;

        bool areaActive = (side == SIDE_RIGHT) && areaLootMode && isAreaLootEligible(view);

        muiPushClip(area);
        for (int index = 0; index < static_cast<int>(items.size()); index++) {
            MuiRect cellRect = { area.x + (index % columns) * (cell + gap), area.y - offset + (index / columns) * (cell + gap), cell, cell };
            if (cellRect.bottom() < area.y || cellRect.y > area.bottom()) {
                continue;
            }

            MuiRect touchRect = cellRect;
            touchRect.y = std::max(cellRect.y, area.y);
            touchRect.h = std::min(cellRect.bottom(), area.bottom()) - touchRect.y;

            Object* item = items[index].item;
            std::string cellId = id + "." + std::to_string(index);
            ui.mark(id + ".pid." + std::to_string(item->pid), touchRect);

            bool pressed = false;
            bool longPressed = false;
            bool tapped = false;
            bool dragged = false;
            if (suppressFocus) {
                ui.mark(cellId, touchRect);
            } else {
                tapped = ui.touchable(cellId, touchRect, &pressed, &longPressed);
                dragged = ui.dragSource(cellId, side * kPayloadSideStride + index, !scrollable);
            }

            if (ui.isFocused(cellId)) {
                focusedSide = side;
                focusedItem = item;
                focusedItemSide = side;
                focusedItemIndex = index;
            }

            if (dragged) {
                // Placeholder, the item follows the finger.
                muiStrokeRoundRect(cellRect, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);
                continue;
            }

            muiDrawItemCell(ui, cellRect, item, items[index].quantity, pressed);

            // Subtle corner indicator for items aggregated from extra corpses/ground.
            if (areaActive && index < static_cast<int>(rightAreaItems.size()) && rightAreaItems[index].source != view.rightOwner) {
                MuiColor tagCol = rightAreaItems[index].source == nullptr ? pal.phosphorPrimary : pal.warningAccent;
                muiFillCircle(cellRect.x + ui.dp(7.0f), cellRect.y + ui.dp(7.0f), ui.dp(3.0f), tagCol);
            }

            if (longPressed && !scrolling) {
                bool isPrimaryTarget = (side == SIDE_LEFT) || !areaActive
                    || (index < static_cast<int>(rightAreaItems.size()) && rightAreaItems[index].source == view.rightOwner);
                if (isPrimaryTarget) {
                    LootAction action;
                    action.type = LootActionType::OpenActionMenu;
                    action.item = item;
                    action.fromTarget = side == SIDE_RIGHT;
                    float ax = ui.isFocused(cellId) && gamepadIsActive() ? cellRect.centerX() : ui.pointerX();
                    float ay = ui.isFocused(cellId) && gamepadIsActive() ? cellRect.centerY() : ui.pointerY();
                    muiToScreen(ax, ay, &(action.x), &(action.y));
                    lootQueueAction(action);
                }
            } else if (tapped && !scrolling) {
                if (areaActive && index < static_cast<int>(rightAreaItems.size()) && rightAreaItems[index].source != view.rightOwner) {
                    queueAreaMove(rightAreaItems[index]);
                } else {
                    queue(LootActionType::Move, item, side == SIDE_RIGHT);
                }
            }
        }
        muiPopClip();
    }

    // Mirrored around the center: "Give all" and "Take all" of the shown
    // items (not when stealing) next to each other in the middle, weights at
    // the outer edges (with the carry weight for the looter).
    void LootScreen::buildBottom(MuiContext& ui, const LootView& view, Side side, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();

        // The right side as the left one: weight / carry weight of critters,
        // weight of the rest; containers also their room (a volume).
        bool over = false;
        std::u32string weight = side == SIDE_LEFT
            ? number(view.weight) + (view.carryWeight > 0 ? U"/" + number(view.carryWeight) : U"")
            : muiCarriedText(view.rightOwner, &over);
        int used;
        int capacity;
        std::u32string volume;
        if (side == SIDE_RIGHT && muiContainerVolume(view.rightOwner, &used, &capacity)) {
            volume = number(used) + U"/" + number(capacity);
        }

        float edge = ui.dp(2.0f);
        float buttonWidth = view.steal ? 0.0f : rect.w * 0.55f;
        float infoGap = view.steal ? 0.0f : ui.dp(8.0f);
        float infoMaxW = std::max(0.0f, rect.w - buttonWidth - infoGap - edge);
        float iconSize = ui.dp(tall ? 20.0f : 15.0f);
        float textSize = ui.dp(tall ? 17.0f : 14.0f);
        float iconGap = ui.dp(6.0f);
        float partsGap = volume.empty() ? 0.0f : ui.dp(14.0f);
        float weightWidth = iconSize + iconGap + muiTextWidth(weight, textSize);
        float volumeWidth = volume.empty() ? 0.0f : iconSize + iconGap + muiTextWidth(volume, textSize);
        if (weightWidth + partsGap + volumeWidth > infoMaxW && infoMaxW > 0.0f) {
            partsGap = volume.empty() ? 0.0f : ui.dp(6.0f);
            iconGap = ui.dp(3.0f);
            iconSize = ui.dp(tall ? 15.0f : 12.0f);
            float minTextSize = ui.dp(9.5f);
            float iconBudget = (volume.empty() ? 1.0f : 2.0f) * (iconSize + iconGap) + partsGap;
            float textBudget = std::max(0.0f, infoMaxW - iconBudget);
            float rawTextW = muiTextWidth(weight, textSize) + (volume.empty() ? 0.0f : muiTextWidth(volume, textSize));
            if (rawTextW > textBudget && rawTextW > 0.0f) {
                textSize = std::max(minTextSize, textSize * (textBudget / rawTextW));
            }
            weightWidth = iconSize + iconGap + muiTextWidth(weight, textSize);
            volumeWidth = volume.empty() ? 0.0f : iconSize + iconGap + muiTextWidth(volume, textSize);
        }
        MuiRect infoRect = { side == SIDE_LEFT ? rect.x + edge : (view.steal ? rect.x : rect.x + buttonWidth + infoGap), rect.y, infoMaxW, rect.h };
        float weightX = side == SIDE_LEFT ? infoRect.x : infoRect.right() - volumeWidth - partsGap - weightWidth;
        muiPushClip(infoRect);
        muiDrawIcon(MuiIcon::Weight, weightX + iconSize / 2.0f, rect.centerY(), iconSize, theme.textDim);
        MuiRect weightRect = { weightX + iconSize + iconGap, rect.y, muiTextWidth(weight, textSize) + ui.dp(2.0f), rect.h };
        muiDrawTextAligned(weight, weightRect, textSize, over ? kMuiOverLimit : theme.textDim, MuiAlign::Start, MuiAlign::Center);
        if (!volume.empty()) {
            float volumeX = infoRect.right() - volumeWidth;
            muiDrawIcon(MuiIcon::Inventory, volumeX + iconSize / 2.0f, rect.centerY(), iconSize, theme.textDim);
            muiDrawTextAligned(volume, { volumeX + iconSize + iconGap, rect.y, muiTextWidth(volume, textSize) + ui.dp(2.0f), rect.h }, textSize, used > capacity ? kMuiOverLimit : theme.textDim, MuiAlign::Start, MuiAlign::Center);
        }
        muiPopClip();

        if (view.steal) {
            return;
        }

        const std::vector<MuiListItem>& items = lists[side];
        MuiRect button = { side == SIDE_LEFT ? rect.right() - buttonWidth : rect.x, rect.y, buttonWidth, rect.h };
        bool pressed;
        if (ui.touchable(side == SIDE_LEFT ? "loot.give_all" : "loot.take_all", button, &pressed) && !items.empty()) {
            if (side == SIDE_RIGHT && areaLootMode && isAreaLootEligible(view)) {
                queueAreaTakeAll(rightAreaItems);
            } else {
                LootAction action;
                action.type = side == SIDE_LEFT ? LootActionType::GiveAll : LootActionType::TakeAll;
                for (const MuiListItem& entry : items) {
                    action.items.push_back(entry.item);
                }
                lootQueueAction(action);
            }
        }

        bool primary = side == SIDE_RIGHT;
        bool skin = muiSkinIsRetroTheme();
        std::u32string label = muiDecodeGameText(primary ? muiText(kTextTakeAll, "TAKE ALL") : muiText(kTextGiveAll, "GIVE ALL"));
        if (skin && primary) {
            muiSkinDrawRedButton(button, ui.pixelsPerDp, label, ui.dp(tall ? 14.0f : 12.0f), pressed, true, false);
        } else if (skin) {
            muiSkinDrawIndustrialButton(button, ui.pixelsPerDp, label, ui.dp(tall ? 14.0f : 12.0f), MuiButtonStyle::Normal, pressed, false);
        } else {
            MuiColor fill = pressed ? theme.buttonPressed : (primary ? theme.buttonPrimary : theme.button);
            MuiColor color = primary && !pressed ? theme.buttonPrimaryText : theme.accent;
            muiFillRoundRect(button, ui.dp(6.0f), fill);
            muiStrokeRoundRect(button, ui.dp(6.0f), ui.dp(1.0f), primary || pressed ? theme.accent : theme.buttonBorder);

            // Arrow towards where the items go.
            textSize = ui.dp(tall ? 15.0f : 13.0f);
            float arrowSize = ui.dp(tall ? 16.0f : 14.0f);
            float arrowGap = ui.dp(6.0f);
            float textWidth = std::min(muiTextWidth(label, textSize), button.w - arrowSize - arrowGap - ui.dp(12.0f));
            float start = button.centerX() - (textWidth + arrowGap + arrowSize) / 2.0f;
            float arrowX = primary ? start + arrowSize / 2.0f : start + textWidth + arrowGap + arrowSize / 2.0f;
            float textX = primary ? start + arrowSize + arrowGap : start;
            MuiRect textRect = { textX, button.y, textWidth, button.h };
            muiPushClip(textRect);
            muiDrawTextAligned(label, textRect, textSize, color, MuiAlign::Start, MuiAlign::Center);
            muiPopClip();

            // Back icon points left; "Give all" points right.
            if (primary) {
                muiDrawIcon(MuiIcon::Back, arrowX, button.centerY(), arrowSize, color);
            } else {
                float half = arrowSize / 2.0f;
                float y = button.centerY();
                muiDrawPolyline({ { arrowX - half, y }, { arrowX + half, y } }, ui.dp(1.6f), color);
                muiDrawPolyline({ { arrowX + half * 0.1f, y - half * 0.72f }, { arrowX + half, y }, { arrowX + half * 0.1f, y + half * 0.72f } }, ui.dp(1.6f), color);
            }
        }
    }

    void LootScreen::handleDrop(MuiContext& ui, const LootView& view)
    {
        int payload;
        if (!ui.dragging(&payload)) {
            return;
        }

        int side = payload / kPayloadSideStride;
        int index = payload % kPayloadSideStride;
        if (side < 0 || side >= SIDE_COUNT || index >= static_cast<int>(lists[side].size())) {
            return;
        }
        Object* item = lists[side][index].item;

        // Player side item over another party member's tab: give it.
        if (side == SIDE_LEFT && !view.partySwitchesTarget) {
            for (int tab = 0; tab < static_cast<int>(partyTabRects.size()); tab++) {
                if (tab != view.partyIndex && ui.dropped(partyTabRects[tab], nullptr)) {
                    if (inventoryPartyMemberIsReachable(view.party[tab])) {
                        queue(LootActionType::GiveToPartyMember, item, false, tab);
                    } else {
                        muiNotifyPartyMemberOutOfReach(view.party[tab]);
                    }
                    return;
                }
            }
        }

        int other = side == SIDE_LEFT ? SIDE_RIGHT : SIDE_LEFT;
        if (ui.dropped(listRects[other], nullptr)) {
            if (side == SIDE_RIGHT && areaLootMode && isAreaLootEligible(view)
                && index < static_cast<int>(rightAreaItems.size())
                && rightAreaItems[index].source != view.rightOwner) {
                if (moveAreaEntryToLooter(view, rightAreaItems[index], true)) {
                    soundPlayFile("iputdown");
                }
            } else {
                queue(LootActionType::Move, item, side == SIDE_RIGHT);
            }
        }
    }

    // Dragged item under the finger with its name and weight.
    void LootScreen::drawDragged(MuiContext& ui)
    {
        int payload;
        if (!ui.dragging(&payload)) {
            return;
        }

        int side = payload / kPayloadSideStride;
        int index = payload % kPayloadSideStride;
        if (side < 0 || side >= SIDE_COUNT || index >= static_cast<int>(lists[side].size())) {
            return;
        }

        const MuiListItem& entry = lists[side][index];
        muiDrawDraggedItem(ui, entry.item, entry.quantity, -1);
    }

} // namespace

void muiLootFlushDeferredActions()
{
    gLootScreen.flushDeferredActions();
}

void muiLootClearDeferredActions()
{
    gPendingAreaLootActions.clear();
}

void muiLootInit()
{
    if (!muiIsEnabled() || gLootScreenPushed) {
        return;
    }

    muiPush(&gLootScreen);
    gLootScreenPushed = true;
}

} // namespace fallout
