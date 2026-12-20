#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "exploration_ux.h"
#include "game.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "inventory.h"
#include "item.h"
#include "kb.h"
#include "mui_icons.h"
#include "object.h"
#include "proto.h"
#include "proto_types.h"
#include "settings.h"
#include "stat.h"

namespace fallout {

namespace {

    // What dropping the dragged item on a target does, in its top left
    // corner: a small round button as the HUD's (its fill and border, the
    // icon bright).
    void drawDropBadge(MuiContext& ui, float x, float y, float iconSize, MuiIcon icon)
    {
        const MuiTheme& theme = muiTheme();
        float radius = iconSize * 0.8f;
        muiFillCircle(x, y, radius, theme.button);
        muiStrokeCircle(x, y, radius, ui.dp(1.5f), theme.buttonBorder);
        muiDrawIcon(icon, x, y, iconSize, theme.accent);
    }

    void drawItemLockJunkBadge(MuiContext& ui, const MuiRect& cellRect, const Object* item)
    {
        if (!settings.handheld.item_lock_junk || item == nullptr) {
            return;
        }
        bool locked = explorationUxIsItemLocked(item);
        bool junk = !locked && explorationUxIsItemJunk(item);
        if (!locked && !junk) {
            return;
        }
        const MuiThemePalette& pal = muiSkinPalette();
        std::u32string label = muiDecodeGameText(muiText(locked ? 1576 : 1577, locked ? "LOCK" : "JUNK"));
        float fontSz = ui.dp(9.5f);
        float bw = std::max(ui.dp(18.0f), muiTextWidth(label, fontSz) + ui.dp(6.0f));
        float bh = ui.dp(14.0f);
        MuiRect badge = { cellRect.x + ui.dp(3.0f), cellRect.y + ui.dp(3.0f), bw, bh };
        MuiColor bg = locked ? pal.crtBg.withAlpha(232) : pal.crtShadow.withAlpha(228);
        MuiColor border = locked ? pal.focusBracket : pal.phosphorDim;
        MuiColor fg = locked ? pal.warningAccent : pal.phosphorBright;
        muiFillRoundRect(badge, ui.dp(3.0f), bg);
        muiStrokeRoundRect(badge, ui.dp(3.0f), ui.dp(1.0f), border);
        muiDrawTextAligned(label, badge, fontSz, fg, MuiAlign::Center, MuiAlign::Center);
    }

    // Turn hint under the figure (graphics, not an icon: a thin line however
    // wide): the front of a wide flat ellipse, heads at both ends pointing
    // sideways, centered at ([x], [y]) in a [size] square.
    void drawTurnHint(float x, float y, float size, float thickness, MuiColor color)
    {
        constexpr float kPi = 3.14159265f;
        constexpr float kRadiusX = 0.8f;
        constexpr float kRadiusY = 0.3f;
        constexpr float kCenterY = -0.2f;
        constexpr float kFrom = 55.0f;
        constexpr float kTo = 125.0f;
        auto point = [&](float px, float py) {
            return SDL_FPoint { x + px * size, y + py * size };
        };

        std::vector<SDL_FPoint> points;
        for (int step = 0; step <= 12; step++) {
            float angle = (kFrom + (kTo - kFrom) * step / 12.0f) * kPi / 180.0f;
            points.push_back(point(std::cos(angle) * kRadiusX, kCenterY + std::sin(angle) * kRadiusY));
        }
        muiDrawPolyline(points, thickness, color);

        for (float end : { kFrom, kTo }) {
            float angle = end * kPi / 180.0f;
            float px = std::cos(angle) * kRadiusX;
            float py = kCenterY + std::sin(angle) * kRadiusY;
            float direction = end == kFrom ? -1.0f : 1.0f;
            float tangentX = -std::sin(angle) * kRadiusX * direction;
            float tangentY = std::cos(angle) * kRadiusY * direction;
            float length = std::sqrt(tangentX * tangentX + tangentY * tangentY);
            tangentX /= length;
            tangentY /= length;
            float head = 0.14f;
            muiDrawPolyline({ point(px - tangentX * head - tangentY * head * 0.8f, py - tangentY * head + tangentX * head * 0.8f),
                                point(px, py),
                                point(px - tangentX * head + tangentY * head * 0.8f, py - tangentY * head - tangentX * head * 0.8f) },
                thickness, color);
        }
    }

    // Texts in `game\ce.msg`.
    constexpr int kTextDrop = 147;
    constexpr int kTextDropAll = 156;
    constexpr int kTextSure = 157;
    constexpr int kTextEquipUse = 1413;
    constexpr int kTextFilterAll = 1416;
    constexpr int kTextFilterWeapons = 1417;
    constexpr int kTextFilterAmmo = 1418;
    constexpr int kTextFilterArmor = 1419;
    constexpr int kTextFilterMeds = 1420;
    constexpr int kTextFilterMisc = 1421;
    constexpr int kTextRotateHero = 1422;

    struct CategoryTabDef {
        MuiItemFilter filter;
        MuiIcon icon;
        int msgId;
        const char* fallback;
    };

    const CategoryTabDef kCategoryTabs[] = {
        { MuiItemFilter::All, MuiIcon::FilterAll, kTextFilterAll, "All" },
        { MuiItemFilter::Weapons, MuiIcon::FilterWeapons, kTextFilterWeapons, "Weapons" },
        { MuiItemFilter::Ammo, MuiIcon::FilterAmmo, kTextFilterAmmo, "Ammo" },
        { MuiItemFilter::Armor, MuiIcon::FilterArmor, kTextFilterArmor, "Armor" },
        { MuiItemFilter::Drugs, MuiIcon::Doctor, kTextFilterMeds, "Meds" },
        { MuiItemFilter::Misc, MuiIcon::FilterMisc, kTextFilterMisc, "Misc" },
    };

    constexpr int kCategoryTabCount = static_cast<int>(sizeof(kCategoryTabs) / sizeof(kCategoryTabs[0]));

    // Taps on "Drop all" within this time confirm it.
    constexpr unsigned int kConfirmMs = 3000;

    const MuiColor kBackground = muiRgb(0x07100A);
    const MuiColor kListBackground = muiRgb(0x0B120D);
    const MuiColor kDropZone = muiRgb(0x1A2A10);
    const MuiColor kWarning = muiRgb(0xFFB000);
    const MuiColor kEncumbered = kMuiOverLimit;
    // An empty magazine's count, red as on the HUD.
    const MuiColor kAmmoEmpty = muiRgb(0xFF4A3A);

    // Glow over what an action changed, ms.
    constexpr unsigned int kFlashMs = 800;

    // Finger movement per character turn step, dp.
    constexpr float kTurnStepDp = 28.0f;

    // Drag payload: list index, or slot.
    constexpr int kPayloadSlotBase = 100000;

    // Tall layout's info rows, dp: the most spaced out ones everything fits
    // with (0 - the font's line).
    constexpr float kInfoRowSteps[] = { 22.0f, 20.0f, 0.0f };

    std::u32string number(int value)
    {
        return muiDecodeUtf8(std::to_string(value).c_str());
    }

    std::u32string trimmed(const std::string& text)
    {
        size_t start = text.find_first_not_of(' ');
        return start == std::string::npos ? std::u32string() : muiDecodeGameText(text.c_str() + start);
    }

    // Inventory screen: items (filters, grid), character with armor and
    // hand slots, character summary or description of the chosen item. Tap
    // shows the description, long press opens the game's action menu,
    // dragging sideways moves items (hands, armor, into containers, ammo into
    // weapons, to the ground) or uses a consumable on the player's figure.
    // Runs over the game's inventory (see
    // `inventoryQueueAction`).
    class InventoryScreen : public MuiScreen {
    public:
        InventoryScreen()
        {
            modal = true;
        }

        bool coversScreen() override { return !muiUsesWindows(); }
        bool isGameScreen() override { return true; }

        bool isActive() override
        {
            InventoryView view;
            bool active = muiIsEnabled() && inventoryGetView(&view);
            if (active && !wasActive) {
                filter = MuiItemFilterState();
                selected = nullptr;
                lastFocusedId.clear();
                examinedVersion = view.examinedVersion;
                lastMenuVersion = view.lastMenuVersion;
                flash = Flash();
                dropAllTime = 0;
                loadoutSaveMode = false;
                compactPane = CompactPane::Gear;
            } else if (!active) {
                loadoutSaveMode = false;
            }
            wasActive = active;
            return active;
        }

        void build(MuiContext& ui) override;
        void back() override;

    private:
        struct Cell {
            MuiRect rect;
            Object* item;
        };

        enum class CompactPane {
            Gear = 0,
            Info = 1,
        };

        bool wasActive = false;
        // Items on the left, the character over the summary on the right.
        bool tall = false;
        // Compact 4:3/3:2 2-pane mode (`muiIsCompactContent`).
        bool compact = false;
        CompactPane compactPane = CompactPane::Gear;
        // Its info's rows, dp (`kInfoRowSteps`).
        float infoRowDp = 0.0f;
        MuiItemFilterState filter;
        Object* selected = nullptr;
        unsigned int examinedVersion = 0;
        unsigned int dropAllTime = 0;
        bool loadoutSaveMode = false;

        // Soft glow over what the last action changed.
        enum class FlashTarget {
            None,
            Figure,
            Slot,
            Item,
            Header,
        };

        struct Flash {
            FlashTarget target = FlashTarget::None;
            InventorySlot slot = InventorySlot::None;
            Object* item = nullptr;
            unsigned int time = 0;
        };

        Flash flash;
        unsigned int lastMenuVersion = 0;
        unsigned int now = 0;

        void startFlash(FlashTarget target, InventorySlot slot, Object* item)
        {
            flash = { target, slot, item, now };
        }

        void drawFlash(MuiContext& ui, const MuiRect& rect, bool matches);

        // Turning the character by a swipe over it.
        bool figureHeld = false;
        bool turning = false;
        float turnStartX = 0.0f;
        int turnStartRotation = 0;

        std::vector<MuiListItem> items;
        std::vector<Cell> cells;
        MuiRect listRect;
        MuiRect figureRect;
        MuiRect slotRects[3];
        // The list's cell size: drop badges are as big on the hands and the
        // figure.
        float listCell = 0.0f;
        MuiRect infoRect;
        MuiRect crumbRect;

        std::string lastFocusedId;

        // Description of the selected item, rebuilt when it may change
        // (examining runs item scripts).
        InventoryItemInfo info;
        std::string infoKey;

        void buildHeader(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildCategoryTabs(MuiContext& ui, const MuiRect& rect);
        void buildCompactFilterBar(MuiContext& ui, const MuiRect& rect);
        void buildList(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildBottom(MuiContext& ui, const MuiRect& rect);
        void buildCharacter(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildCharacterTall(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildLoadoutBar(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildFigure(MuiContext& ui, const InventoryView& view, const MuiRect& figure);
        void buildStats(MuiContext& ui, const InventoryView& view, float x, float y, float width, float bottom, float lineHeight, float iconSize, float textSize, float iconGap);
        void buildSlot(MuiContext& ui, const InventoryView& view, InventorySlot slot, Object* item, const MuiRect& rect, bool active);
        void buildInfo(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildLedBar(MuiContext& ui, const InventoryView& view, const MuiRect& rect);
        void buildSummary(MuiContext& ui, const MuiRect& content, float* y, bool draw);
        void buildSummaryColumns(MuiContext& ui, const InventorySummary& summary, const MuiRect& content, float* y, bool draw);
        void buildItemInfo(MuiContext& ui, const InventoryView& view, const MuiRect& content, float* y, bool draw);
        void handleDrop(MuiContext& ui, const InventoryView& view);
        void drawDragged(MuiContext& ui, const InventoryView& view);

        Object* draggedItem(MuiContext& ui, const InventoryView& view, InventorySlot* slot);
        void openActionMenu(MuiContext& ui, Object* item, InventorySlot slot, bool fromLongPress = true);
        void openActionMenuAt(Object* item, InventorySlot slot, float uiX, float uiY, bool fromLongPress = false);
        void executeSmartContextAction(const InventoryView& view, Object* item, const MuiRect& rect);
        void move(Object* item, InventorySlot slot, InventoryDropTarget target, Object* targetItem);
    };

    InventoryScreen gInventoryScreen;
    bool gInventoryScreenPushed = false;

    Object* slotItem(const InventoryView& view, InventorySlot slot)
    {
        switch (slot) {
        case InventorySlot::LeftHand:
            return view.leftHand;
        case InventorySlot::RightHand:
            return view.rightHand;
        case InventorySlot::Armor:
            return view.armor;
        default:
            return nullptr;
        }
    }

    // Back: exits loadout save mode, then closes the open container, then the inventory.
    void InventoryScreen::back()
    {
        if (loadoutSaveMode) {
            loadoutSaveMode = false;
            muiSkinPlayButtonSound(false);
            return;
        }
        InventoryView view;
        if (inventoryGetView(&view) && view.container != nullptr) {
            InventoryAction action;
            action.type = InventoryActionType::CloseContainer;
            inventoryQueueAction(action);
        } else {
            inventoryRequestClose();
        }
    }

    void InventoryScreen::build(MuiContext& ui)
    {
        InventoryView view;
        if (!inventoryGetView(&view)) {
            return;
        }

        now = ui.now;

        // Look from the action menu shows the item here.
        if (view.examinedVersion != examinedVersion) {
            examinedVersion = view.examinedVersion;
            selected = view.examinedItem;
            if (compact && selected != nullptr) {
                compactPane = CompactPane::Info;
            }
        }

        // Use from the action menu acts on the character, unload on the
        // weapon.
        if (view.lastMenuVersion != lastMenuVersion) {
            lastMenuVersion = view.lastMenuVersion;
            if (view.lastMenuAction == GAME_MOUSE_ACTION_MENU_ITEM_USE && view.container == nullptr) {
                startFlash(FlashTarget::Figure, InventorySlot::None, nullptr);
            } else if (view.lastMenuAction == GAME_MOUSE_ACTION_MENU_ITEM_UNLOAD) {
                startFlash(FlashTarget::Item, InventorySlot::None, view.lastMenuItem);
            }
        }

        items = muiInventoryItems(view.listOwner, view.container != nullptr ? MuiItemFilterState() : filter);

        // Selected item is gone (dropped, used up).
        if (selected != nullptr && selected != view.leftHand && selected != view.rightHand && selected != view.armor) {
            bool listed = false;
            for (const MuiListItem& entry : items) {
                listed = listed || entry.item == selected;
            }
            if (!listed) {
                selected = nullptr;
            }
        }

        // Opaque over the map, or a window over it.
        MuiScreenFrame frame = muiScreenFrame(ui, kBackground);
        const MuiRect& content = frame.content;

        // Back: closes the open container, then the inventory. The other game
        // screens: the inventory closes and the game opens them.
        MuiGameScreenTab tab = muiGameScreenTabs(ui, frame.tabs, "inventory", MuiGameScreenTab::Inventory, view.critter == gDude);
        if (tab == MuiGameScreenTab::Back || frame.tappedOutside) {
            back();
        } else if (tab != MuiGameScreenTab::None && muiSwitchGameScreen(ui, tab)) {
            inventoryRequestClose();
        }

        if (ui.interactive() && view.container == nullptr) {
            int delta = 0;
            if (muiFocusPollUiButton(MuiFocusAction::Y) || muiFocusPollUiButton(MuiFocusAction::RB)) {
                delta = 1;
            } else if (muiFocusPollUiButton(MuiFocusAction::LB)) {
                delta = -1;
            }
            if (delta != 0) {
                int cur = 0;
                for (int i = 0; i < kCategoryTabCount; i++) {
                    if (kCategoryTabs[i].filter == filter.filter) {
                        cur = i;
                        break;
                    }
                }
                cur = (cur + delta + kCategoryTabCount) % kCategoryTabCount;
                filter.filter = kCategoryTabs[cur].filter;
                filter.gunsOnly = false;
                muiSkinPlayButtonSound(false);
            }
        }

        float gap = ui.dp(8.0f);
        tall = muiIsTallContent(ui);
        compact = !tall && muiIsCompactContent(ui);
        if (tall) {
            // Items on the left; the character, armor and hands over the
            // summary on the right.
            float columnGap = ui.dp(12.0f);
            MuiRect left = { content.x, content.y, std::floor(content.w * 0.465f), content.h };
            MuiRect right = { left.right() + columnGap, content.y, content.right() - left.right() - columnGap, content.h };

            float rowHeight = ui.dp(40.0f);
            float bottomHeight = ui.dp(44.0f);
            buildHeader(ui, view, { left.x, left.y, left.w, rowHeight });
            buildList(ui, view, { left.x, left.y + rowHeight + gap, left.w, left.h - rowHeight - bottomHeight - gap * 2.0f });
            buildBottom(ui, { left.x, left.bottom() - bottomHeight, left.w, bottomHeight });

            // As in the window's mockup: 252 of 652 dp.
            float characterHeight = std::floor(right.h * 0.387f);
            buildCharacterTall(ui, view, { right.x, right.y, right.w, characterHeight });
            buildInfo(ui, view, { right.x, right.y + characterHeight + gap, right.w, right.h - characterHeight - gap });
        } else if (compact) {
            // Compact 4:3/3:2 2-column layout: 52% Left Bag | 48% Right [Gear <-> Info].
            if (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Select)) {
                muiSkinPlayButtonSound(false);
                compactPane = compactPane == CompactPane::Gear ? CompactPane::Info : CompactPane::Gear;
            }

            float leftWidth = std::floor((content.w - gap) * 0.52f);
            MuiRect left = { content.x, content.y, leftWidth, content.h };
            MuiRect right = { left.right() + gap, content.y, content.right() - left.right() - gap, content.h };

            bool retro = muiSkinIsRetroTheme();
            if (retro) {
                muiSkinDrawMetalPanel(left, ui.pixelsPerDp, true, false);
            } else {
                ui.panel(left);
            }
            MuiRect leftInner = retro ? left.inset(ui.dp(6.0f)) : left.inset(ui.dp(4.0f));
            float touchH = muiMinTouchPx(ui, 36.0f);
            float topH = touchH;
            float bottomHeight = touchH;
            float innerGap = ui.dp(5.0f);

            if (view.container == nullptr) {
                buildCompactFilterBar(ui, { leftInner.x, leftInner.y, leftInner.w, topH });
            } else {
                buildHeader(ui, view, { leftInner.x, leftInner.y, leftInner.w, topH });
            }
            float listTop = leftInner.y + topH + innerGap;
            float listH = std::max(ui.dp(40.0f), leftInner.bottom() - bottomHeight - innerGap - listTop);
            buildList(ui, view, { leftInner.x, listTop, leftInner.w, listH });
            MuiRect bottomRect = { leftInner.x, leftInner.bottom() - bottomHeight, leftInner.w, bottomHeight };
            if (compactPane == CompactPane::Gear && ui.dragging(nullptr)) {
                infoRect = bottomRect;
                const MuiThemePalette& pal = muiSkinPalette();
                muiFillRoundRect(bottomRect, ui.dp(5.0f), kDropZone);
                muiStrokeRoundRect(bottomRect, ui.dp(5.0f), ui.dp(2.0f), pal.warningAccent);
                muiDrawTextAligned(muiDecodeGameText(muiText(kTextDrop, "Drop")), bottomRect, muiMinCjkTextPx(ui, 12.0f), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
            } else {
                buildBottom(ui, bottomRect);
            }

            // Right pane top [Gear | Info] segmented toggle.
            float toggleGap = ui.dp(4.0f);
            float halfW = (right.w - toggleGap) * 0.5f;
            MuiRect gearTab = { right.x, right.y, halfW, touchH };
            MuiRect infoTab = { gearTab.right() + toggleGap, right.y, right.right() - (gearTab.right() + toggleGap), touchH };
            std::u32string gearLabel = muiDecodeGameText(muiText(1685, "Gear"));
            std::u32string infoLabel = muiDecodeGameText(muiText(1686, "Info"));
            if (ui.button("inventory.pane.gear", gearTab, gearLabel, compactPane == CompactPane::Gear ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                compactPane = CompactPane::Gear;
            }
            if (ui.button("inventory.pane.info", infoTab, infoLabel, compactPane == CompactPane::Info ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                compactPane = CompactPane::Info;
            }

            float paneY = right.y + touchH + innerGap;
            float paneH = std::max(ui.dp(40.0f), right.bottom() - paneY);
            if (compactPane == CompactPane::Gear) {
                if (!ui.dragging(nullptr)) {
                    infoRect = MuiRect();
                }
                buildCharacter(ui, view, { right.x, paneY, right.w, paneH });
            } else {
                buildInfo(ui, view, { right.x, paneY, right.w, paneH });
            }
        } else {
            // 3-column cold-rolled steel layout: 44% Left | 28% Center | 28% Right.
            float leftWidth = std::floor(content.w * 0.44f);
            float centerWidth = std::floor(content.w * 0.28f);
            MuiRect left = { content.x, content.y, leftWidth, content.h };
            MuiRect center = { left.right() + gap, content.y, centerWidth, content.h };
            MuiRect right = { center.right() + gap, content.y, content.right() - center.right() - gap, content.h };

            bool retro = muiSkinIsRetroTheme();
            if (retro) {
                muiSkinDrawMetalPanel(left, ui.pixelsPerDp, true, false);
            }
            MuiRect leftInner = retro ? left.inset(ui.dp(6.0f)) : left;
            float bottomHeight = ui.dp(34.0f);
            if (view.container == nullptr) {
                float tabW = std::clamp(leftInner.w * 0.22f, ui.dp(54.0f), ui.dp(76.0f));
                float tabGap = ui.dp(5.0f);
                MuiRect tabStrip = { leftInner.x, leftInner.y, tabW, leftInner.h - bottomHeight - ui.dp(6.0f) };
                MuiRect gridRect = { tabStrip.right() + tabGap, leftInner.y, leftInner.right() - (tabStrip.right() + tabGap), tabStrip.h };
                buildCategoryTabs(ui, tabStrip);
                buildList(ui, view, gridRect);
            } else {
                float rowHeight = ui.dp(32.0f);
                buildHeader(ui, view, { leftInner.x, leftInner.y, leftInner.w, rowHeight });
                buildList(ui, view, { leftInner.x, leftInner.y + rowHeight + ui.dp(6.0f), leftInner.w, leftInner.h - rowHeight - bottomHeight - ui.dp(12.0f) });
            }
            buildBottom(ui, { leftInner.x, leftInner.bottom() - bottomHeight, leftInner.w, bottomHeight });

            buildCharacter(ui, view, center);
            buildInfo(ui, view, right);
        }

        handleDrop(ui, view);
        drawDragged(ui, view);
    }

    void InventoryScreen::buildCategoryTabs(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        float gap = ui.dp(4.0f);
        float h = (rect.h - gap * (kCategoryTabCount - 1)) / kCategoryTabCount;

        for (int i = 0; i < kCategoryTabCount; i++) {
            const CategoryTabDef& def = kCategoryTabs[i];
            MuiRect tab = { rect.x, rect.y + i * (h + gap), rect.w, h };
            std::string id = "inventory.filter." + std::to_string(static_cast<int>(def.filter));
            bool pressed = false;
            bool longPressed = false;
            bool tapped = ui.touchable(id, tab, &pressed, &longPressed);
            bool active = filter.filter == def.filter;

            if (tapped) {
                filter.filter = def.filter;
                filter.gunsOnly = false;
                muiSkinPlayButtonSound(false);
            } else if (longPressed && def.filter == MuiItemFilter::Weapons) {
                filter.filter = def.filter;
                filter.gunsOnly = !filter.gunsOnly;
            }

            if (retro) {
                muiSkinDrawMetalPanel(tab, ui.pixelsPerDp, true, false);
                if (active || pressed) {
                    muiFillRect(tab.inset(ui.dp(2.0f)), active ? pal.selectedFill.withAlpha(active ? 225 : 32) : pal.focusWash);
                    muiStrokeRoundRect(tab.inset(ui.dp(1.5f)), ui.dp(2.0f), ui.dp(1.4f), active ? pal.phosphorPrimary : pal.warningAccent);
                }
            } else {
                muiFillRoundRect(tab, ui.dp(5.0f), pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button));
                muiStrokeRoundRect(tab, ui.dp(5.0f), ui.dp(1.0f), active ? theme.accent : theme.buttonBorder);
            }

            MuiColor fg = active ? (retro ? pal.selectedFg : theme.buttonPrimaryText) : (retro ? pal.phosphorPrimary : theme.accent);
            float iconSize = std::min(tab.w * 0.44f, tab.h * 0.46f);
            muiDrawIcon(def.icon, tab.centerX(), tab.y + tab.h * 0.36f, iconSize, fg);

            std::u32string label = muiDecodeGameText(muiText(def.msgId, def.fallback));
            MuiRect labelRect = { tab.x + ui.dp(2.0f), tab.y + tab.h * 0.56f, tab.w - ui.dp(4.0f), tab.h * 0.40f };
            float textSize = muiFitTextSize(label, labelRect.w, ui.dp(10.5f), ui.dp(7.5f));
            muiDrawTextAligned(label, labelRect, textSize, active ? (retro ? pal.selectedFg : theme.buttonPrimaryText) : (retro ? pal.textPrimary : theme.textDim), MuiAlign::Center, MuiAlign::Center);
        }
    }

    void InventoryScreen::buildCompactFilterBar(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();

        if (rect.w >= ui.dp(250.0f)) {
            float gap = ui.dp(4.0f);
            float btnW = (rect.w - gap * (kCategoryTabCount - 1)) / kCategoryTabCount;
            for (int i = 0; i < kCategoryTabCount; i++) {
                const CategoryTabDef& def = kCategoryTabs[i];
                MuiRect tab = { rect.x + i * (btnW + gap), rect.y, btnW, rect.h };
                std::string id = "inventory.filter." + std::to_string(static_cast<int>(def.filter));
                bool pressed = false;
                bool longPressed = false;
                bool tapped = ui.touchable(id, tab, &pressed, &longPressed);
                bool active = filter.filter == def.filter;
                if (tapped) {
                    filter.filter = def.filter;
                    filter.gunsOnly = false;
                    muiSkinPlayButtonSound(false);
                } else if (longPressed && def.filter == MuiItemFilter::Weapons) {
                    filter.filter = def.filter;
                    filter.gunsOnly = !filter.gunsOnly;
                }
                if (retro) {
                    muiSkinDrawIndustrialButton(tab, ui.pixelsPerDp, U"", 0.0f, active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal, pressed, ui.isFocused(id));
                } else {
                    muiFillRoundRect(tab, ui.dp(5.0f), pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button));
                    muiStrokeRoundRect(tab, ui.dp(5.0f), ui.dp(1.0f), active ? theme.accent : theme.buttonBorder);
                }
                MuiColor iconCol = active ? (retro ? pal.selectedFg : theme.buttonPrimaryText) : (retro ? pal.phosphorPrimary : theme.accent);
                muiDrawIcon(def.icon, tab.centerX(), tab.centerY(), std::min(tab.w, tab.h) * 0.56f, iconCol);
            }
            return;
        }

        int cur = 0;
        for (int i = 0; i < kCategoryTabCount; i++) {
            if (kCategoryTabs[i].filter == filter.filter) {
                cur = i;
                break;
            }
        }
        float stepW = std::min(muiMinTouchPx(ui, 36.0f), rect.w * 0.24f);
        float gap = ui.dp(4.0f);
        MuiRect prevRect = { rect.x, rect.y, stepW, rect.h };
        MuiRect nextRect = { rect.right() - stepW, rect.y, stepW, rect.h };
        MuiRect midRect = { prevRect.right() + gap, rect.y, std::max(ui.dp(40.0f), nextRect.x - prevRect.right() - gap * 2.0f), rect.h };

        if (ui.button("inventory.filter.prev", prevRect, U"<", MuiButtonStyle::Normal)) {
            cur = (cur - 1 + kCategoryTabCount) % kCategoryTabCount;
            filter.filter = kCategoryTabs[cur].filter;
            filter.gunsOnly = false;
            muiSkinPlayButtonSound(false);
        }

        const CategoryTabDef& def = kCategoryTabs[cur];
        std::u32string label = muiDecodeGameText(muiText(def.msgId, def.fallback));
        bool pressed = false;
        bool longPressed = false;
        bool tapped = ui.touchable("inventory.filter." + std::to_string(static_cast<int>(def.filter)), midRect, &pressed, &longPressed);
        if (tapped) {
            cur = (cur + 1) % kCategoryTabCount;
            filter.filter = kCategoryTabs[cur].filter;
            filter.gunsOnly = false;
            muiSkinPlayButtonSound(false);
        } else if (longPressed && def.filter == MuiItemFilter::Weapons) {
            filter.gunsOnly = !filter.gunsOnly;
            muiSkinPlayButtonSound(false);
        }
        if (retro) {
            muiSkinDrawIndustrialButton(midRect, ui.pixelsPerDp, U"", 0.0f, MuiButtonStyle::AccentBorder, pressed, ui.isFocused("inventory.filter." + std::to_string(static_cast<int>(def.filter))));
        } else {
            muiFillRoundRect(midRect, ui.dp(5.0f), pressed ? theme.buttonPressed : theme.button);
            muiStrokeRoundRect(midRect, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);
        }
        MuiRect textRect = midRect;
        if (midRect.w >= ui.dp(92.0f)) {
            float iconSz = std::min(midRect.h * 0.56f, ui.dp(18.0f));
            float iconX = midRect.x + ui.dp(8.0f) + iconSz * 0.5f;
            muiDrawIcon(def.icon, iconX, midRect.centerY(), iconSz, retro ? pal.phosphorBright : theme.accent);
            textRect = { iconX + iconSz * 0.5f + ui.dp(5.0f), midRect.y, std::max(ui.dp(16.0f), midRect.right() - (iconX + iconSz * 0.5f + ui.dp(9.0f))), midRect.h };
        } else {
            textRect = midRect.inset(ui.dp(6.0f), 0.0f);
        }
        float textSz = muiFitTextSize(label, textRect.w, ui.dp(13.0f), muiMinCjkTextPx(ui, 9.5f));
        muiPushClip(textRect);
        muiDrawTextAligned(label, textRect, textSz, retro ? pal.phosphorBright : theme.buttonText, MuiAlign::Center, MuiAlign::Center);
        muiPopClip();

        if (ui.button("inventory.filter.next", nextRect, U">", MuiButtonStyle::Normal)) {
            cur = (cur + 1) % kCategoryTabCount;
            filter.filter = kCategoryTabs[cur].filter;
            filter.gunsOnly = false;
            muiSkinPlayButtonSound(false);
        }
    }

    // Filters, or the open container with a way back.
    void InventoryScreen::buildHeader(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        crumbRect = MuiRect();

        if (view.container == nullptr) {
            muiItemFilterRow(ui, "inventory.filter", rect, &filter);
            return;
        }

        // Dragging an item of the container over it takes the item out.
        int payload;
        bool target = ui.dragging(&payload) && payload < kPayloadSlotBase;
        crumbRect = rect;

        bool pressed;
        if (ui.touchable("inventory.container", rect, &pressed)) {
            InventoryAction action;
            action.type = InventoryActionType::CloseContainer;
            inventoryQueueAction(action);
        }

        muiFillRoundRect(rect, ui.dp(5.0f), pressed || target ? theme.buttonPressed : theme.button);
        muiStrokeRoundRect(rect, ui.dp(5.0f), ui.dp(target ? 2.0f : 1.0f), target || pressed ? theme.accent : theme.buttonBorder);
        drawFlash(ui, rect, flash.target == FlashTarget::Header);

        float iconSize = rect.h * 0.5f;
        muiDrawIcon(MuiIcon::Back, rect.x + ui.dp(8.0f) + iconSize / 2.0f, rect.centerY(), iconSize, theme.accent);

        // Container name, while dragging - where the item goes.
        Object* owner = target ? view.critter : view.container;
        MuiRect label = { rect.x + iconSize + ui.dp(16.0f), rect.y, rect.w - iconSize - ui.dp(20.0f), rect.h };
        muiPushClip(label);
        muiDrawTextAligned(muiDecodeGameText(objectGetName(owner)), label, ui.dp(tall ? 16.0f : 14.0f), theme.accent, MuiAlign::Start, MuiAlign::Center);
        muiPopClip();
    }

    void InventoryScreen::buildList(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        listRect = rect;
        cells.clear();

        // Items from slots go back here.
        int dragPayload;
        bool dragging = ui.dragging(&dragPayload);
        bool target = dragging && dragPayload >= kPayloadSlotBase;
        Object* dragged = nullptr;
        if (dragging && dragPayload < kPayloadSlotBase && dragPayload < static_cast<int>(items.size())) {
            dragged = items[dragPayload].item;
        }

        if (retro) {
            muiSkinDrawCrtPanel(rect, ui.pixelsPerDp, false);
            if (target) {
                muiStrokeRoundRect(rect, ui.dp(4.0f), ui.dp(2.0f), pal.focusBracket);
            }
        } else {
            muiFillRoundRect(rect, ui.dp(6.0f), pal.crtBg);
            muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(target ? 2.0f : 1.0f), target ? theme.accent : theme.panelBorder);
        }

        float gap = ui.dp(tall ? 6.0f : 5.0f);
        MuiRect area = rect.inset(gap);
        int columns = tall
            ? muiItemColumns(ui, area.w, gap, tall)
            : (compact ? std::max(2, static_cast<int>(std::lround((area.w + gap) / (ui.dp(60.0f) + gap)))) : 4);
        float cell = (area.w - gap * (columns - 1)) / columns;
        listCell = cell;
        int rows = (static_cast<int>(items.size()) + columns - 1) / columns;
        float contentHeight = rows * (cell + gap);

        float offset = ui.scroll("inventory.list", area, contentHeight);
        bool scrolling = ui.isScrolling("inventory.list");
        // Vertical moves scroll only a list that doesn't fit.
        bool scrollable = contentHeight > area.h;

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
            cells.push_back({ touchRect, item });
            ui.mark("inventory.pid." + std::to_string(item->pid), touchRect);

            std::string id = "inventory.list." + std::to_string(index);
            bool pressed;
            bool longPressed;
            bool tapped = ui.touchable(id, touchRect, &pressed, &longPressed);
            bool focused = ui.isFocused(id);
            bool isDragged = ui.dragSource(id, index, !scrollable);

            if (focused && id != lastFocusedId) {
                lastFocusedId = id;
                selected = item;
            }

            if (isDragged) {
                // Placeholder, the item follows the finger.
                muiStrokeRoundRect(cellRect, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);
                continue;
            }

            muiDrawItemCell(ui, cellRect, item, items[index].quantity, pressed || item == selected);
            if (view.container == nullptr && view.critter == gDude) {
                drawItemLockJunkBadge(ui, cellRect, item);
            }
            drawFlash(ui, cellRect, flash.target == FlashTarget::Item && flash.item == item);

            // What dropping the dragged item here does: load ammo, put into
            // the container.
            if (dragged != nullptr && inventoryCanDropOnto(dragged, item)) {
                muiStrokeRoundRect(cellRect, ui.dp(5.0f), ui.dp(2.0f), theme.accent);
                MuiIcon icon = itemGetType(item) == ITEM_TYPE_CONTAINER ? MuiIcon::Inventory : MuiIcon::Reload;
                float iconSize = cell * 0.26f;
                drawDropBadge(ui, cellRect.x + iconSize * 0.9f, cellRect.y + iconSize * 0.9f, iconSize, icon);
            }

            if (focused && ui.interactive() && muiFocusPollUiButton(MuiFocusAction::X)) {
                openActionMenuAt(item, InventorySlot::None, cellRect.centerX(), cellRect.centerY(), false);
            } else if (longPressed && !scrolling) {
                if (focused && gamepadIsActive()) {
                    openActionMenuAt(item, InventorySlot::None, cellRect.centerX(), cellRect.centerY(), true);
                } else {
                    openActionMenu(ui, item, InventorySlot::None, true);
                }
            } else if (tapped && !scrolling) {
                if (focused && gamepadIsActive()) {
                    executeSmartContextAction(view, item, cellRect);
                } else {
                    selected = selected == item ? nullptr : item;
                }
            }
        }
        muiPopClip();
    }

    // Weight of the shown items, "Drop all" of them.
    void InventoryScreen::buildBottom(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();

        // Every filter, "All" too: the bottom always tells what the shown
        // items weigh (the total with what is worn and held is on the right).
        float iconSize = ui.dp(tall ? 20.0f : 15.0f);
        muiDrawIcon(MuiIcon::Weight, rect.x + iconSize / 2.0f + ui.dp(2.0f), rect.centerY(), iconSize, theme.textDim);
        MuiRect weightRect = { rect.x + iconSize + ui.dp(8.0f), rect.y, rect.w * 0.4f, rect.h };
        muiDrawTextAligned(number(muiItemsWeight(items)), weightRect, ui.dp(tall ? 17.0f : 14.0f), theme.textDim, MuiAlign::Start, MuiAlign::Center);

        bool confirming = dropAllTime != 0 && ui.now - dropAllTime < kConfirmMs;
        MuiRect button = { rect.right() - rect.w * 0.55f, rect.y, rect.w * 0.55f, rect.h };
        bool pressed;
        if (ui.touchable("inventory.drop_all", button, &pressed) && !items.empty()) {
            if (confirming) {
                InventoryAction action;
                action.type = InventoryActionType::DropAll;
                for (const MuiListItem& entry : items) {
                    if (!explorationUxIsItemLocked(entry.item)) {
                        action.items.push_back(entry.item);
                    }
                }
                if (action.items.empty()) {
                    soundPlayFile("iisxxxx1");
                    muiNotify(muiText(1619, "Protected last/equipped locked item"), MuiNoticeKind::Warning);
                } else {
                    inventoryQueueAction(action);
                }
                dropAllTime = 0;
                confirming = false;
            } else {
                dropAllTime = ui.now;
                confirming = true;
            }
        }

        bool dropFocused = ui.isFocused("inventory.drop_all");
        const MuiThemePalette& pal = muiSkinPalette();
        MuiColor fill = confirming ? pal.dangerFill : (pressed ? theme.buttonPressed : theme.button);
        MuiColor color = confirming ? pal.dangerFg : theme.accent;
        float btnTextPx = std::max(ui.dp(tall ? 14.0f : 12.0f), muiMinCjkTextPx(ui, 11.0f));
        if (muiSkinIsRetroTheme()) {
            muiSkinDrawIndustrialButton(button, ui.pixelsPerDp, muiDecodeGameText(confirming ? muiText(kTextSure, "SURE?") : muiText(kTextDropAll, "DROP ALL")), btnTextPx, confirming ? MuiButtonStyle::Danger : MuiButtonStyle::Normal, pressed, dropFocused);
        } else {
            muiFillRoundRect(button, ui.dp(6.0f), fill);
            muiStrokeRoundRect(button, ui.dp(6.0f), ui.dp(1.0f), dropFocused ? pal.focusBracket : (confirming ? pal.dangerBorder : theme.buttonBorder));
            const char* label = confirming ? muiText(kTextSure, "SURE?") : muiText(kTextDropAll, "DROP ALL");
            MuiRect labelRect = button.inset(ui.dp(4.0f), 0.0f);
            muiPushClip(labelRect);
            muiDrawTextAligned(muiDecodeGameText(label), labelRect, std::max(ui.dp(tall ? 15.0f : 12.0f), btnTextPx), color, MuiAlign::Center, MuiAlign::Center);
            muiPopClip();
        }
    }

    void InventoryScreen::buildLoadoutBar(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        const int kNameIds[3] = { 1596, 1597, 1598 };
        const char* kFallbacks[3] = { "Combat", "Speech", "Tech" };
        bool grid2x2 = rect.w < ui.dp(220.0f) && rect.h > muiMinTouchPx(ui, 36.0f) * 1.5f;
        float gap = ui.dp(3.0f);
        float btnW = grid2x2 ? (rect.w - gap) * 0.5f : (rect.w - gap * 3.0f) / 4.0f;
        float btnH = grid2x2 ? (rect.h - gap) * 0.5f : rect.h;
        float btnPad = (compact && !grid2x2) ? ui.dp(4.0f) : ui.dp(6.0f);
        float minTxt = muiMinCjkTextPx(ui, 9.5f);
        int activeIdx = std::clamp(settings.handheld.active_loadout, 0, 2);

        if (loadoutSaveMode) {
            float bannerH = ui.dp(16.0f);
            MuiRect stripBox = { rect.x, rect.y - bannerH, rect.w, rect.h + bannerH };
            MuiRect bannerRect = { stripBox.x + ui.dp(4.0f), stripBox.y, stripBox.w - ui.dp(8.0f), bannerH };
            muiFillRoundRect(stripBox.inset(-ui.dp(2.0f)), ui.dp(4.0f), pal.crtBg.withAlpha(220));
            muiStrokeRoundRect(stripBox.inset(-ui.dp(2.0f)), ui.dp(4.0f), ui.dp(1.8f), pal.focusBracket);
            std::u32string prompt = muiDecodeGameText(muiText(1616, "Save to slot:"));
            muiDrawTextAligned(prompt, bannerRect, muiFitTextSize(prompt, bannerRect.w, ui.dp(10.5f), ui.dp(8.0f)), pal.warningAccent, MuiAlign::Start, MuiAlign::Center);
        }

        for (int i = 0; i < 3; i++) {
            MuiRect r = grid2x2
                ? MuiRect { rect.x + (i % 2) * (btnW + gap), rect.y + (i / 2) * (btnH + gap), btnW, btnH }
                : MuiRect { rect.x + i * (btnW + gap), rect.y, btnW, btnH };
            HandheldLoadoutSlot preset = explorationUxGetLoadoutSlot(i);
            std::u32string lbl = muiDecodeGameText(muiText(kNameIds[i], kFallbacks[i]));
            if (!preset.isEmpty()) {
                lbl = U"•" + lbl;
            }
            std::string btnId = "inv.loadout." + std::to_string(i);
            bool pressed = false;
            bool longPressed = false;
            bool tapped = ui.touchable(btnId, r, &pressed, &longPressed);
            bool focused = ui.isFocused(btnId);

            MuiButtonStyle style = loadoutSaveMode
                ? MuiButtonStyle::AccentBorder
                : (i == activeIdx ? MuiButtonStyle::Primary : MuiButtonStyle::Normal);
            float textSize = muiFitTextSize(lbl, std::max(0.0f, r.w - btnPad), ui.dp(theme.buttonTextSize), compact ? minTxt : ui.dp(9.0f));
            if (retro) {
                muiSkinDrawIndustrialButton(r, ui.pixelsPerDp, lbl, textSize, style, pressed, focused);
            } else {
                bool primary = style == MuiButtonStyle::Primary;
                MuiColor fill = pressed ? theme.buttonPressed : (primary ? theme.buttonPrimary : theme.button);
                MuiColor textColor = primary && !pressed ? theme.buttonPrimaryText : (style == MuiButtonStyle::AccentBorder ? theme.accent : theme.buttonText);
                MuiColor border = pressed || style == MuiButtonStyle::AccentBorder ? theme.accent : theme.buttonBorder;
                muiFillRoundRect(r, ui.dp(theme.radius), fill);
                muiStrokeRoundRect(r, ui.dp(theme.radius), ui.dp(theme.borderWidth), focused ? pal.focusBracket : border);
                muiPushClip(r.inset(ui.dp(2.0f)));
                muiDrawTextAligned(lbl, r, textSize, textColor, MuiAlign::Center, MuiAlign::Center);
                muiPopClip();
                if (focused) {
                    ui.drawFocusBrackets(r);
                }
            }

            if (longPressed) {
                _gsound_med_butt_press(-1, 0);
                gamepadRumble(0.25f, 0.5f, 45);
                explorationUxSaveLoadoutSlot(i, view.armor, view.leftHand, view.rightHand);
                loadoutSaveMode = false;
                char msg[192];
                snprintf(msg, sizeof(msg), muiText(1600, "Saved to [%s] preset"), muiText(kNameIds[i], kFallbacks[i]));
                muiNotify(msg, MuiNoticeKind::Log);
            } else if (tapped) {
                _gsound_med_butt_press(-1, 0);
                if (loadoutSaveMode) {
                    explorationUxSaveLoadoutSlot(i, view.armor, view.leftHand, view.rightHand);
                    loadoutSaveMode = false;
                    char msg[192];
                    snprintf(msg, sizeof(msg), muiText(1600, "Saved to [%s] preset"), muiText(kNameIds[i], kFallbacks[i]));
                    muiNotify(msg, MuiNoticeKind::Log);
                } else {
                    settings.handheld.active_loadout = i;
                    settingsSave();
                    if (preset.isEmpty()) {
                        explorationUxSaveLoadoutSlot(i, view.armor, view.leftHand, view.rightHand);
                        muiNotify(muiText(1602, "Preset empty (saved current gear)"), MuiNoticeKind::Log);
                    } else {
                        InventoryAction act;
                        act.type = InventoryActionType::ApplyLoadout;
                        act.x = i;
                        inventoryQueueAction(act);
                        char msg[192];
                        snprintf(msg, sizeof(msg), muiText(1601, "Equipped [%s] preset"), muiText(kNameIds[i], kFallbacks[i]));
                        muiNotify(msg, MuiNoticeKind::Log);
                    }
                }
            }
        }

        MuiRect saveRect = grid2x2
            ? MuiRect { rect.x + btnW + gap, rect.y + btnH + gap, rect.right() - (rect.x + btnW + gap), btnH }
            : MuiRect { rect.x + 3 * (btnW + gap), rect.y, rect.right() - (rect.x + 3 * (btnW + gap)), rect.h };
        std::u32string saveLbl = loadoutSaveMode
            ? muiDecodeGameText(muiText(1617, "Cancel Save"))
            : muiDecodeGameText(muiText(1599, "Save Set"));
        bool savePressed = false;
        bool saveTapped = ui.touchable("inv.loadout.save", saveRect, &savePressed);
        bool saveFocused = ui.isFocused("inv.loadout.save");
        MuiButtonStyle saveStyle = loadoutSaveMode ? MuiButtonStyle::Danger : MuiButtonStyle::Normal;
        float saveTextSize = muiFitTextSize(saveLbl, std::max(0.0f, saveRect.w - btnPad), ui.dp(theme.buttonTextSize), compact ? minTxt : ui.dp(9.0f));
        if (retro) {
            muiSkinDrawIndustrialButton(saveRect, ui.pixelsPerDp, saveLbl, saveTextSize, saveStyle, savePressed, saveFocused);
        } else {
            MuiColor fill = savePressed ? theme.buttonPressed : (loadoutSaveMode ? pal.dangerFill : theme.button);
            MuiColor textCol = loadoutSaveMode ? pal.dangerFg : theme.buttonText;
            MuiColor border = savePressed ? theme.accent : (loadoutSaveMode ? pal.dangerBorder : theme.buttonBorder);
            muiFillRoundRect(saveRect, ui.dp(theme.radius), fill);
            muiStrokeRoundRect(saveRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), saveFocused ? pal.focusBracket : border);
            muiPushClip(saveRect.inset(ui.dp(2.0f)));
            muiDrawTextAligned(saveLbl, saveRect, saveTextSize, textCol, MuiAlign::Center, MuiAlign::Center);
            muiPopClip();
            if (saveFocused) {
                ui.drawFocusBrackets(saveRect);
            }
        }
        if (saveTapped) {
            _gsound_med_butt_press(-1, 0);
            loadoutSaveMode = !loadoutSaveMode;
        }
    }

    // Center column (28%): hero dynamic preview + Rotate button + optional 3-Loadout bar + Armor / Left / Right large slots.
    void InventoryScreen::buildCharacter(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        bool retro = muiSkinIsRetroTheme();
        if (retro) {
            muiSkinDrawMetalPanel(rect, ui.pixelsPerDp, true, false);
        } else if (compact) {
            ui.panel(rect);
        }
        MuiRect inner = (retro || compact) ? rect.inset(ui.dp(6.0f)) : rect;
        float gap = ui.dp(5.0f);
        bool showLoadouts = settings.handheld.loadout_presets_enabled && view.container == nullptr && view.critter == gDude;
        if (!showLoadouts) {
            loadoutSaveMode = false;
        }

        bool cornerRotate = compact;
        float touchH = muiMinTouchPx(ui, 36.0f);
        float rotateH = cornerRotate ? 0.0f : ui.dp(24.0f);
        float saveBannerH = (showLoadouts && loadoutSaveMode) ? ui.dp(16.0f) : 0.0f;
        bool singleRowLoadout = compact && inner.h < ui.dp(255.0f);
        bool grid2x2 = compact && inner.w < ui.dp(200.0f) && !singleRowLoadout;
        float loadoutH = !showLoadouts ? 0.0f : (grid2x2 ? touchH * 2.0f + ui.dp(3.0f) : (compact ? touchH : ui.dp(30.0f)));
        float figureH = singleRowLoadout
            ? std::max(ui.dp(46.0f), std::floor(inner.h * (showLoadouts ? 0.24f : 0.44f)) - saveBannerH)
            : std::max(ui.dp(64.0f), std::floor(inner.h * (showLoadouts ? (grid2x2 ? 0.30f : 0.36f) : 0.44f)) - saveBannerH);
        if (grid2x2 && showLoadouts) {
            float estSlotsAvail = inner.h - figureH - loadoutH - saveBannerH - gap * 2.0f;
            if (estSlotsAvail < ui.dp(86.0f)) {
                grid2x2 = false;
                singleRowLoadout = true;
                loadoutH = touchH;
                figureH = std::max(ui.dp(46.0f), std::floor(inner.h * 0.24f) - saveBannerH);
            }
        }
        MuiRect figure = { inner.x, inner.y, inner.w, figureH };

        if (cornerRotate) {
            buildFigure(ui, view, figure);
            float rotSz = std::min(touchH, figure.h * 0.55f);
            MuiRect rotRect = { figure.right() - rotSz - ui.dp(4.0f), figure.y + ui.dp(4.0f), rotSz, rotSz };
            if (ui.button("inventory.rotate", rotRect, U"", MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                inventorySetBodyRotation(view.bodyRotation + 1);
            }
            MuiColor iconCol = muiSkinIsRetroTheme() ? muiSkinPalette().phosphorBright : muiTheme().text;
            muiDrawIcon(MuiIcon::Rotate, rotRect.centerX(), rotRect.centerY(), rotSz * 0.56f, iconCol);
        } else {
            buildFigure(ui, view, figure);
            MuiRect rotRect = { inner.x, figure.bottom() + ui.dp(4.0f), inner.w, rotateH };
            std::u32string rotLabel = muiDecodeGameText(muiText(kTextRotateHero, "Rotate Hero"));
            if (ui.button("inventory.rotate", rotRect, rotLabel, MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                inventorySetBodyRotation(view.bodyRotation + 1);
            }
        }

        float slotsY = (cornerRotate ? figure.bottom() : (figure.bottom() + ui.dp(4.0f) + rotateH)) + gap;
        if (showLoadouts) {
            MuiRect loadoutRect = { inner.x, slotsY + saveBannerH, inner.w, loadoutH };
            buildLoadoutBar(ui, view, loadoutRect);
            slotsY = loadoutRect.bottom() + gap;
        }

        // Armor slot centered or top-full, Left & Right hands below it.
        float availH = inner.bottom() - slotsY;
        float rowH = (availH - gap) * 0.5f;
        float handW = (inner.w - gap) * 0.5f;
        float armorW = std::min(inner.w * 0.64f, rowH * 1.35f);
        MuiRect armor = { inner.centerX() - armorW * 0.5f, slotsY, armorW, rowH };
        MuiRect leftHand = { inner.x, armor.bottom() + gap, handW, inner.bottom() - (armor.bottom() + gap) };
        MuiRect rightHand = { inner.right() - handW, leftHand.y, handW, leftHand.h };
        buildSlot(ui, view, InventorySlot::Armor, view.armor, armor, false);
        buildSlot(ui, view, InventorySlot::LeftHand, view.leftHand, leftHand, view.activeHand == HAND_LEFT);
        buildSlot(ui, view, InventorySlot::RightHand, view.rightHand, rightHand, view.activeHand == HAND_RIGHT);
    }

    // Tall layout: the figure on the left; armor and the stats over the two
    // hands, each above its weapon's column of the summary.
    void InventoryScreen::buildCharacterTall(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        float gap = ui.dp(8.0f);
        bool showLoadouts = settings.handheld.loadout_presets_enabled && view.container == nullptr && view.critter == gDude;
        if (!showLoadouts) {
            loadoutSaveMode = false;
        }
        float leftW = std::floor(rect.w * 0.372f);
        float saveBannerH = (showLoadouts && loadoutSaveMode) ? ui.dp(16.0f) : 0.0f;
        float minLoadoutRowH = std::max(ui.dp(36.0f), muiMinTouchPx(ui, 36.0f));
        bool loadout2x2 = showLoadouts && leftW < ui.dp(220.0f) && rect.h >= minLoadoutRowH * 2.0f + saveBannerH + ui.dp(90.0f);
        float loadoutH = !showLoadouts ? 0.0f
            : (loadout2x2 ? minLoadoutRowH * 2.0f + ui.dp(3.0f) : std::max(ui.dp(38.0f), muiMinTouchPx(ui, 38.0f)));

        MuiRect figure = { rect.x, rect.y, leftW, rect.h - (showLoadouts ? loadoutH + saveBannerH + ui.dp(5.0f) : 0.0f) };
        buildFigure(ui, view, figure);
        if (showLoadouts) {
            buildLoadoutBar(ui, view, { rect.x, figure.bottom() + saveBannerH + ui.dp(5.0f), leftW, loadoutH });
        }

        MuiRect grid = { figure.right() + gap, rect.y, rect.right() - figure.right() - gap, rect.h };
        float cellWidth = (grid.w - gap) / 2.0f;
        float cellHeight = (grid.h - gap) / 2.0f;
        MuiRect armor = { grid.x, grid.y, cellWidth, cellHeight };
        buildSlot(ui, view, InventorySlot::Armor, view.armor, armor, false);

        float lineHeight = std::min(ui.dp(32.0f), (armor.h - ui.dp(4.0f)) / 3.0f);
        float statsX = armor.right() + gap + ui.dp(6.0f);
        buildStats(ui, view, statsX, armor.centerY() - lineHeight * 1.5f, grid.right() - statsX, armor.bottom(), lineHeight, ui.dp(20.0f), ui.dp(17.0f), ui.dp(10.0f));

        MuiRect leftHand = { grid.x, armor.bottom() + gap, cellWidth, cellHeight };
        MuiRect rightHand = { grid.right() - cellWidth, leftHand.y, cellWidth, cellHeight };
        buildSlot(ui, view, InventorySlot::LeftHand, view.leftHand, leftHand, view.activeHand == HAND_LEFT);
        buildSlot(ui, view, InventorySlot::RightHand, view.rightHand, rightHand, view.activeHand == HAND_RIGHT);
    }

    // The character turned by a swipe over it, a target for using items on
    // it.
    void InventoryScreen::buildFigure(MuiContext& ui, const InventoryView& view, const MuiRect& figure)
    {
        const MuiTheme& theme = muiTheme();
        figureRect = figure;
        muiFillRoundRect(figure, ui.dp(6.0f), kListBackground);
        muiStrokeRoundRect(figure, ui.dp(6.0f), ui.dp(1.0f), theme.panelBorder);

        // Horizontal swipe turns the character the same way, tap shows the
        // character summary again.
        bool figurePressed;
        bool figureTapped = ui.touchable("inventory.figure", figure, &figurePressed);
        if (figurePressed && !turning && !figureHeld) {
            figureHeld = true;
            turnStartX = ui.pointerX();
            turnStartRotation = view.bodyRotation;
        }

        if (figureHeld) {
            float dx = ui.pointerX() - turnStartX;
            if (std::fabs(dx) > ui.dp(muiTheme().touchSlop)) {
                turning = true;
            }
            if (turning) {
                // Swipe to the right turns the front of the figure to the
                // right (rotations go clockwise).
                int steps = static_cast<int>(std::lround(dx / ui.dp(kTurnStepDp)));
                inventorySetBodyRotation(turnStartRotation - steps);
            }
            if (!ui.pointerDown()) {
                figureHeld = false;
            }
        } else if (!ui.pointerDown()) {
            turning = false;
        }

        if (figureTapped && !turning) {
            selected = nullptr;
        }

        // Turn hint under the feet.
        float turnSize = std::min(figure.w * 0.55f, figure.h * 0.45f);
        float turnHeight = turnSize * 0.3f;
        // The ellipse + arrowheads extend up to ~0.16 of the icon below its center.
        drawTurnHint(figure.centerX(), figure.bottom() - ui.dp(10.0f) - turnSize * 0.16f, turnSize, ui.dp(1.8f), turning ? theme.accent : theme.textDim);

        // One scale for all directions (fits the tallest), so the figure
        // keeps its size while turning; wide frames (spear) may cross the
        // frame.
        int maxHeight = 0;
        for (int rotation = 0; rotation < 6; rotation++) {
            int frameWidth;
            int frameHeight;
            if (muiArtTexture(view.bodyFrmId, 0, &frameWidth, &frameHeight, rotation) != nullptr) {
                maxHeight = std::max(maxHeight, frameHeight);
            }
        }

        int width;
        int height;
        SDL_Texture* texture = muiArtTexture(view.bodyFrmId, 0, &width, &height, view.bodyRotation);
        if (texture != nullptr && maxHeight > 0) {
            MuiRect area = figure.inset(ui.dp(6.0f));
            area.h -= turnHeight;
            float scale = area.h / maxHeight;
            if (scale >= 1.0f) {
                scale = std::floor(scale);
            }
            float w = width * scale;
            float h = height * scale;
            muiDrawTexture(texture, { area.centerX() - w / 2.0f, area.centerY() - h / 2.0f, w, h });
        }

        InventorySlot draggedSlot;
        Object* dragged = draggedItem(ui, view, &draggedSlot);
        if (view.container == nullptr && view.critter == gDude && inventoryCanUseOnSelf(dragged)) {
            muiStrokeRoundRect(figure.inset(-ui.dp(2.0f)), ui.dp(8.0f), ui.dp(2.0f), theme.accent);
            // As big as on list items, whatever the figure's size.
            float iconSize = listCell > 0.0f ? listCell * 0.26f : ui.dp(18.0f);
            drawDropBadge(ui, figure.x + iconSize * 0.9f, figure.y + iconSize * 0.9f, iconSize, MuiIcon::Use);
        }

        drawFlash(ui, figure, flash.target == FlashTarget::Figure);
    }

    // Hit points, armor class, weight: lines from [y] while they fit above
    // [bottom].
    void InventoryScreen::buildStats(MuiContext& ui, const InventoryView& view, float x, float y, float width, float bottom, float lineHeight, float iconSize, float textSize, float iconGap)
    {
        const MuiTheme& theme = muiTheme();
        InventorySummary summary;
        if (!inventoryGetSummary(&summary)) {
            return;
        }

        struct Stat {
            MuiIcon icon;
            std::u32string value;
            MuiColor color;
        };
        const Stat stats[3] = {
            { MuiIcon::HitPoints, trimmed(summary.defense[0].value), theme.text },
            { MuiIcon::FilterArmor, trimmed(summary.defense[1].value), theme.text },
            { MuiIcon::Weight, number(view.weight) + U"/" + number(view.carryWeight), summary.encumbered ? kEncumbered : theme.text },
        };
        for (const Stat& stat : stats) {
            if (y + lineHeight > bottom) {
                break;
            }
            muiDrawIcon(stat.icon, x + iconSize / 2.0f, y + lineHeight / 2.0f, iconSize, theme.accent);
            muiDrawTextAligned(stat.value, { x + iconSize + iconGap, y, width, lineHeight }, textSize, stat.color, MuiAlign::Start, MuiAlign::Center);
            y += lineHeight;
        }
    }

    void InventoryScreen::buildSlot(MuiContext& ui, const InventoryView& view, InventorySlot slot, Object* item, const MuiRect& rect, bool active)
    {
        const MuiTheme& theme = muiTheme();
        int slotIndex = static_cast<int>(slot) - 1;
        slotRects[slotIndex] = rect;

        std::string id = slotIndex == 2 ? "inventory.slot.armor" : (slotIndex == 0 ? "inventory.slot.left" : "inventory.slot.right");

        // Can the dragged item go here?
        InventorySlot draggedSlot;
        Object* dragged = draggedItem(ui, view, &draggedSlot);
        bool target = false;
        if (dragged != nullptr && draggedSlot != slot) {
            target = slot == InventorySlot::Armor
                ? itemGetType(dragged) == ITEM_TYPE_ARMOR
                : true;
        }

        bool pressed = false;
        bool longPressed = false;
        bool tapped = false;
        bool isDragged = false;
        if (item != nullptr) {
            tapped = ui.touchable(id, rect, &pressed, &longPressed);
            isDragged = ui.dragSource(id, kPayloadSlotBase + static_cast<int>(slot), true);
        } else {
            ui.mark(id, rect);
        }

        bool focused = ui.isFocused(id);
        if (focused && id != lastFocusedId) {
            lastFocusedId = id;
            selected = item;
        }

        if (isDragged || item == nullptr) {
            const MuiThemePalette& pal = muiSkinPalette();
            if (muiSkinIsRetroTheme()) {
                muiSkinDrawCrtPanel(rect, ui.pixelsPerDp, false);
            } else {
                muiFillRoundRect(rect, ui.dp(5.0f), theme.button);
                muiStrokeRoundRect(rect, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);
            }
            MuiIcon icon = slot == InventorySlot::Armor ? MuiIcon::FilterArmor : MuiIcon::Use;
            muiDrawIcon(icon, rect.centerX(), rect.centerY(), std::min(rect.w, rect.h) * 0.34f, muiSkinIsRetroTheme() ? pal.phosphorDim : theme.buttonBorder);
        } else {
            muiDrawItemCell(ui, rect, item, 1, pressed || item == selected);
            if (view.container == nullptr && view.critter == gDude) {
                drawItemLockJunkBadge(ui, rect, item);
            }

            // Loaded rounds over the art at the bottom right (it keeps its
            // size), in a row: the loaded ammo's art, the count (empty red)
            // with the magazine's size small.
            int capacity = itemGetType(item) == ITEM_TYPE_WEAPON ? ammoGetCapacity(item) : 0;
            if (capacity > 0) {
                int quantity = ammoGetQuantity(item);
                std::u32string count = number(quantity);
                std::u32string size = U"/" + number(capacity);
                float countSize = ui.dp(20.0f);
                float sizeSize = ui.dp(12.0f);
                float countWidth = muiTextWidth(count, countSize);
                float sizeWidth = muiTextWidth(size, sizeSize);
                float lineHeight = muiLineHeight(countSize);
                float right = rect.right() - ui.dp(6.0f);
                float top = rect.bottom() - ui.dp(4.0f) - lineHeight;
                MuiRect sizeRect = { right - sizeWidth, top + ui.dp(3.0f), sizeWidth, lineHeight };
                MuiRect countRect = { sizeRect.x - countWidth, top, countWidth, lineHeight };

                ProtoId ammoPid = weaponGetAmmoTypeProtoId(item);
                Proto* proto;
                if (ammoPid.valid() && protoGetProto(ammoPid, &proto) != -1) {
                    int width;
                    int height;
                    SDL_Texture* texture = muiArtTexture(FrmId(proto->item.inventoryFid), 0, &width, &height);
                    if (texture != nullptr) {
                        float artWidth = ui.dp(25.0f);
                        float artHeight = ui.dp(16.0f);
                        MuiRect box = { countRect.x - ui.dp(4.0f) - artWidth, countRect.centerY() - artHeight / 2.0f, artWidth, artHeight };
                        MuiRect art = muiFitRect(box, static_cast<float>(width), static_cast<float>(height));
                        // Next to the count, not in the middle of the box.
                        art.x = box.right() - art.w;
                        muiDrawTexture(texture, art);
                    }
                }

                MuiColor countColor = quantity == 0 ? kAmmoEmpty : theme.text;
                float shadow = ui.dp(1.0f);
                for (float offset : { shadow, 0.0f }) {
                    bool isShadow = offset > 0.0f;
                    muiDrawTextAligned(count, { countRect.x + offset, countRect.y + offset, countRect.w, countRect.h }, countSize, isShadow ? muiRgb(0x000000, 200) : countColor, MuiAlign::Start, MuiAlign::Center);
                    muiDrawTextAligned(size, { sizeRect.x + offset, sizeRect.y + offset, sizeRect.w, sizeRect.h }, sizeSize, isShadow ? muiRgb(0x000000, 200) : theme.textDim, MuiAlign::Start, MuiAlign::Center);
                }
            }
        }

        // Ammo onto the weapon in the hand loads it, an item into the bag in
        // it goes in: the badge as on list items, over the active dot.
        bool onto = target && item != nullptr && inventoryCanDropOnto(dragged, item);
        if (active) {
            muiStrokeRoundRect(rect, ui.dp(5.0f), ui.dp(2.0f), theme.accent);
            if (!onto) {
                muiFillCircle(rect.x + ui.dp(8.0f), rect.y + ui.dp(8.0f), ui.dp(3.0f), theme.accent);
            }
        }

        drawFlash(ui, rect, (flash.target == FlashTarget::Slot && flash.slot == slot) || (flash.target == FlashTarget::Item && item != nullptr && flash.item == item));

        // Target: loading ammo or putting into a container in the hand is
        // shown like on list items.
        if (target) {
            muiStrokeRoundRect(rect.inset(-ui.dp(2.0f)), ui.dp(6.0f), ui.dp(2.0f), onto ? theme.accent : theme.buttonPrimary);
            if (onto) {
                float iconSize = (listCell > 0.0f ? listCell : rect.w) * 0.26f;
                MuiIcon icon = itemGetType(item) == ITEM_TYPE_CONTAINER ? MuiIcon::Inventory : MuiIcon::Reload;
                drawDropBadge(ui, rect.x + iconSize * 0.9f, rect.y + iconSize * 0.9f, iconSize, icon);
            }
        }

        if (focused && item != nullptr && ui.interactive() && muiFocusPollUiButton(MuiFocusAction::X)) {
            openActionMenuAt(item, slot, rect.centerX(), rect.centerY(), false);
        } else if (longPressed) {
            if (focused && gamepadIsActive() && item != nullptr) {
                openActionMenuAt(item, slot, rect.centerX(), rect.centerY(), true);
            } else {
                openActionMenu(ui, item, slot, true);
            }
        } else if (tapped) {
            if (focused && gamepadIsActive() && item != nullptr) {
                // Gamepad A on an equipped slot unequips back to backpack.
                muiSkinPlayButtonSound(false);
                move(item, slot, InventoryDropTarget::Backpack, nullptr);
            } else {
                selected = selected == item ? nullptr : item;
            }
        }
    }

    void InventoryScreen::buildLedBar(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        if (retro) {
            muiSkinDrawMetalPanel(rect, ui.pixelsPerDp, true, false);
        } else {
            ui.panel(rect);
        }

        MuiRect inner = rect.inset(ui.dp(6.0f), ui.dp(4.0f));
        float gap = ui.dp(6.0f);
        float cellW = (inner.w - gap * 2.0f) / 3.0f;

        int ac = std::max(0, critterGetStat(view.critter, STAT_ARMOR_CLASS));
        int caps = itemGetTotalCaps(view.critter);
        bool overWeight = view.weight > view.carryWeight;

        struct LedCell {
            const char* label;
            std::string value;
            bool red;
        };
        const LedCell cellsLed[3] = {
            { "WT", std::to_string(view.weight) + "/" + std::to_string(view.carryWeight), overWeight },
            { "AC", std::to_string(ac), false },
            { "CAPS", std::to_string(caps), false },
        };

        float labelH = ui.dp(11.0f);
        for (int i = 0; i < 3; i++) {
            MuiRect cell = { inner.x + i * (cellW + gap), inner.y, cellW, inner.h };
            MuiRect lblRect = { cell.x, cell.y, cell.w, labelH };
            MuiRect ledRect = { cell.x, cell.y + labelH + ui.dp(1.0f), cell.w, std::max(cell.h - labelH - ui.dp(1.0f), ui.dp(12.0f)) };
            muiDrawTextAligned(muiDecodeUtf8(cellsLed[i].label), lblRect, ui.dp(9.5f), retro ? pal.warningAccent : muiTheme().textDim, MuiAlign::Center, MuiAlign::Center);
            muiSkinDrawLedNumber(ledRect, ui.pixelsPerDp, cellsLed[i].value, cellsLed[i].red);
        }
    }

    // Character summary as the game shows it, or the chosen item. While
    // dragging it's where items are dropped on the ground.
    void InventoryScreen::buildInfo(MuiContext& ui, const InventoryView& view, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();

        float ledBarH = !tall ? ui.dp(46.0f) : 0.0f;
        float ledGap = !tall ? ui.dp(6.0f) : 0.0f;
        MuiRect topRect = { rect.x, rect.y, rect.w, rect.h - ledBarH - ledGap };
        infoRect = topRect;

        if (ui.dragging(nullptr)) {
            muiFillRoundRect(topRect, ui.dp(6.0f), kDropZone);
            muiStrokeRoundRect(topRect, ui.dp(6.0f), ui.dp(2.0f), pal.warningAccent);
            float iconSize = ui.dp(34.0f);
            muiDrawIcon(MuiIcon::Drop, topRect.centerX(), topRect.centerY() - iconSize * 0.4f, iconSize, pal.warningAccent);
            MuiRect label = { topRect.x, topRect.centerY() + iconSize * 0.4f, topRect.w, muiLineHeight(ui.dp(14.0f)) };
            muiDrawTextAligned(muiDecodeGameText(muiText(kTextDrop, "Drop")), label, ui.dp(14.0f), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
            if (!tall) {
                buildLedBar(ui, view, { rect.x, topRect.bottom() + ledGap, rect.w, ledBarH });
            }
            return;
        }

        if (retro) {
            muiSkinDrawMetalPanel(topRect, ui.pixelsPerDp, true, false);
            muiSkinDrawCrtPanel(topRect.inset(ui.dp(5.0f)), ui.pixelsPerDp, true);
        } else {
            ui.panel(topRect);
        }
        ui.mark("inventory.info", topRect);

        // Examining runs scripts, only when the item or its state changes.
        if (selected != nullptr) {
            std::string key = std::to_string(reinterpret_cast<uintptr_t>(selected))
                + ":" + std::to_string(itemGetType(selected) == ITEM_TYPE_WEAPON ? ammoGetQuantity(selected) : 0)
                + ":" + std::to_string(reinterpret_cast<uintptr_t>(view.leftHand))
                + ":" + std::to_string(reinterpret_cast<uintptr_t>(view.rightHand))
                + ":" + std::to_string(reinterpret_cast<uintptr_t>(view.armor));
            if (key != infoKey) {
                infoKey = key;
                inventoryGetItemInfo(selected, &info);
            }
        } else {
            infoKey.clear();
        }

        bool showQuickActions = selected != nullptr
            && view.container == nullptr
            && view.critter == gDude
            && (selected->pid & 0xFFFFFF) > 0
            && (settings.handheld.item_lock_junk || settings.handheld.custom_wheel_slots);
        float touchH = muiMinTouchPx(ui, 36.0f);
        float quickRowH = showQuickActions ? (compact ? touchH : ui.dp(30.0f)) : 0.0f;
        float quickRowGap = showQuickActions ? ui.dp(5.0f) : 0.0f;
        float actionBtnH = selected != nullptr ? (compact ? touchH : ui.dp(tall ? 34.0f : 32.0f)) : 0.0f;
        float actionGap = selected != nullptr ? ui.dp(5.0f) : 0.0f;
        MuiRect content = tall ? topRect.inset(ui.dp(18.0f), ui.dp(14.0f)) : topRect.inset(ui.dp(12.0f), ui.dp(10.0f));
        content.h = std::max(content.h - quickRowH - quickRowGap - actionBtnH - actionGap, ui.dp(24.0f));

        // Measure (the tall layout's rows spaced out if it all fits), scroll,
        // draw.
        auto measure = [&]() {
            float height = 0.0f;
            if (selected != nullptr) {
                buildItemInfo(ui, view, content, &height, false);
            } else {
                buildSummary(ui, content, &height, false);
            }
            return height;
        };
        float height = 0.0f;
        for (float step : kInfoRowSteps) {
            infoRowDp = tall ? step : 0.0f;
            height = measure();
            if (height <= content.h || infoRowDp == 0.0f) {
                break;
            }
        }

        std::string scrollId = selected != nullptr ? "inventory.info.item" : "inventory.info.summary";
        float offset = ui.scroll(scrollId, content, height);

        muiPushClip(content);
        float y = content.y - offset;
        if (selected != nullptr) {
            buildItemInfo(ui, view, content, &y, true);
        } else {
            buildSummary(ui, content, &y, true);
        }
        muiPopClip();

        float bottomY = content.bottom();
        if (showQuickActions) {
            bottomY += quickRowGap;
            MuiRect rowRect = { content.x, bottomY, content.w, quickRowH };
            float btnGap = ui.dp(4.0f);
            bool hasLockJunk = settings.handheld.item_lock_junk;
            bool hasPin = settings.handheld.custom_wheel_slots;
            int btnCount = (hasLockJunk ? 2 : 0) + (hasPin ? 1 : 0);
            float btnW = (rowRect.w - btnGap * (btnCount - 1)) / btnCount;
            float curX = rowRect.x;

            if (hasLockJunk) {
                bool locked = explorationUxIsItemLocked(selected);
                bool junk = !locked && explorationUxIsItemJunk(selected);
                std::u32string lockLbl = muiDecodeGameText(muiText(locked ? 1579 : 1578, locked ? "Locked" : "Lock Item"));
                std::u32string junkLbl = muiDecodeGameText(muiText(junk ? 1581 : 1580, junk ? "Junked" : "Mark Junk"));
                MuiRect lockRect = { curX, rowRect.y, btnW, rowRect.h };
                curX += btnW + btnGap;
                MuiRect junkRect = { curX, rowRect.y, btnW, rowRect.h };
                curX += btnW + btnGap;

                if (ui.button("inv.toggle_lock", lockRect, lockLbl, locked ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                    _gsound_med_butt_press(-1, 0);
                    bool nowLocked = explorationUxToggleItemLock(selected);
                    muiNotify(muiText(nowLocked ? 1583 : 1584, nowLocked ? "Item locked" : "Item unlocked"), MuiNoticeKind::Log);
                }
                if (ui.button("inv.toggle_junk", junkRect, junkLbl, junk ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                    JunkToggleResult res = explorationUxToggleItemJunk(selected);
                    if (res == JunkToggleResult::RejectedMoney) {
                        soundPlayFile("iisxxxx1");
                        muiNotify(muiText(1587, "Bottle caps cannot be marked as junk"), MuiNoticeKind::Warning);
                    } else {
                        _gsound_med_butt_press(-1, 0);
                        bool nowJunk = (res == JunkToggleResult::Marked);
                        muiNotify(muiText(nowJunk ? 1585 : 1586, nowJunk ? "Marked as junk" : "Removed junk mark"), MuiNoticeKind::Log);
                    }
                }
            }

            if (hasPin) {
                int rawPid = selected->pid & 0xFFFFFF;
                bool pinned = explorationUxIsPidPinnedToWheel(rawPid);
                std::u32string pinLbl = muiDecodeGameText(muiText(pinned ? 1621 : 1620, pinned ? "Pinned" : "Pin Wheel"));
                MuiRect pinRect = { curX, rowRect.y, rowRect.right() - curX, rowRect.h };
                if (ui.button("inv.pin_wheel", pinRect, pinLbl, pinned ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                    _gsound_med_butt_press(-1, 0);
                    bool nowPinned = explorationUxTogglePinPidToWheel(rawPid);
                    muiNotify(muiText(nowPinned ? 1546 : 1547, nowPinned ? "Pinned to Tactics Wheel" : "Removed from Tactics Wheel"), MuiNoticeKind::Log);
                }
            }
            bottomY += quickRowH;
        }

        if (selected != nullptr) {
            MuiRect btnRect = { content.x, bottomY + actionGap, content.w, actionBtnH };
            bool isEquipped = (selected == view.armor || selected == view.leftHand || selected == view.rightHand);
            std::u32string actionLabel = muiDecodeGameText(isEquipped ? muiText(1747, "Unequip") : muiText(kTextEquipUse, "Equip / Use"));
            if (ui.button("inventory.equip_use", btnRect, actionLabel, isEquipped ? MuiButtonStyle::Normal : MuiButtonStyle::Primary)) {
                muiSkinPlayButtonSound(false);
                if (selected == view.armor) {
                    move(selected, InventorySlot::Armor, InventoryDropTarget::Backpack, nullptr);
                } else if (selected == view.leftHand) {
                    move(selected, InventorySlot::LeftHand, InventoryDropTarget::Backpack, nullptr);
                } else if (selected == view.rightHand) {
                    move(selected, InventorySlot::RightHand, InventoryDropTarget::Backpack, nullptr);
                } else {
                    executeSmartContextAction(view, selected, btnRect);
                }
            }
        }

        if (!tall) {
            buildLedBar(ui, view, { rect.x, topRect.bottom() + ledGap, rect.w, ledBarH });
        }
    }

    // Lines of [content] width from [*y]; measuring only adds heights.
    struct InfoWriter {
        const MuiRect& content;
        float* y;
        bool draw;
        // Rows at least this high (the tall layout's spacing).
        float rowHeight = 0.0f;

        void text(const std::u32string& line, float size, MuiColor color)
        {
            if (draw) {
                muiDrawText(line, content.x, *y, size, color);
            }
            *y += muiLineHeight(size);
        }

        void row(const std::u32string& label, const std::u32string& value, float size, MuiColor labelColor, MuiColor valueColor)
        {
            float height = std::max(muiLineHeight(size), rowHeight);
            if (draw) {
                MuiRect rect = { content.x, *y, content.w, height };
                muiDrawTextAligned(label, rect, size, labelColor, MuiAlign::Start, MuiAlign::Center);
                muiDrawTextAligned(value, rect, size, valueColor, MuiAlign::End, MuiAlign::Center);
            }
            *y += height;
        }

        void separator(float thickness, float gap, MuiColor color)
        {
            *y += gap;
            if (draw) {
                muiFillRect({ content.x, *y, content.w, thickness }, color);
            }
            *y += thickness + gap;
        }
    };

    void InventoryScreen::buildSummary(MuiContext& ui, const MuiRect& content, float* y, bool draw)
    {
        const MuiTheme& theme = muiTheme();
        InventorySummary summary;
        if (!inventoryGetSummary(&summary)) {
            return;
        }

        float start = *y;
        if (tall) {
            buildSummaryColumns(ui, summary, content, y, draw);
            if (!draw) {
                *y -= start;
            }
            return;
        }

        float size = ui.dp(13.0f);
        InfoWriter writer = { content, y, draw };
        writer.text(muiDecodeGameText(summary.name.c_str()), ui.dp(15.0f), theme.accent);
        writer.separator(ui.dp(1.0f), ui.dp(4.0f), theme.panelBorder);

        // Primary stats in two columns.
        float columnGap = ui.dp(14.0f);
        float columnWidth = (content.w - columnGap) / 2.0f;
        for (int index = 0; index < 7; index += 2) {
            for (int column = 0; column < 2 && index + column < 7; column++) {
                const InventoryInfoRow& stat = summary.stats[index + column];
                MuiRect rect = { content.x + column * (columnWidth + columnGap), *y, columnWidth, muiLineHeight(size) };
                if (draw) {
                    muiDrawTextAligned(trimmed(stat.label), rect, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
                    muiDrawTextAligned(trimmed(stat.value), rect, size, theme.text, MuiAlign::End, MuiAlign::Center);
                }
            }
            *y += muiLineHeight(size);
        }

        writer.separator(ui.dp(1.0f), ui.dp(4.0f), theme.panelBorder);
        for (const InventoryInfoRow& row : summary.defense) {
            writer.row(trimmed(row.label), trimmed(row.value), size, theme.textDim, theme.text);
        }

        writer.separator(ui.dp(1.0f), ui.dp(4.0f), theme.panelBorder);
        for (const std::vector<InventoryTextPart>* hand : { summary.handParts[0], summary.handParts[1] }) {
            for (int line = 0; line < 3; line++) {
                *y += muiDrawTextParts(hand[line], content.x, *y, content.w, muiLineHeight(size), size, false, draw);
            }
            *y += ui.dp(4.0f);
        }

        writer.separator(ui.dp(1.0f), ui.dp(2.0f), theme.panelBorder);
        writer.text(muiDecodeGameText(summary.weight.c_str()), size, summary.encumbered ? kEncumbered : theme.text);

        if (!draw) {
            *y -= start;
        }
    }

    // Tall layout (the summary's columns): SPECIAL with the full names, as on
    // the character screen (the game's two letters are for its narrow pane),
    // next to hit points, armor class and resistances; each hand's weapon
    // under its slot.
    void InventoryScreen::buildSummaryColumns(MuiContext& ui, const InventorySummary& summary, const MuiRect& content, float* y, bool draw)
    {
        const MuiTheme& theme = muiTheme();
        float size = ui.dp(15.0f);
        float lineHeight = std::max(muiLineHeight(size), ui.dp(infoRowDp));
        float separatorGap = ui.dp(infoRowDp != 0.0f ? infoRowDp - 14.0f : 4.0f);
        InfoWriter writer = { content, y, draw };
        writer.text(muiDecodeGameText(summary.name.c_str()), ui.dp(20.0f), theme.accent);
        writer.separator(ui.dp(1.0f), separatorGap, theme.panelBorder);

        float columnGap = ui.dp(14.0f);
        float divider = ui.dp(1.0f);
        float columnWidth = (content.w - columnGap * 2.0f - divider) / 2.0f;
        float dividerX = content.x + columnWidth + columnGap;
        float rightX = dividerX + divider + columnGap;

        std::u32string labels[2][7];
        std::u32string values[2][7];
        float widest = 0.0f;
        for (int row = 0; row < 7; row++) {
            labels[0][row] = muiDecodeGameText(statGetName(static_cast<Stat>(STAT_STRENGTH + row)));
            values[0][row] = trimmed(summary.stats[row].value);
            labels[1][row] = trimmed(summary.defense[row].label);
            values[1][row] = trimmed(summary.defense[row].value);
            for (int column = 0; column < 2; column++) {
                widest = std::max(widest, muiTextWidth(labels[column][row], size) + muiTextWidth(values[column][row], size));
            }
        }

        // Smaller where the longest name and its value don't fit a column
        // (7" tablets).
        float room = columnWidth - ui.dp(8.0f);
        float rowSize = widest > room ? size * room / widest : size;

        float top = *y;
        for (int row = 0; row < 7; row++) {
            if (draw) {
                for (int column = 0; column < 2; column++) {
                    MuiRect rect = { column == 0 ? content.x : rightX, *y, columnWidth, lineHeight };
                    muiDrawTextAligned(labels[column][row], rect, rowSize, theme.textDim, MuiAlign::Start, MuiAlign::Center);
                    muiDrawTextAligned(values[column][row], rect, rowSize, theme.text, MuiAlign::End, MuiAlign::Center);
                }
            }
            *y += lineHeight;
        }
        if (draw) {
            muiFillRect({ dividerX, top, divider, *y - top }, theme.panelBorder);
        }
        writer.separator(ui.dp(1.0f), separatorGap, theme.panelBorder);

        top = *y;
        float bottom = top;
        for (int hand = 0; hand < 2; hand++) {
            float x = hand == 0 ? content.x : rightX;
            float lineY = top;
            for (int line = 0; line < 3; line++) {
                lineY += muiDrawTextParts(summary.handParts[hand][line], x, lineY, columnWidth, lineHeight, size, true, draw);
            }
            bottom = std::max(bottom, lineY);
        }
        if (draw) {
            muiFillRect({ dividerX, top, divider, bottom - top }, theme.panelBorder);
        }
        *y = bottom;

        writer.separator(ui.dp(1.0f), separatorGap, theme.panelBorder);
        writer.text(muiDecodeGameText(summary.weight.c_str()), size, summary.encumbered ? kEncumbered : theme.text);
    }

    void InventoryScreen::buildItemInfo(MuiContext& ui, const InventoryView& view, const MuiRect& content, float* y, bool draw)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        MuiColor titleCol = retro ? pal.warningAccent : theme.accent;
        MuiColor textCol = retro ? pal.phosphorPrimary : theme.text;
        MuiColor dimCol = retro ? pal.phosphorBright : theme.textDim;

        float size = std::max(ui.dp(tall ? 15.0f : 13.0f), muiMinCjkTextPx(ui, 11.0f));
        float titleSize = ui.dp(tall ? 20.0f : 15.0f);
        float start = *y;
        InfoWriter writer = { content, y, draw, ui.dp(infoRowDp) };

        for (const std::u32string& line : muiWrapText(muiDecodeGameText(info.name.c_str()), content.w, titleSize)) {
            writer.text(line, titleSize, titleCol);
        }
        writer.separator(ui.dp(1.0f), ui.dp(4.0f), retro ? pal.phosphorDim : theme.panelBorder);

        for (const std::string& paragraph : info.text) {
            for (const std::u32string& line : muiWrapText(muiDecodeGameText(paragraph.c_str()), content.w, size)) {
                writer.text(line, size, textCol);
            }
            *y += ui.dp(4.0f);
        }

        if (!info.rows.empty() || info.actionPoints >= 0) {
            writer.separator(ui.dp(1.0f), ui.dp(2.0f), retro ? pal.phosphorDim : theme.panelBorder);
        }

        for (const InventoryInfoRow& row : info.rows) {
            writer.row(trimmed(row.label), trimmed(row.value), size, dimCol, textCol);
        }

        // Action points of the primary attack: lightning, as on the HUD.
        if (info.actionPoints >= 0) {
            float lineHeight = std::max(muiLineHeight(size), writer.rowHeight);
            if (draw) {
                float iconSize = size * 0.9f;
                muiDrawIcon(MuiIcon::ActionPoints, content.x + iconSize / 2.0f, *y + lineHeight / 2.0f, iconSize, dimCol);
                muiDrawTextAligned(number(info.actionPoints), { content.x, *y, content.w, lineHeight }, size, textCol, MuiAlign::End, MuiAlign::Center);
            }
            *y += lineHeight;
        }

        // Inline comparison against currently equipped armor or active hand weapon.
        if (selected != nullptr) {
            ItemType selType = itemGetType(selected);
            if (selType == ITEM_TYPE_ARMOR && view.armor != nullptr && selected != view.armor) {
                int deltaAc = armorGetArmorClass(selected) - armorGetArmorClass(view.armor);
                std::string deltaStr = "AC " + std::string(deltaAc >= 0 ? "+" : "") + std::to_string(deltaAc);
                MuiColor cmpCol = deltaAc > 0 ? pal.phosphorBright : (deltaAc < 0 ? pal.dangerBorder : dimCol);
                writer.separator(ui.dp(1.0f), ui.dp(2.0f), retro ? pal.phosphorDim : theme.panelBorder);
                writer.row(muiDecodeGameText(muiText(1627, "AC")), muiDecodeUtf8(deltaStr.c_str()), size, dimCol, cmpCol);
            } else if (selType == ITEM_TYPE_WEAPON) {
                Object* equipped = view.activeHand == HAND_LEFT ? view.leftHand : view.rightHand;
                if (equipped == nullptr) {
                    equipped = view.activeHand == HAND_LEFT ? view.rightHand : view.leftHand;
                }
                if (equipped != nullptr && equipped != selected && itemGetType(equipped) == ITEM_TYPE_WEAPON) {
                    int minA = 0, maxA = 0, minB = 0, maxB = 0;
                    weaponGetDamageMinMax(selected, &minA, &maxA);
                    weaponGetDamageMinMax(equipped, &minB, &maxB);
                    int avgDiff = ((minA + maxA) - (minB + maxB)) / 2;
                    std::string dmgDiff = "DMG " + std::string(avgDiff >= 0 ? "+" : "") + std::to_string(avgDiff);
                    std::string dmgCmp = dmgDiff + " (" + std::to_string(minA) + "-" + std::to_string(maxA) + " vs " + std::to_string(minB) + "-" + std::to_string(maxB) + ")";
                    MuiColor cmpCol = avgDiff > 0 ? pal.phosphorBright : (avgDiff < 0 ? pal.dangerBorder : dimCol);
                    writer.separator(ui.dp(1.0f), ui.dp(2.0f), retro ? pal.phosphorDim : theme.panelBorder);
                    writer.row(muiDecodeGameText(muiText(1626, "DMG")), muiDecodeUtf8(dmgCmp.c_str()), size, dimCol, cmpCol);
                }
            }
        }

        if (!draw) {
            *y -= start;
        }
    }

    // Glow fading out around [rect].
    void InventoryScreen::drawFlash(MuiContext& ui, const MuiRect& rect, bool matches)
    {
        if (!matches || flash.target == FlashTarget::None) {
            return;
        }

        float progress = static_cast<float>(now - flash.time) / kFlashMs;
        if (progress >= 1.0f) {
            flash.target = FlashTarget::None;
            return;
        }

        const MuiTheme& theme = muiTheme();
        float strength = 1.0f - progress * progress;
        MuiColor inner = theme.accent.withAlpha(static_cast<Uint8>(220 * strength));
        MuiColor outer = theme.accent.withAlpha(static_cast<Uint8>(90 * strength));
        muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(2.5f), inner);
        muiStrokeRoundRect(rect.inset(-ui.dp(3.0f)), ui.dp(9.0f), ui.dp(3.0f), outer);
    }

    Object* InventoryScreen::draggedItem(MuiContext& ui, const InventoryView& view, InventorySlot* slot)
    {
        int payload;
        if (!ui.dragging(&payload)) {
            return nullptr;
        }

        if (payload >= kPayloadSlotBase) {
            *slot = static_cast<InventorySlot>(payload - kPayloadSlotBase);
            return slotItem(view, *slot);
        }

        *slot = InventorySlot::None;
        return payload < static_cast<int>(items.size()) ? items[payload].item : nullptr;
    }

    void InventoryScreen::openActionMenu(MuiContext& ui, Object* item, InventorySlot slot, bool fromLongPress)
    {
        openActionMenuAt(item, slot, ui.pointerX(), ui.pointerY(), fromLongPress);
    }

    void InventoryScreen::openActionMenuAt(Object* item, InventorySlot slot, float uiX, float uiY, bool fromLongPress)
    {
        InventoryAction action;
        action.type = InventoryActionType::OpenActionMenu;
        action.item = item;
        action.slot = slot;
        action.fromLongPress = fromLongPress;
        muiToScreen(uiX, uiY, &(action.x), &(action.y));
        inventoryQueueAction(action);
    }

    void InventoryScreen::executeSmartContextAction(const InventoryView& view, Object* item, const MuiRect& rect)
    {
        if (item == nullptr) {
            return;
        }

        if (view.container != nullptr) {
            muiSkinPlayButtonSound(false);
            move(item, InventorySlot::None, InventoryDropTarget::Body, nullptr);
            return;
        }

        ItemType type = itemGetType(item);
        if (type == ITEM_TYPE_ARMOR) {
            muiSkinPlayButtonSound(false);
            move(item, InventorySlot::None, InventoryDropTarget::Armor, nullptr);
            return;
        }

        if (type == ITEM_TYPE_WEAPON) {
            muiSkinPlayButtonSound(false);
            InventoryDropTarget target = view.activeHand == HAND_LEFT
                ? InventoryDropTarget::LeftHand
                : InventoryDropTarget::RightHand;
            if (view.activeHand == HAND_LEFT && view.leftHand != nullptr && view.rightHand == nullptr) {
                target = InventoryDropTarget::RightHand;
            } else if (view.activeHand == HAND_RIGHT && view.rightHand != nullptr && view.leftHand == nullptr) {
                target = InventoryDropTarget::LeftHand;
            }
            move(item, InventorySlot::None, target, nullptr);
            return;
        }

        if (type == ITEM_TYPE_AMMO) {
            Object* primaryWeapon = view.activeHand == HAND_LEFT ? view.leftHand : view.rightHand;
            Object* secondaryWeapon = view.activeHand == HAND_LEFT ? view.rightHand : view.leftHand;
            if (primaryWeapon != nullptr && inventoryCanDropOnto(item, primaryWeapon)) {
                muiSkinPlayButtonSound(false);
                move(item, InventorySlot::None,
                    view.activeHand == HAND_LEFT ? InventoryDropTarget::LeftHand : InventoryDropTarget::RightHand,
                    nullptr);
                return;
            }
            if (secondaryWeapon != nullptr && inventoryCanDropOnto(item, secondaryWeapon)) {
                muiSkinPlayButtonSound(false);
                move(item, InventorySlot::None,
                    view.activeHand == HAND_LEFT ? InventoryDropTarget::RightHand : InventoryDropTarget::LeftHand,
                    nullptr);
                return;
            }
        }

        if (view.critter == gDude && inventoryCanUseOnSelf(item)) {
            muiSkinPlayButtonSound(false);
            startFlash(FlashTarget::Figure, InventorySlot::None, nullptr);
            InventoryAction action;
            action.type = InventoryActionType::UseOnSelf;
            action.item = item;
            action.slot = InventorySlot::None;
            inventoryQueueAction(action);
            return;
        }

        // Containers, tools, keys, explosives, drugs on party members, or unloaded ammo: open clickable action list.
        openActionMenuAt(item, InventorySlot::None, rect.centerX(), rect.centerY(), false);
    }

    void InventoryScreen::move(Object* item, InventorySlot slot, InventoryDropTarget target, Object* targetItem)
    {
        switch (target) {
        case InventoryDropTarget::LeftHand:
            startFlash(FlashTarget::Slot, InventorySlot::LeftHand, nullptr);
            break;
        case InventoryDropTarget::RightHand:
            startFlash(FlashTarget::Slot, InventorySlot::RightHand, nullptr);
            break;
        case InventoryDropTarget::Armor:
            startFlash(FlashTarget::Slot, InventorySlot::Armor, nullptr);
            break;
        case InventoryDropTarget::Backpack:
            // Loaded weapon, container, or the item back in the list.
            startFlash(FlashTarget::Item, InventorySlot::None, targetItem != nullptr ? targetItem : item);
            break;
        case InventoryDropTarget::Body:
            startFlash(FlashTarget::Header, InventorySlot::None, nullptr);
            break;
        }

        InventoryAction action;
        action.type = InventoryActionType::Move;
        action.item = item;
        action.slot = slot;
        action.target = target;
        action.targetItem = targetItem;
        inventoryQueueAction(action);
    }

    void InventoryScreen::handleDrop(MuiContext& ui, const InventoryView& view)
    {
        InventorySlot slot;
        Object* item = draggedItem(ui, view, &slot);
        if (item == nullptr) {
            return;
        }

        if (ui.dropped(infoRect, nullptr)) {
            InventoryAction action;
            action.type = InventoryActionType::Drop;
            action.item = item;
            action.slot = slot;
            inventoryQueueAction(action);
            return;
        }

        const InventoryDropTarget slotTargets[3] = {
            InventoryDropTarget::LeftHand,
            InventoryDropTarget::RightHand,
            InventoryDropTarget::Armor,
        };
        for (int index = 0; index < 3; index++) {
            InventorySlot targetSlot = static_cast<InventorySlot>(index + 1);
            if (targetSlot != slot && ui.dropped(slotRects[index], nullptr)) {
                move(item, slot, slotTargets[index], nullptr);
                return;
            }
        }

        if (view.container == nullptr && view.critter == gDude && inventoryCanUseOnSelf(item) && ui.dropped(figureRect, nullptr)) {
            InventoryAction action;
            action.type = InventoryActionType::UseOnSelf;
            action.item = item;
            action.slot = slot;
            inventoryQueueAction(action);
            return;
        }

        // Out of the open container.
        if (view.container != nullptr && slot == InventorySlot::None && ui.dropped(crumbRect, nullptr)) {
            move(item, slot, InventoryDropTarget::Body, nullptr);
            return;
        }

        // On another item (load ammo, put into a container), or back from a
        // slot.
        for (const Cell& cell : cells) {
            if (cell.item != item && ui.dropped(cell.rect, nullptr)) {
                if (slot != InventorySlot::None || inventoryCanDropOnto(item, cell.item)) {
                    move(item, slot, InventoryDropTarget::Backpack, cell.item);
                }
                return;
            }
        }

        if (slot != InventorySlot::None && ui.dropped(listRect, nullptr)) {
            move(item, slot, InventoryDropTarget::Backpack, nullptr);
        }
    }

    // Dragged item under the finger with its name and weight.
    void InventoryScreen::drawDragged(MuiContext& ui, const InventoryView& view)
    {
        InventorySlot slot;
        Object* item = draggedItem(ui, view, &slot);
        if (item == nullptr) {
            return;
        }

        // A slot's item is one, a listed one its stack.
        int quantity = 1;
        if (slot == InventorySlot::None) {
            for (const MuiListItem& entry : items) {
                if (entry.item == item) {
                    quantity = entry.quantity;
                    break;
                }
            }
        }
        muiDrawDraggedItem(ui, item, quantity, -1);
    }

} // namespace

void muiInventoryInit()
{
    if (!muiIsEnabled() || gInventoryScreenPushed) {
        return;
    }

    muiPush(&gInventoryScreen);
    gInventoryScreenPushed = true;
}

} // namespace fallout
