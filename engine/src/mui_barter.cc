#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "exploration_ux.h"
#include "game.h"
#include "game_charset.h"
#include "game_dialog.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "inventory.h"
#include "item.h"
#include "kb.h"
#include "message.h"
#include "mui_icons.h"
#include "object.h"
#include "proto.h"
#include "proto_types.h"
#include "settings.h"
#include "stat.h"

namespace fallout {

namespace {

    // Texts in `game\ce.msg`, English fallbacks for data without them.
    constexpr int kTextOffer = 117;
    constexpr int kTextYourOffer = 118;
    constexpr int kTextRequest = 119;
    constexpr int kTextBalanceCaps = 1410;

    void drawCritterPortrait(const MuiRect& rect, Object* critter, bool retro, float dpScale)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        if (retro) {
            muiSkinDrawCrtPanel(rect, dpScale, false);
        } else {
            muiFillRoundRect(rect, 4.0f * dpScale, pal.crtBg);
            muiStrokeRoundRect(rect, 4.0f * dpScale, dpScale, muiTheme().panelBorder);
        }
        if (critter == nullptr) {
            return;
        }
        int w = 0;
        int h = 0;
        SDL_Texture* tex = muiArtTexture(FrmId(critter), 0, &w, &h, ROTATION_SE);
        if (tex == nullptr) {
            tex = muiArtTexture(FrmId(critter), 0, &w, &h, 0);
        }
        if (tex != nullptr && w > 0 && h > 0) {
            MuiRect fit = muiFitRect(rect.inset(2.0f * dpScale), static_cast<float>(w), static_cast<float>(h));
            muiDrawTexture(tex, fit);
        }
    }

    void drawBalanceScale(const MuiRect& rect, float dpScale, int offerVal, int requestVal, bool partyBarter)
    {
        if (rect.w <= 8.0f || rect.h <= 8.0f) {
            return;
        }
        const MuiThemePalette& pal = muiSkinPalette();
        float cx = rect.centerX();
        float cy = rect.centerY();
        float halfArm = std::min(rect.w * 0.36f, rect.h * 0.85f);
        int64_t offer64 = static_cast<int64_t>(offerVal);
        int64_t request64 = static_cast<int64_t>(requestVal);
        int64_t absOffer = offer64 < 0 ? -offer64 : offer64;
        int64_t absRequest = request64 < 0 ? -request64 : request64;
        float maxDiff = static_cast<float>(std::max<int64_t>({ absOffer, absRequest, 100 }));
        float ratio = std::clamp(static_cast<float>(request64 - offer64) / maxDiff, -1.0f, 1.0f);
        float tiltY = ratio * std::min(rect.h * 0.24f, 5.0f * dpScale);

        MuiColor beamColor = pal.warningAccent;
        if (!partyBarter) {
            if (offerVal >= requestVal && offerVal > 0) {
                beamColor = pal.phosphorPrimary;
            } else if (offerVal < requestVal) {
                beamColor = pal.dangerBorder;
            }
        }

        // Central pillar and fulcrum triangle.
        float baseY = rect.bottom() - 2.0f * dpScale;
        float topY = cy - 4.0f * dpScale;
        muiDrawLine(cx, topY, cx, baseY, std::max(1.5f, 1.8f * dpScale), pal.bezelOuter);
        muiDrawLine(cx - halfArm * 0.45f, baseY, cx + halfArm * 0.45f, baseY, std::max(1.5f, 1.8f * dpScale), pal.bezelOuter);

        // Tilting balance beam.
        float leftY = topY - tiltY;
        float rightY = topY + tiltY;
        muiDrawLine(cx - halfArm, leftY, cx + halfArm, rightY, std::max(1.6f, 2.0f * dpScale), beamColor);

        // Hanging pans.
        float panDrop = std::min(rect.h * 0.36f, 8.0f * dpScale);
        float panHalfW = std::max(4.0f * dpScale, halfArm * 0.28f);
        muiDrawLine(cx - halfArm, leftY, cx - halfArm, leftY + panDrop, dpScale, pal.warningAccent);
        muiDrawLine(cx + halfArm, rightY, cx + halfArm, rightY + panDrop, dpScale, pal.warningAccent);
        muiDrawLine(cx - halfArm - panHalfW, leftY + panDrop, cx - halfArm + panHalfW, leftY + panDrop, std::max(1.5f, 1.8f * dpScale), beamColor);
        muiDrawLine(cx + halfArm - panHalfW, rightY + panDrop, cx + halfArm + panHalfW, rightY + panDrop, std::max(1.5f, 1.8f * dpScale), beamColor);
    }

    const MuiColor kBackground = muiRgb(0x060A07);

    // Item lists of the barter screen.
    enum List {
        LIST_PLAYER,
        LIST_PLAYER_TABLE,
        LIST_BARTERER_TABLE,
        LIST_BARTERER,
        LIST_COUNT,
    };

    const char* const kListIds[LIST_COUNT] = {
        "barter.player",
        "barter.offer",
        "barter.request",
        "barter.barterer",
    };

    // Drag payload: list and index in it.
    constexpr int kPayloadListStride = 100000;

    // Barter screen: player side (party tabs, filters, three columns), offer
    // and request tables (a column each), trader side (filters, three
    // columns). All item cells are squares of one size.
    // Tap moves an item to the table and back, dragging does the same and
    // gives items to party members over their tabs. Works over the game's
    // barter loop (see `barterQueueAction`).
    class BarterScreen : public MuiScreen {
    public:
        MuiItemFilterState playerFilter;
        MuiItemFilterState bartererFilter;
        bool wasActive = false;

        std::vector<MuiListItem> lists[LIST_COUNT];
        MuiRect listRects[LIST_COUNT];
        std::vector<MuiRect> partyTabRects;
        float cellSize = 0.0f;
        // Tablet windows: the roomy sizes (`muiIsTallContent`).
        bool tall = false;
        // Compact 4:3/3:2 2-pane layout (`muiIsCompactContent`).
        bool compact = false;
        bool compactTraderTab = false;
        int focusedList = LIST_PLAYER;
        int snapList = -1;
        Object* focusedItem = nullptr;

        MessageList messageList = { 0, nullptr };
        bool messageListLoaded = false;

        BarterScreen()
        {
            modal = true;
        }

        bool coversScreen() override { return !muiUsesWindows(); }
        bool isGameScreen() override { return true; }

        bool isActive() override
        {
            BarterView view;
            bool active = muiIsEnabled() && barterGetView(&view);
            if (active && !wasActive) {
                // New barter.
                playerFilter = MuiItemFilterState();
                bartererFilter = MuiItemFilterState();
                compactTraderTab = false;
                focusedList = LIST_PLAYER;
                snapList = -1;
                focusedItem = nullptr;
            }
            wasActive = active;
            return active;
        }

        void build(MuiContext& ui) override;
        // Back to talk (the talk tab).
        void back() override { barterRequest(BarterRequest::Talk); }

        const char* text(int id, const char* fallback)
        {
            if (messageListLoaded) {
                MessageListItem item;
                item.num = id;
                if (messageListGetItem(&messageList, &item)) {
                    return item.text;
                }
            }
            return fallback;
        }

    private:
        void buildList(MuiContext& ui, const BarterView& view, int list, int columns, const MuiRect& rect, bool suppressFocus);
        void buildPartyTabs(MuiContext& ui, const BarterView& view, const MuiRect& rect);
        void buildInspectorStrip(MuiContext& ui, const BarterView& view, const MuiRect& rect);
        void handleTap(const BarterView& view, int list, Object* item);
        void handleQuickMove(const BarterView& view, int list, Object* item);
        void openActionMenu(MuiContext& ui, int list, Object* item, const MuiRect* anchorRect = nullptr);
        void handleDrop(MuiContext& ui, const BarterView& view);
        void drawDragged(MuiContext& ui, const BarterView& view);
    };

    BarterScreen* gBarterScreen = nullptr;

    void queue(BarterActionType type, bool playerSide, Object* item, int partyIndex = -1)
    {
        barterQueueAction({ type, playerSide, item, partyIndex });
    }

    std::u32string number(int64_t value)
    {
        return muiDecodeUtf8(std::to_string(value).c_str());
    }

    int barterAllowedLockedOfferCount(const BarterView& view, Object* item)
    {
        if (item == nullptr || !explorationUxIsItemLocked(item)) {
            return INT_MAX;
        }
        int rawPid = item->pid & 0xFFFFFF;
        if (rawPid <= 0) {
            return INT_MAX;
        }
        ProtoId pid(item);
        int equippedCount = 0;
        Object* armor = view.dude != nullptr ? critterGetArmor(view.dude) : nullptr;
        Object* left = view.dude != nullptr ? critterGetItem1(view.dude) : nullptr;
        Object* right = view.dude != nullptr ? critterGetItem2(view.dude) : nullptr;
        if (armor != nullptr && (armor->pid & 0xFFFFFF) == rawPid) {
            equippedCount++;
        }
        if (left != nullptr && (left->pid & 0xFFFFFF) == rawPid) {
            equippedCount++;
        }
        if (right != nullptr && right != left && (right->pid & 0xFFFFFF) == rawPid) {
            equippedCount++;
        }
        int bagQty = view.dude != nullptr ? objectGetCarriedQuantityByProtoId(view.dude, pid) : 0;
        int tableQty = view.playerTable != nullptr ? objectGetCarriedQuantityByProtoId(view.playerTable, pid) : 0;
        int totalCarried = bagQty + equippedCount + tableQty;
        int allowedTotal = handheldAllowedLockedSaleCount(true, totalCarried, equippedCount);
        return std::max(0, allowedTotal - tableQty);
    }

    std::u32string sanitizeSingleLineU32(const char* raw, size_t maxCodepoints)
    {
        if (raw == nullptr || raw[0] == '\0' || maxCodepoints == 0) {
            return {};
        }
        std::u32string decoded = muiDecodeGameText(raw);
        std::u32string out;
        out.reserve(std::min(maxCodepoints + 3, decoded.size()));
        bool prevSpace = true;
        bool truncated = false;
        for (char32_t ch : decoded) {
            if (ch == U'\r' || ch == U'\n' || ch == U'\t' || ch == U' ' || ch == U'\u3000') {
                if (!prevSpace) {
                    out.push_back(U' ');
                    prevSpace = true;
                }
            } else {
                if (out.size() >= maxCodepoints) {
                    truncated = true;
                    break;
                }
                out.push_back(ch);
                prevSpace = false;
            }
        }
        while (!out.empty() && out.back() == U' ') {
            out.pop_back();
        }
        if (truncated) {
            out += U"...";
        }
        return out;
    }

    // [text] after the weight icon, as the other screens show weight: at the
    // start of [rect] or centered in it.
    void drawWeight(MuiContext& ui, const std::u32string& text, const MuiRect& rect, float size, MuiColor color, MuiAlign horizontal)
    {
        float iconSize = size;
        float gap = ui.dp(5.0f);
        float width = iconSize + gap + muiTextWidth(text, size);
        float x = horizontal == MuiAlign::Center ? rect.centerX() - width / 2.0f : (horizontal == MuiAlign::End ? rect.right() - width : rect.x);
        muiDrawIcon(MuiIcon::Weight, x + iconSize / 2.0f, rect.centerY(), iconSize, color);
        muiDrawTextAligned(text, { x + iconSize + gap, rect.y, width, rect.h }, size, color, MuiAlign::Start, MuiAlign::Center);
    }

    void BarterScreen::build(MuiContext& ui)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();

        BarterView view;
        if (!barterGetView(&view)) {
            return;
        }

        // Opaque over the map, or a window over it.
        MuiScreenFrame frame = muiScreenFrame(ui, pal.screenBg);
        const MuiRect& content = frame.content;

        if (retro) {
            muiSkinDrawMetalPanel(content.inset(-ui.dp(4.0f)), ui.pixelsPerDp, true, false);
        }

        int tab = muiDialogTabs(ui, frame.tabs, MuiDialogTab::Barter, true, gameDialogSpeakerIsPartyMember());
        if (tab == static_cast<int>(MuiDialogTab::Talk) || frame.tappedOutside) {
            // Back to talk, tables go back like with the game's talk button.
            barterRequest(BarterRequest::Talk);
        } else if (tab == static_cast<int>(MuiDialogTab::Review)) {
            muiGameDialogOpenReview();
            barterRequest(BarterRequest::Talk);
        } else if (tab == static_cast<int>(MuiDialogTab::Party)) {
            muiGameDialogOpenParty();
            barterRequest(BarterRequest::Talk);
        }

        // Lists computed upfront so LB/RB can skip empty lists cleanly.
        MuiItemFilterState all;
        lists[LIST_PLAYER] = muiInventoryItems(view.dude, playerFilter);
        lists[LIST_PLAYER_TABLE] = muiInventoryItems(view.playerTable, all);
        lists[LIST_BARTERER_TABLE] = muiInventoryItems(view.bartererTable, all);
        lists[LIST_BARTERER] = muiInventoryItems(view.barterer, bartererFilter);

        tall = muiIsTallContent(ui);
        compact = !tall && muiIsCompactContent(ui);

        if (ui.interactive()) {
            int dir = 0;
            if (muiFocusPollUiButton(MuiFocusAction::LB)) {
                dir = -1;
            } else if (muiFocusPollUiButton(MuiFocusAction::RB)) {
                dir = 1;
            }
            if (dir != 0) {
                for (int step = 1; step <= LIST_COUNT; step++) {
                    int candidate = (focusedList + dir * step + LIST_COUNT * 2) % LIST_COUNT;
                    if (!lists[candidate].empty()) {
                        snapList = candidate;
                        focusedList = candidate;
                        if (compact) {
                            if (candidate == LIST_BARTERER) {
                                compactTraderTab = true;
                            } else if (candidate == LIST_PLAYER) {
                                compactTraderTab = false;
                            }
                        }
                        muiSkinPlayButtonSound(false);
                        break;
                    }
                }
            }

            if (muiFocusPollUiButton(MuiFocusAction::Y)) {
                bool playerCtx = compact
                    ? !compactTraderTab
                    : (focusedList == LIST_PLAYER || focusedList == LIST_PLAYER_TABLE);
                MuiItemFilterState& f = playerCtx ? playerFilter : bartererFilter;
                int nextFilter = (static_cast<int>(f.filter) + 1) % static_cast<int>(MuiItemFilter::Count);
                f.filter = static_cast<MuiItemFilter>(nextFilter);
                f.gunsOnly = false;
                muiSkinPlayButtonSound(false);
            }
        }

        focusedItem = nullptr;
        for (int i = 0; i < LIST_COUNT; i++) {
            listRects[i] = MuiRect();
        }

        float touchH = muiMinTouchPx(ui, 36.0f);
        float minTextPx = muiMinCjkTextPx(ui, 10.5f);

        auto drawCompactFilter = [&](const std::string& filterId, const MuiRect& r, MuiItemFilterState* state) {
            if (r.w >= ui.dp(250.0f)) {
                muiItemFilterRow(ui, filterId, r, state);
                return;
            }
            int count = static_cast<int>(MuiItemFilter::Count);
            int cur = std::clamp(static_cast<int>(state->filter), 0, count - 1);
            std::u32string filterLabel;
            switch (static_cast<MuiItemFilter>(cur)) {
            case MuiItemFilter::All:
                filterLabel = muiDecodeGameText(muiText(1416, "All"));
                break;
            case MuiItemFilter::Weapons:
                filterLabel = muiDecodeGameText(muiText(1417, "Weapons"));
                break;
            case MuiItemFilter::WeaponsAndAmmo:
                filterLabel = muiDecodeGameText(muiText(1417, "Weapons")) + U"+" + muiDecodeGameText(muiText(1418, "Ammo"));
                break;
            case MuiItemFilter::Armor:
                filterLabel = muiDecodeGameText(muiText(1419, "Armor"));
                break;
            case MuiItemFilter::Drugs:
                filterLabel = muiDecodeGameText(muiText(1420, "Meds"));
                break;
            case MuiItemFilter::Ammo:
                filterLabel = muiDecodeGameText(muiText(1418, "Ammo"));
                break;
            case MuiItemFilter::Misc:
            default:
                filterLabel = muiDecodeGameText(muiText(1421, "Misc"));
                break;
            }
            float stepW = std::min(touchH, r.w * 0.24f);
            float gap = ui.dp(4.0f);
            MuiRect prevRect = { r.x, r.y, stepW, r.h };
            MuiRect nextRect = { r.right() - stepW, r.y, stepW, r.h };
            MuiRect midRect = { prevRect.right() + gap, r.y, std::max(ui.dp(32.0f), nextRect.x - prevRect.right() - gap * 2.0f), r.h };
            if (ui.button(filterId + ".prev", prevRect, U"<", MuiButtonStyle::Normal)) {
                cur = (cur - 1 + count) % count;
                state->filter = static_cast<MuiItemFilter>(cur);
                state->gunsOnly = false;
                muiSkinPlayButtonSound(false);
            }
            if (ui.button(filterId + ".mid", midRect, filterLabel, MuiButtonStyle::AccentBorder)) {
                cur = (cur + 1) % count;
                state->filter = static_cast<MuiItemFilter>(cur);
                state->gunsOnly = false;
                muiSkinPlayButtonSound(false);
            }
            if (ui.button(filterId + ".next", nextRect, U">", MuiButtonStyle::Normal)) {
                cur = (cur + 1) % count;
                state->filter = static_cast<MuiItemFilter>(cur);
                state->gunsOnly = false;
                muiSkinPlayButtonSound(false);
            }
        };

        if (compact) {
            // Compact 4:3/3:2 2-pane layout: 56% Left [Bag | Trader] | 44% Right [Offer/Request + Actions].
            float gap = ui.dp(5.0f);
            float colGap = ui.dp(8.0f);
            float leftW = std::floor((content.w - colGap) * 0.56f);
            float rightW = content.right() - (content.x + leftW + colGap);
            MuiRect leftCol = { content.x, content.y, leftW, content.h };
            MuiRect rightCol = { leftCol.right() + colGap, content.y, rightW, content.h };

            float inspectorH = ui.dp(24.0f);
            float btnGap = ui.dp(4.0f);
            float bottomH = std::max(ui.dp(76.0f), touchH * 2.0f + btnGap);
            float buttonY = content.bottom() - bottomH;
            float inspectorY = buttonY - gap - inspectorH;

            // Left Pane Header: [Bag (1687) | Trader (1688)]
            float tabGap = ui.dp(4.0f);
            float tabW = (leftCol.w - tabGap) * 0.5f;
            MuiRect bagTab = { leftCol.x, leftCol.y, tabW, touchH };
            MuiRect traderTab = { bagTab.right() + tabGap, leftCol.y, leftCol.right() - (bagTab.right() + tabGap), touchH };
            if (ui.button("barter.compact.bag", bagTab, muiDecodeGameText(muiText(1687, "Bag")), !compactTraderTab ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                compactTraderTab = false;
            }
            if (ui.button("barter.compact.trader", traderTab, muiDecodeGameText(muiText(1688, "Trader")), compactTraderTab ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                muiSkinPlayButtonSound(false);
                compactTraderTab = true;
            }

            float leftY = bagTab.bottom() + gap;
            if (!compactTraderTab && view.party.size() > 1) {
                float partyH = ui.dp(30.0f);
                buildPartyTabs(ui, view, { leftCol.x, leftY, leftCol.w, partyH });
                leftY += partyH + gap;
            } else {
                partyTabRects.clear();
                float headerH = ui.dp(28.0f);
                drawCritterPortrait({ leftCol.x, leftY, headerH, headerH }, compactTraderTab ? view.barterer : view.dude, retro, ui.pixelsPerDp);
                std::u32string whoName = muiDecodeGameText(objectGetName(compactTraderTab ? view.barterer : view.dude));
                if (!view.partyMemberBarter) {
                    whoName += U"  $" + number(itemGetTotalCaps(compactTraderTab ? view.barterer : view.dude));
                }
                MuiRect nameR = { leftCol.x + headerH + ui.dp(6.0f), leftY, leftCol.w - headerH - ui.dp(6.0f), headerH };
                muiDrawTextAligned(whoName, nameR, muiFitTextSize(whoName, nameR.w, ui.dp(13.0f), minTextPx), retro ? pal.warningAccent : theme.accent, MuiAlign::Start, MuiAlign::Center);
                leftY += headerH + gap;
            }

            drawCompactFilter(compactTraderTab ? "barter.filter.barterer" : "barter.filter.player", { leftCol.x, leftY, leftCol.w, touchH }, compactTraderTab ? &bartererFilter : &playerFilter);
            leftY += touchH + gap;

            int activeList = compactTraderTab ? LIST_BARTERER : LIST_PLAYER;
            float leftListH = std::max(ui.dp(48.0f), inspectorY - gap - leftY);
            int leftCols = std::max(2, static_cast<int>(std::lround((leftCol.w - ui.dp(4.0f)) / ui.dp(62.0f))));
            cellSize = (leftCol.w - ui.dp(4.0f) * (leftCols + 1)) / leftCols;
            buildList(ui, view, activeList, leftCols, { leftCol.x, leftY, leftCol.w, leftListH }, snapList != -1 && snapList != activeList);

            // Right Pane Header: Offer vs Request LED + Balance scale.
            float ledH = ui.dp(38.0f);
            MuiRect ledHeaderRect = { rightCol.x, rightCol.y, rightCol.w, ledH };
            if (retro) {
                muiSkinDrawMetalPanel(ledHeaderRect, ui.pixelsPerDp, false, false);
            }
            float ledPad = ui.dp(4.0f);
            float ledTitleH = ui.dp(10.0f);
            float scaleW = std::min(ui.dp(26.0f), ledHeaderRect.w * 0.22f);
            float halfLedW = std::max(ui.dp(30.0f), (ledHeaderRect.w - scaleW - ledPad * 4.0f) * 0.5f);
            MuiRect offerLedBox = { ledHeaderRect.x + ledPad, ledHeaderRect.y + ledTitleH + ui.dp(2.0f), halfLedW, std::max(ledHeaderRect.h - ledTitleH - ui.dp(4.0f), ui.dp(14.0f)) };
            MuiRect scaleRect = { offerLedBox.right() + ledPad, ledHeaderRect.y + ui.dp(3.0f), scaleW, ledHeaderRect.h - ui.dp(6.0f) };
            MuiRect reqLedBox = { scaleRect.right() + ledPad, offerLedBox.y, rightCol.right() - ledPad - (scaleRect.right() + ledPad), offerLedBox.h };
            std::u32string offerTitle = muiDecodeGameText(text(kTextYourOffer, "OFFER"));
            std::u32string requestTitle = muiDecodeGameText(text(kTextRequest, "REQUEST"));
            muiDrawTextAligned(offerTitle, { offerLedBox.x, ledHeaderRect.y + ui.dp(1.0f), offerLedBox.w, ledTitleH }, ui.dp(9.0f), retro ? pal.warningAccent : theme.textDim, MuiAlign::Center, MuiAlign::Center);
            muiDrawTextAligned(requestTitle, { reqLedBox.x, ledHeaderRect.y + ui.dp(1.0f), reqLedBox.w, ledTitleH }, ui.dp(9.0f), retro ? pal.warningAccent : theme.textDim, MuiAlign::Center, MuiAlign::Center);
            bool offerShort = !view.partyMemberBarter && view.offerValue < view.requestValue;
            muiSkinDrawLedNumber(offerLedBox, ui.pixelsPerDp, std::to_string(view.offerValue), offerShort);
            muiSkinDrawLedNumber(reqLedBox, ui.pixelsPerDp, std::to_string(view.requestValue), false);
            drawBalanceScale(scaleRect, ui.pixelsPerDp, view.offerValue, view.requestValue, view.partyMemberBarter);

            // Right Pane Stacked Tables: Offer (top) & Request (bottom).
            float tablesTop = ledHeaderRect.bottom() + gap;
            float tablesAvail = std::max(ui.dp(60.0f), inspectorY - gap - tablesTop);
            float tableH = (tablesAvail - gap) * 0.5f;
            cellSize = (rightCol.w - ui.dp(4.0f) * 3.0f) / 2.0f;
            buildList(ui, view, LIST_PLAYER_TABLE, 2, { rightCol.x, tablesTop, rightCol.w, tableH }, snapList != -1 && snapList != LIST_PLAYER_TABLE);
            buildList(ui, view, LIST_BARTERER_TABLE, 2, { rightCol.x, tablesTop + tableH + gap, rightCol.w, tablesAvail - tableH - gap }, snapList != -1 && snapList != LIST_BARTERER_TABLE);
            snapList = -1;

            buildInspectorStrip(ui, view, { content.x, inspectorY, content.w, inspectorH });

            int dragPayload = 0;
            if (ui.interactive() && !ui.dragging(&dragPayload) && muiFocusPollUiButton(MuiFocusAction::X) && focusedItem != nullptr) {
                handleQuickMove(view, focusedList, focusedItem);
            }

            // Bottom Left: Player + Trader carry/caps info.
            float infoSize = std::max(ui.dp(12.0f), minTextPx);
            int weight = objectGetInventoryWeight(view.dude);
            int carry = critterGetStat(view.dude, STAT_CARRY_WEIGHT);
            std::u32string playerInfo = number(weight) + U"/" + number(carry) + U"  $" + number(itemGetTotalCaps(view.dude));
            bool over = false;
            std::u32string bartererInfo = muiCarriedText(view.barterer, &over);
            drawWeight(ui, playerInfo, { leftCol.x, buttonY, leftCol.w, bottomH * 0.5f }, infoSize, weight > carry ? kMuiOverLimit : (retro ? pal.phosphorPrimary : theme.textDim), MuiAlign::Start);
            drawWeight(ui, bartererInfo, { leftCol.x, buttonY + bottomH * 0.5f, leftCol.w, bottomH * 0.5f }, infoSize, over ? kMuiOverLimit : (retro ? pal.phosphorPrimary : theme.textDim), MuiAlign::Start);

            // Bottom Right: [Offer Junk | Balance] + [OFFER] (>= 36dp each).
            MuiRect centerBottom = { rightCol.x, buttonY, rightCol.w, bottomH };
            std::u32string offerLabel = muiDecodeGameText(muiText(1623, text(kTextOffer, "OFFER")));
            if (!view.partyMemberBarter) {
                bool showJunkBtn = settings.handheld.item_lock_junk;
                float topRowH = touchH;
                float offerRowH = touchH;
                float btnGap = ui.dp(4.0f);
                if (showJunkBtn) {
                    float junkW = (centerBottom.w - btnGap) * 0.5f;
                    MuiRect junkRect = { centerBottom.x, centerBottom.y, junkW, topRowH };
                    MuiRect balRect = { junkRect.right() + btnGap, centerBottom.y, centerBottom.right() - (junkRect.right() + btnGap), topRowH };
                    if (ui.button("barter.offer_junk", junkRect, muiDecodeGameText(muiText(1588, "Offer Junk")), MuiButtonStyle::Normal)) {
                        barterQueueAction({ BarterActionType::MoveAllJunk, true, nullptr, -1 });
                    }
                    std::u32string balLabel = muiDecodeGameText(muiText(1622, "Balance"));
                    if (gamepadIsActive()) {
                        balLabel = gamepadHintLabel(GamepadHintButton::Select) + U" " + balLabel;
                    }
                    bool balTapped = ui.button("barter.balance_caps", balRect, balLabel, MuiButtonStyle::Normal);
                    if (balTapped || (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Select))) {
                        barterQueueAction({ BarterActionType::AutoBalanceCaps, false, nullptr, -1 });
                    }
                } else {
                    MuiRect balRect = { centerBottom.x, centerBottom.y, centerBottom.w, topRowH };
                    std::u32string balLabel = muiDecodeGameText(muiText(1622, "Balance"));
                    if (gamepadIsActive()) {
                        balLabel = gamepadHintLabel(GamepadHintButton::Select) + U" " + balLabel;
                    }
                    bool balTapped = ui.button("barter.balance_caps", balRect, balLabel, MuiButtonStyle::Normal);
                    if (balTapped || (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Select))) {
                        barterQueueAction({ BarterActionType::AutoBalanceCaps, false, nullptr, -1 });
                    }
                }
                MuiRect offerRect = { centerBottom.x, centerBottom.bottom() - offerRowH, centerBottom.w, offerRowH };
                bool offerPressed = false;
                bool offerTapped = ui.touchable("barter.offer.button", offerRect, &offerPressed);
                bool offerFocused = ui.isFocused("barter.offer.button");
                if (retro) {
                    muiSkinDrawRedButton(offerRect, ui.pixelsPerDp, offerLabel, ui.dp(13.5f), offerPressed, true, offerFocused);
                } else {
                    muiFillRoundRect(offerRect, ui.dp(theme.radius), offerPressed ? theme.buttonPressed : theme.buttonPrimary);
                    muiStrokeRoundRect(offerRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), offerFocused ? pal.focusBracket : theme.accent);
                    float offerFont = muiFitTextSize(offerLabel, std::max(0.0f, offerRect.w - ui.dp(8.0f)), ui.dp(14.0f), minTextPx);
                    muiDrawTextAligned(offerLabel, offerRect, offerFont, theme.buttonPrimaryText, MuiAlign::Center, MuiAlign::Center);
                }
                if (offerTapped) {
                    muiSkinPlayButtonSound(true);
                    barterRequest(BarterRequest::Offer);
                }
            } else {
                float offerRowH = muiMinTouchPx(ui, 38.0f);
                MuiRect offerRect = { centerBottom.x, centerBottom.centerY() - offerRowH * 0.5f, centerBottom.w, offerRowH };
                bool offerPressed = false;
                bool offerTapped = ui.touchable("barter.offer.button", offerRect, &offerPressed);
                bool offerFocused = ui.isFocused("barter.offer.button");
                if (retro) {
                    muiSkinDrawRedButton(offerRect, ui.pixelsPerDp, offerLabel, ui.dp(13.5f), offerPressed, true, offerFocused);
                } else {
                    muiFillRoundRect(offerRect, ui.dp(theme.radius), offerPressed ? theme.buttonPressed : theme.buttonPrimary);
                    muiStrokeRoundRect(offerRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), offerFocused ? pal.focusBracket : theme.accent);
                    float offerFont = muiFitTextSize(offerLabel, std::max(0.0f, offerRect.w - ui.dp(8.0f)), ui.dp(14.0f), minTextPx);
                    muiDrawTextAligned(offerLabel, offerRect, offerFont, theme.buttonPrimaryText, MuiAlign::Center, MuiAlign::Center);
                }
                if (offerTapped) {
                    muiSkinPlayButtonSound(true);
                    barterRequest(BarterRequest::Offer);
                }
            }

            handleDrop(ui, view);
            drawDragged(ui, view);
            return;
        }

        float cellGap = ui.dp(tall ? 5.0f : 4.0f);
        float groupGap = ui.dp(tall ? 10.0f : 8.0f);
        auto cellFor = [&](int sideColumns) {
            int listGaps = (sideColumns + 1) * 2 + 2 * 2;
            return (content.w - groupGap * 3.0f - cellGap * listGaps) / (sideColumns * 2 + 2);
        };
        float target = muiItemCellSize(ui, tall);
        int sideColumns = 2;
        for (int columns = 3; columns <= 6; columns++) {
            if (std::fabs(cellFor(columns) - target) < std::fabs(cellFor(sideColumns) - target)) {
                sideColumns = columns;
            }
        }
        cellSize = cellFor(sideColumns);
        float sideWidth = cellSize * sideColumns + cellGap * (sideColumns + 1);
        float unit = cellSize + cellGap * 2.0f;
        float playerX = content.x;
        float offerX = playerX + sideWidth + groupGap;
        float requestX = offerX + unit + groupGap;
        float bartererX = requestX + unit + groupGap;

        float rowHeight = ui.dp(tall ? 42.0f : 34.0f);
        float filterHeight = ui.dp(tall ? 38.0f : 28.0f);
        float gap = ui.dp(tall ? 7.0f : 5.0f);
        float inspectorHeight = ui.dp(22.0f);
        float bottomHeight = ui.dp(tall ? 84.0f : 76.0f);
        float headerY = content.y;
        float filterY = headerY + rowHeight + gap;
        float listY = filterY + filterHeight + gap;
        float buttonY = content.bottom() - bottomHeight;
        float inspectorY = buttonY - gap - inspectorHeight;
        float listHeight = inspectorY - gap - listY;

        // Top Left: Player portrait + party tabs / name.
        float portraitSize = rowHeight;
        drawCritterPortrait({ playerX, headerY, portraitSize, portraitSize }, view.dude, retro, ui.pixelsPerDp);
        buildPartyTabs(ui, view, { playerX + portraitSize + ui.dp(5.0f), headerY, sideWidth - portraitSize - ui.dp(5.0f), rowHeight });

        // Top Right: Barterer name + caps + portrait.
        float nameSize = ui.dp(tall ? 15.0f : 13.5f);
        std::u32string bartererName = muiDecodeGameText(objectGetName(view.barterer));
        if (!view.partyMemberBarter) {
            bartererName += U"  $" + number(itemGetTotalCaps(view.barterer));
        }
        drawCritterPortrait({ bartererX + sideWidth - portraitSize, headerY, portraitSize, portraitSize }, view.barterer, retro, ui.pixelsPerDp);
        muiDrawTextAligned(bartererName, { bartererX, headerY, sideWidth - portraitSize - ui.dp(5.0f), rowHeight }, muiFitTextSize(bartererName, sideWidth - portraitSize - ui.dp(6.0f), nameSize, ui.dp(10.0f)), retro ? pal.warningAccent : theme.accent, MuiAlign::End, MuiAlign::Center);

        // Top Center: 7-segment LED total price comparison bar above Offer & Request tables.
        MuiRect ledHeaderRect = { offerX, headerY, requestX + unit - offerX, rowHeight };
        if (retro) {
            muiSkinDrawMetalPanel(ledHeaderRect, ui.pixelsPerDp, false, false);
        }
        float ledPad = ui.dp(4.0f);
        float ledTitleH = ui.dp(10.0f);
        float halfLedW = (ledHeaderRect.w - ledPad * 3.0f) * 0.5f;
        MuiRect offerLedBox = { ledHeaderRect.x + ledPad, ledHeaderRect.y + ledTitleH + ui.dp(2.0f), halfLedW, std::max(ledHeaderRect.h - ledTitleH - ui.dp(4.0f), ui.dp(14.0f)) };
        MuiRect reqLedBox = { offerLedBox.right() + ledPad, offerLedBox.y, halfLedW, offerLedBox.h };
        std::u32string offerTitle = muiDecodeGameText(text(kTextYourOffer, "OFFER"));
        std::u32string requestTitle = muiDecodeGameText(text(kTextRequest, "REQUEST"));
        muiDrawTextAligned(offerTitle, { offerLedBox.x, ledHeaderRect.y + ui.dp(1.0f), offerLedBox.w, ledTitleH }, ui.dp(9.0f), retro ? pal.warningAccent : theme.textDim, MuiAlign::Center, MuiAlign::Center);
        muiDrawTextAligned(requestTitle, { reqLedBox.x, ledHeaderRect.y + ui.dp(1.0f), reqLedBox.w, ledTitleH }, ui.dp(9.0f), retro ? pal.warningAccent : theme.textDim, MuiAlign::Center, MuiAlign::Center);
        bool offerShort = !view.partyMemberBarter && view.offerValue < view.requestValue;
        muiSkinDrawLedNumber(offerLedBox, ui.pixelsPerDp, std::to_string(view.offerValue), offerShort);
        muiSkinDrawLedNumber(reqLedBox, ui.pixelsPerDp, std::to_string(view.requestValue), false);

        // Filters.
        muiItemFilterRow(ui, "barter.filter.player", { playerX, filterY, sideWidth, filterHeight }, &playerFilter);
        muiItemFilterRow(ui, "barter.filter.barterer", { bartererX, filterY, sideWidth, filterHeight }, &bartererFilter);

        // Table balance indicator / scale icon in center filter row.
        MuiRect midFilterRect = { offerX, filterY, requestX + unit - offerX, filterHeight };
        if (retro) {
            muiSkinDrawCrtPanel(midFilterRect, ui.pixelsPerDp, false);
        }
        MuiRect midInner = midFilterRect.inset(ui.dp(4.0f), ui.dp(2.0f));
        float scaleW = std::min(ui.dp(28.0f), midInner.w * 0.28f);
        MuiRect scaleRect = { midInner.x, midInner.y, scaleW, midInner.h };
        drawBalanceScale(scaleRect, ui.pixelsPerDp, view.offerValue, view.requestValue, view.partyMemberBarter);

        std::u32string diffStr;
        MuiColor diffColor = pal.phosphorPrimary;
        if (view.partyMemberBarter) {
            diffStr = number(view.offerValue) + U" lb / " + number(view.requestValue) + U" lb";
        } else {
            int64_t delta = static_cast<int64_t>(view.offerValue) - static_cast<int64_t>(view.requestValue);
            int64_t absDelta = delta < 0 ? -delta : delta;
            diffStr = (delta >= 0 ? U"+$" : U"-$") + number(absDelta);
            diffColor = delta >= 0 ? pal.phosphorBright : pal.dangerBorder;
        }
        MuiRect diffTextRect = { scaleRect.right() + ui.dp(4.0f), midInner.y, std::max(0.0f, midInner.right() - (scaleRect.right() + ui.dp(4.0f))), midInner.h };
        float diffFont = muiFitTextSize(diffStr, diffTextRect.w, ui.dp(tall ? 14.0f : 12.0f), ui.dp(8.5f));
        muiDrawTextAligned(diffStr, diffTextRect, diffFont, diffColor, MuiAlign::Center, MuiAlign::Center);

        // 4 Lists.
        buildList(ui, view, LIST_PLAYER, sideColumns, { playerX, listY, sideWidth, listHeight }, snapList != -1 && snapList != LIST_PLAYER);
        buildList(ui, view, LIST_PLAYER_TABLE, 1, { offerX, listY, unit, listHeight }, snapList != -1 && snapList != LIST_PLAYER_TABLE);
        buildList(ui, view, LIST_BARTERER_TABLE, 1, { requestX, listY, unit, listHeight }, snapList != -1 && snapList != LIST_BARTERER_TABLE);
        buildList(ui, view, LIST_BARTERER, sideColumns, { bartererX, listY, sideWidth, listHeight }, snapList != -1 && snapList != LIST_BARTERER);
        snapList = -1;

        buildInspectorStrip(ui, view, { content.x, inspectorY, content.w, inspectorHeight });

        int dragPayload = 0;
        if (ui.interactive() && !ui.dragging(&dragPayload) && muiFocusPollUiButton(MuiFocusAction::X) && focusedItem != nullptr) {
            handleQuickMove(view, focusedList, focusedItem);
        }

        // Bottom Left: Player weight / carry / caps.
        float infoSize = ui.dp(tall ? 15.0f : 12.0f);
        int weight = objectGetInventoryWeight(view.dude);
        int carry = critterGetStat(view.dude, STAT_CARRY_WEIGHT);
        std::u32string playerInfo = number(weight) + U"/" + number(carry) + U"  $" + number(itemGetTotalCaps(view.dude));
        if (playerFilter.filter != MuiItemFilter::All) {
            playerInfo += U"  (" + number(muiItemsWeight(lists[LIST_PLAYER])) + U")";
        }
        drawWeight(ui, playerInfo, { playerX, buttonY, sideWidth, bottomHeight }, infoSize, weight > carry ? kMuiOverLimit : (retro ? pal.phosphorPrimary : theme.textDim), MuiAlign::Start);

        // Bottom Right: Barterer weight / carry.
        bool over = false;
        std::u32string bartererInfo = muiCarriedText(view.barterer, &over);
        if (bartererFilter.filter != MuiItemFilter::All) {
            bartererInfo += U"  (" + number(muiItemsWeight(lists[LIST_BARTERER])) + U")";
        }
        drawWeight(ui, bartererInfo, { bartererX, buttonY, sideWidth, bottomHeight }, infoSize, over ? kMuiOverLimit : (retro ? pal.phosphorPrimary : theme.textDim), MuiAlign::End);

        // Bottom Center: 2 rows over full center width (~140-156 dp).
        // Top row (36 dp): [Offer Junk (1588)] + [Balance (1622)]
        // Bottom row (36 dp): full-width red primary [OFFER (1623)]
        MuiRect centerBottom = { offerX, buttonY, requestX + unit - offerX, bottomHeight };
        std::u32string offerLabel = muiDecodeGameText(muiText(1623, text(kTextOffer, "OFFER")));

        if (!view.partyMemberBarter) {
            bool showJunkBtn = settings.handheld.item_lock_junk;
            float topRowH = ui.dp(tall ? 38.0f : 36.0f);
            float offerRowH = ui.dp(tall ? 40.0f : 36.0f);
            float btnGap = ui.dp(4.0f);

            if (showJunkBtn) {
                float junkW = (centerBottom.w - btnGap) * 0.5f;
                MuiRect junkRect = { centerBottom.x, centerBottom.y, junkW, topRowH };
                MuiRect balRect = { junkRect.right() + btnGap, centerBottom.y, centerBottom.right() - (junkRect.right() + btnGap), topRowH };

                std::u32string junkLabel = muiDecodeGameText(muiText(1588, "Offer Junk"));
                if (ui.button("barter.offer_junk", junkRect, junkLabel, MuiButtonStyle::Normal)) {
                    BarterAction action;
                    action.type = BarterActionType::MoveAllJunk;
                    action.playerSide = true;
                    action.item = nullptr;
                    barterQueueAction(action);
                }

                std::u32string balLabel = muiDecodeGameText(muiText(1622, "Balance"));
                if (gamepadIsActive()) {
                    balLabel = gamepadHintLabel(GamepadHintButton::Select) + U" " + balLabel;
                }
                bool balTapped = ui.button("barter.balance_caps", balRect, balLabel, MuiButtonStyle::Normal);
                if (balTapped || (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Select))) {
                    BarterAction action;
                    action.type = BarterActionType::AutoBalanceCaps;
                    action.playerSide = false;
                    action.item = nullptr;
                    barterQueueAction(action);
                }
            } else {
                MuiRect balRect = { centerBottom.x, centerBottom.y, centerBottom.w, topRowH };
                std::u32string balLabel = muiDecodeGameText(muiText(1622, "Balance"));
                if (gamepadIsActive()) {
                    balLabel = gamepadHintLabel(GamepadHintButton::Select) + U" " + balLabel;
                }
                bool balTapped = ui.button("barter.balance_caps", balRect, balLabel, MuiButtonStyle::Normal);
                if (balTapped || (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Select))) {
                    BarterAction action;
                    action.type = BarterActionType::AutoBalanceCaps;
                    action.playerSide = false;
                    action.item = nullptr;
                    barterQueueAction(action);
                }
            }

            MuiRect offerRect = { centerBottom.x, centerBottom.bottom() - offerRowH, centerBottom.w, offerRowH };
            bool offerPressed = false;
            bool offerTapped = ui.touchable("barter.offer.button", offerRect, &offerPressed);
            bool offerFocused = ui.isFocused("barter.offer.button");
            if (retro) {
                muiSkinDrawRedButton(offerRect, ui.pixelsPerDp, offerLabel, ui.dp(tall ? 15.0f : 13.5f), offerPressed, true, offerFocused);
            } else {
                muiFillRoundRect(offerRect, ui.dp(theme.radius), offerPressed ? theme.buttonPressed : theme.buttonPrimary);
                muiStrokeRoundRect(offerRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), offerFocused ? pal.focusBracket : theme.accent);
                float offerFont = muiFitTextSize(offerLabel, std::max(0.0f, offerRect.w - ui.dp(8.0f)), ui.dp(14.0f), ui.dp(9.0f));
                muiDrawTextAligned(offerLabel, offerRect, offerFont, theme.buttonPrimaryText, MuiAlign::Center, MuiAlign::Center);
            }
            if (offerTapped) {
                muiSkinPlayButtonSound(true);
                barterRequest(BarterRequest::Offer);
            }
        } else {
            float offerRowH = ui.dp(tall ? 42.0f : 36.0f);
            MuiRect offerRect = { centerBottom.x, centerBottom.centerY() - offerRowH * 0.5f, centerBottom.w, offerRowH };
            bool offerPressed = false;
            bool offerTapped = ui.touchable("barter.offer.button", offerRect, &offerPressed);
            bool offerFocused = ui.isFocused("barter.offer.button");
            if (retro) {
                muiSkinDrawRedButton(offerRect, ui.pixelsPerDp, offerLabel, ui.dp(tall ? 15.0f : 13.5f), offerPressed, true, offerFocused);
            } else {
                muiFillRoundRect(offerRect, ui.dp(theme.radius), offerPressed ? theme.buttonPressed : theme.buttonPrimary);
                muiStrokeRoundRect(offerRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), offerFocused ? pal.focusBracket : theme.accent);
                muiDrawTextAligned(offerLabel, offerRect, ui.dp(14.0f), theme.buttonPrimaryText, MuiAlign::Center, MuiAlign::Center);
            }
            if (offerTapped) {
                muiSkinPlayButtonSound(true);
                barterRequest(BarterRequest::Offer);
            }
        }

        handleDrop(ui, view);
        drawDragged(ui, view);
    }

    void BarterScreen::buildInspectorStrip(MuiContext& ui, const BarterView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        if (retro) {
            muiSkinDrawCrtPanel(rect, ui.pixelsPerDp, false);
        } else {
            muiFillRoundRect(rect, ui.dp(4.0f), pal.crtBg);
            muiStrokeRoundRect(rect, ui.dp(4.0f), ui.dp(1.0f), theme.panelBorder);
        }

        MuiRect inner = rect.inset(ui.dp(8.0f), ui.dp(1.0f));
        float minTextPx = muiMinCjkTextPx(ui, 10.5f);
        if (focusedItem == nullptr) {
            std::u32string hint = muiDecodeGameText(muiText(1629, "Select an item to inspect"));
            float font = muiFitTextSize(hint, inner.w, ui.dp(tall ? 12.5f : 11.0f), compact ? minTextPx : ui.dp(8.5f));
            muiPushClip(inner);
            muiDrawTextAligned(hint, inner, font, retro ? pal.phosphorDim : theme.textDim, MuiAlign::Center, MuiAlign::Center);
            muiPopClip();
            return;
        }

        bool playerSide = focusedList == LIST_PLAYER || focusedList == LIST_PLAYER_TABLE;
        std::u32string line = muiDecodeGameText(objectGetName(focusedItem));

        if (!view.partyMemberBarter) {
            int unitPrice = ProtoId(focusedItem) == ItemProtoTypeId::Money
                ? 1
                : barterGetItemPrice(focusedItem, 1, playerSide);
            line += U"  |  " + muiDecodeGameText(muiText(1624, "Price")) + U" $" + number(unitPrice);
        }

        int wt = itemGetWeight(focusedItem);
        line += U"  |  " + muiDecodeGameText(muiText(1625, "Wt")) + U" " + number(wt) + U" lb";

        ItemType itemType = itemGetType(focusedItem);
        auto caliberText = [](Object* obj) -> std::u32string {
            CaliberType cal = ammoGetCaliber(obj);
            if (cal > CALIBER_TYPE_NONE && cal < CALIBER_TYPE_COUNT) {
                MessageListItem mli;
                mli.num = 300 + static_cast<int>(cal);
                if (messageListGetItem(&gProtoMessageList, &mli) && mli.text != nullptr && mli.text[0] != '\0') {
                    return muiDecodeGameText(mli.text);
                }
            }
            return {};
        };

        if (itemType == ITEM_TYPE_WEAPON) {
            int minD = 0;
            int maxD = 0;
            weaponGetDamageMinMax(focusedItem, &minD, &maxD);
            line += U"  |  " + muiDecodeGameText(muiText(1626, "DMG")) + U" " + number(minD) + U"-" + number(maxD);
            std::u32string cal = caliberText(focusedItem);
            if (!cal.empty()) {
                line += U" (" + cal + U")";
            }
        } else if (itemType == ITEM_TYPE_ARMOR) {
            int ac = armorGetArmorClass(focusedItem);
            line += U"  |  " + muiDecodeGameText(muiText(1627, "AC")) + U" " + number(ac);
        } else if (itemType == ITEM_TYPE_AMMO) {
            std::u32string cal = caliberText(focusedItem);
            if (!cal.empty()) {
                line += U"  |  " + muiDecodeGameText(muiText(1628, "Ammo")) + U" " + cal;
            }
        } else if (itemType == ITEM_TYPE_DRUG) {
            std::u32string desc = sanitizeSingleLineU32(itemGetDescription(focusedItem), 32);
            if (!desc.empty()) {
                line += U"  |  " + desc;
            }
        }

        float font = muiFitTextSize(line, inner.w, ui.dp(tall ? 13.0f : 11.5f), compact ? minTextPx : ui.dp(8.5f));
        muiPushClip(inner);
        muiDrawTextAligned(line, inner, font, retro ? pal.phosphorBright : theme.accent, MuiAlign::Start, MuiAlign::Center);
        muiPopClip();
    }

    void BarterScreen::buildPartyTabs(MuiContext& ui, const BarterView& view, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        partyTabRects.clear();

        // Only the player: just the name.
        if (view.party.size() <= 1) {
            muiDrawTextAligned(muiDecodeGameText(objectGetName(view.dude)), rect, ui.dp(tall ? 16.0f : 14.0f), theme.accent, MuiAlign::Start, MuiAlign::Center);
            return;
        }

        int dragPayload;
        bool dragFromPlayer = ui.dragging(&dragPayload) && dragPayload / kPayloadListStride == LIST_PLAYER;

        float gap = ui.dp(3.0f);
        int count = static_cast<int>(view.party.size());
        float width = (rect.w - gap * (count - 1)) / count;
        for (int index = 0; index < count; index++) {
            MuiRect tab = { rect.x + index * (width + gap), rect.y, width, rect.h };
            partyTabRects.push_back(tab);

            bool active = index == view.partyIndex;
            bool pressed;
            bool tapped = ui.touchable("barter.party." + std::to_string(index), tab, &pressed);

            // Tabs of other members are drop targets for player's items.
            bool reachable = inventoryPartyMemberIsReachable(view.party[index]);
            bool target = dragFromPlayer && !active && reachable;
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
                    queue(BarterActionType::SelectPartyMember, true, nullptr, index);
                } else {
                    muiNotifyPartyMemberOutOfReach(view.party[index]);
                }
            }
        }
    }

    void BarterScreen::buildList(MuiContext& ui, const BarterView& view, int list, int columns, const MuiRect& rect, bool suppressFocus)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        listRects[list] = rect;
        bool playerSide = list == LIST_PLAYER || list == LIST_PLAYER_TABLE;

        // Table columns are drop targets while dragging from their side.
        int dragPayload;
        bool dragging = ui.dragging(&dragPayload);
        int dragList = dragging ? dragPayload / kPayloadListStride : -1;
        bool target = (list == LIST_PLAYER_TABLE && dragList == LIST_PLAYER)
            || (list == LIST_PLAYER && dragList == LIST_PLAYER_TABLE)
            || (list == LIST_BARTERER_TABLE && dragList == LIST_BARTERER)
            || (list == LIST_BARTERER && dragList == LIST_BARTERER_TABLE);

        if (retro) {
            muiSkinDrawCrtPanel(rect, ui.pixelsPerDp, false);
            if (target) {
                muiStrokeRoundRect(rect, ui.dp(4.0f), ui.dp(2.0f), pal.focusBracket);
            }
        } else {
            muiFillRoundRect(rect, ui.dp(6.0f), pal.crtBg);
            muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(target ? 2.0f : 1.0f), target ? theme.accent : theme.panelBorder);
        }

        float gap = ui.dp(4.0f);
        MuiRect area = rect.inset(gap);
        float cell = compact ? (area.w - gap * (columns - 1)) / columns : cellSize;
        float cellHeight = cell;
        const std::vector<MuiListItem>& items = lists[list];
        int rows = (static_cast<int>(items.size()) + columns - 1) / columns;
        float contentHeight = rows * (cellHeight + gap);

        std::string id = kListIds[list];
        float offset = ui.scroll(id, area, contentHeight);
        bool scrolling = ui.isScrolling(id);
        // Vertical moves scroll only a list that doesn't fit.
        bool scrollable = contentHeight > area.h;

        muiPushClip(area);
        for (int index = 0; index < static_cast<int>(items.size()); index++) {
            int row = index / columns;
            int column = index % columns;
            MuiRect cellRect = { area.x + column * (cell + gap), area.y - offset + row * (cellHeight + gap), cell, cellHeight };
            if (cellRect.bottom() < area.y || cellRect.y > area.bottom()) {
                continue;
            }

            MuiRect touchRect = cellRect;
            touchRect.y = std::max(cellRect.y, area.y);
            touchRect.h = std::min(cellRect.bottom(), area.bottom()) - touchRect.y;

            std::string cellId = id + "." + std::to_string(index);
            ui.mark(id + ".pid." + std::to_string(items[index].item->pid), touchRect);
            bool pressed = false;
            bool longPressed = false;
            bool tapped = false;
            bool dragged = false;
            if (suppressFocus) {
                ui.mark(cellId, touchRect);
            } else {
                tapped = ui.touchable(cellId, touchRect, &pressed, &longPressed);
                dragged = ui.dragSource(cellId, list * kPayloadListStride + index, !scrollable);
            }

            if (ui.isFocused(cellId)) {
                focusedList = list;
                focusedItem = items[index].item;
            }

            if (longPressed && !scrolling) {
                openActionMenu(ui, list, items[index].item, ui.isFocused(cellId) && gamepadIsActive() ? &cellRect : nullptr);
            }

            if (dragged) {
                // Placeholder, the item follows the finger.
                muiStrokeRoundRect(cellRect, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);
                continue;
            }

            // With a trader, the price of one as dragging shows it (money
            // has its sum).
            int price = -1;
            if (!view.partyMemberBarter && settings.enhancements.barter_unit_price && ProtoId(items[index].item) != ItemProtoTypeId::Money) {
                price = barterGetItemPrice(items[index].item, 1, playerSide);
            }
            muiDrawItemCell(ui, cellRect, items[index].item, items[index].quantity, pressed, price);
            if (playerSide && settings.handheld.item_lock_junk) {
                bool locked = explorationUxIsItemLocked(items[index].item);
                bool junk = !locked && explorationUxIsItemJunk(items[index].item);
                if (locked || junk) {
                    std::u32string bLbl = muiDecodeGameText(muiText(locked ? 1576 : 1577, locked ? "LOCK" : "JUNK"));
                    float fSz = ui.dp(9.0f);
                    float bw = std::max(ui.dp(17.0f), muiTextWidth(bLbl, fSz) + ui.dp(5.0f));
                    MuiRect badge = { cellRect.x + ui.dp(2.5f), cellRect.y + ui.dp(2.5f), bw, ui.dp(13.0f) };
                    muiFillRoundRect(badge, ui.dp(3.0f), locked ? pal.crtBg.withAlpha(232) : pal.crtShadow.withAlpha(228));
                    muiStrokeRoundRect(badge, ui.dp(3.0f), ui.dp(1.0f), locked ? pal.focusBracket : pal.phosphorDim);
                    muiDrawTextAligned(bLbl, badge, fSz, locked ? pal.warningAccent : pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
                }
            }

            if (tapped && !scrolling) {
                handleTap(view, list, items[index].item);
            }
        }
        muiPopClip();
    }

    // Long press: the game's action menu (look, use, unload) around the
    // finger, like on the map.
    void BarterScreen::openActionMenu(MuiContext& ui, int list, Object* item, const MuiRect* anchorRect)
    {
        BarterAction action;
        action.type = BarterActionType::OpenActionMenu;
        action.playerSide = list == LIST_PLAYER || list == LIST_PLAYER_TABLE;
        action.item = item;
        action.onTable = list == LIST_PLAYER_TABLE || list == LIST_BARTERER_TABLE;
        float ax = anchorRect != nullptr ? anchorRect->centerX() : ui.pointerX();
        float ay = anchorRect != nullptr ? anchorRect->centerY() : ui.pointerY();
        muiToScreen(ax, ay, &(action.x), &(action.y));
        barterQueueAction(action);
    }

    void BarterScreen::handleQuickMove(const BarterView& view, int list, Object* item)
    {
        if (item == nullptr) {
            return;
        }
        if (list == LIST_PLAYER && !view.partyMemberBarter && explorationUxIsItemLocked(item)) {
            if (barterAllowedLockedOfferCount(view, item) <= 0) {
                soundPlayFile("iisxxxx1");
                muiNotify(muiText(1619, "Protected last/equipped locked item"), MuiNoticeKind::Warning);
                return;
            }
        }

        BarterAction action;
        action.item = item;
        action.quickMoveAll = !((list == LIST_PLAYER || list == LIST_PLAYER_TABLE) && view.dude != gDude);
        switch (list) {
        case LIST_PLAYER:
            action.type = BarterActionType::MoveToTable;
            action.playerSide = true;
            break;
        case LIST_PLAYER_TABLE:
            action.type = BarterActionType::MoveFromTable;
            action.playerSide = true;
            break;
        case LIST_BARTERER_TABLE:
            action.type = BarterActionType::MoveFromTable;
            action.playerSide = false;
            break;
        case LIST_BARTERER:
            action.type = BarterActionType::MoveToTable;
            action.playerSide = false;
            break;
        default:
            return;
        }
        barterQueueAction(action);
    }

    void BarterScreen::handleTap(const BarterView& view, int list, Object* item)
    {
        if (list == LIST_PLAYER && !view.partyMemberBarter && explorationUxIsItemLocked(item)) {
            if (barterAllowedLockedOfferCount(view, item) <= 0) {
                soundPlayFile("iisxxxx1");
                muiNotify(muiText(1619, "Protected last/equipped locked item"), MuiNoticeKind::Warning);
                return;
            }
        }
        switch (list) {
        case LIST_PLAYER:
            queue(BarterActionType::MoveToTable, true, item);
            break;
        case LIST_PLAYER_TABLE:
            queue(BarterActionType::MoveFromTable, true, item);
            break;
        case LIST_BARTERER_TABLE:
            queue(BarterActionType::MoveFromTable, false, item);
            break;
        case LIST_BARTERER:
            queue(BarterActionType::MoveToTable, false, item);
            break;
        }
    }

    void BarterScreen::handleDrop(MuiContext& ui, const BarterView& view)
    {
        int payload;
        if (!ui.dragging(&payload)) {
            return;
        }

        int list = payload / kPayloadListStride;
        int index = payload % kPayloadListStride;
        if (list < 0 || list >= LIST_COUNT || index >= static_cast<int>(lists[list].size())) {
            return;
        }
        Object* item = lists[list][index].item;

        // Player's item over another party member's tab: give it.
        if (list == LIST_PLAYER) {
            for (int tab = 0; tab < static_cast<int>(partyTabRects.size()); tab++) {
                if (tab != view.partyIndex && ui.dropped(partyTabRects[tab], nullptr)) {
                    if (inventoryPartyMemberIsReachable(view.party[tab])) {
                        queue(BarterActionType::GiveToPartyMember, true, item, tab);
                    } else {
                        muiNotifyPartyMemberOutOfReach(view.party[tab]);
                    }
                    return;
                }
            }
        }

        int target = -1;
        switch (list) {
        case LIST_PLAYER:
            target = LIST_PLAYER_TABLE;
            break;
        case LIST_PLAYER_TABLE:
            target = LIST_PLAYER;
            break;
        case LIST_BARTERER_TABLE:
            target = LIST_BARTERER;
            break;
        case LIST_BARTERER:
            target = LIST_BARTERER_TABLE;
            break;
        }

        if (target != -1 && ui.dropped(listRects[target], nullptr)) {
            handleTap(view, list, item);
        }
    }

    // Dragged item under the finger with its name, weight and price in this
    // deal (weight only when bartering with a party member).
    void BarterScreen::drawDragged(MuiContext& ui, const BarterView& view)
    {
        int payload;
        if (!ui.dragging(&payload)) {
            return;
        }

        int list = payload / kPayloadListStride;
        int index = payload % kPayloadListStride;
        if (list < 0 || list >= LIST_COUNT || index >= static_cast<int>(lists[list].size())) {
            return;
        }

        const MuiListItem& entry = lists[list][index];
        bool playerSide = list == LIST_PLAYER || list == LIST_PLAYER_TABLE;
        int price = view.partyMemberBarter ? -1 : barterGetItemPrice(entry.item, 1, playerSide);
        muiDrawDraggedItem(ui, entry.item, entry.quantity, price);
    }

} // namespace

void muiBarterInit()
{
    if (!muiIsEnabled() || gBarterScreen != nullptr) {
        return;
    }

    gBarterScreen = new BarterScreen();
    if (messageListInit(&(gBarterScreen->messageList))) {
        gBarterScreen->messageListLoaded = messageListLoadInLanguage(&(gBarterScreen->messageList), "game\\ce.msg", gameCharsetUiLanguage());
    }
    muiPush(gBarterScreen);
}

void muiBarterExit()
{
    if (gBarterScreen == nullptr) {
        return;
    }

    muiRemove(gBarterScreen);
    messageListFree(&(gBarterScreen->messageList));
    gBarterScreen->messageListLoaded = false;
    delete gBarterScreen;
    gBarterScreen = nullptr;
}

} // namespace fallout
