#include "mui.h"
#include "mui_focus.h"
#include "mui_icons.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

#include "combat.h"
#include "game.h"
#include "game_commands.h"
#include "game_dialog.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "inventory.h"
#include "item.h"
#include "kb.h"
#include "lips.h"
#include "message.h"
#include "mui_notify.h"
#include "object.h"
#include "pipboy.h"
#include "settings.h"
#include "skill.h"
#include "sound.h"

namespace fallout {

namespace {

    // Tab column of game screens, dp.
    constexpr float kTabColumnWidthDp = screen_plan::kTabColumnWidthDp;

    // Game screen windows (`muiScreenFrame`), dp: the largest window (the
    // size the screens' tablet layouts are made for), the least margin to
    // the screen's edges, the gap to the tab column outside (all of
    // `muiScreenPlan`), the strip past the tabs where a tap doesn't close
    // the window (the tabs have no frame; the window's padding keeps its
    // own buttons off its edge).
    constexpr float kWindowWidthDp = screen_plan::kWindowWidthDp;
    constexpr float kWindowHeightDp = screen_plan::kWindowHeightDp;
    constexpr float kWindowPaddingDp = screen_plan::kWindowPaddingDp;
    constexpr float kWindowMarginDp = screen_plan::kWindowMarginDp;
    constexpr float kWindowTabsGapDp = screen_plan::kWindowTabsGapDp;
    constexpr float kWindowRadiusDp = 12.0f;
    constexpr float kWindowTabsSlopDp = 8.0f;
    constexpr Uint8 kWindowAlpha = 247;

    // A window shown again within this time (another game screen's tab)
    // keeps the world dark instead of fading it in anew, ms.
    constexpr unsigned int kWindowContinueMs = 1000;

    // When a window was last drawn (`muiScreenFrame`), the opening of the
    // screen that drew it, whether that one went on from another window.
    unsigned int gWindowShownTime = 0;
    unsigned int gWindowOpenTime = 0;
    bool gWindowContinued = false;

    // Talk in windows: the left column (the speaker picture over the reply
    // or the party member's panel) at most, the party member's hands' item
    // cells at most, dp.
    constexpr float kTallLeftColumnDp = 460.0f;
    constexpr float kPartyHandCellDp = 96.0f;

    const MuiColor kBackground = muiRgb(0x060A07);
    const MuiColor kReactionGood = muiRgb(0x78B4FF);
    const MuiColor kReactionBad = muiRgb(0xFF6E5E);

    // Changed, not applied yet (sections, settings).
    const MuiColor kSectionMarkColor = muiRgb(0xFFB000);

    // Texts in `game\ce.msg`.
    constexpr int kTextPartyOrders = 160;
    constexpr int kTextPartyStats = 172;
    constexpr int kTextPartyBestWeapon = 182;
    constexpr int kTextPartyBestArmor = 183;
    constexpr int kTextPartyDisposition = 184;
    constexpr int kTextPartyDispositions = 185;
    constexpr int kTextPartyNoWeapon = 382;
    constexpr int kTextPartyNoArmor = 383;
    constexpr int kTextPartyWearsNoArmor = 384;
    constexpr int kTextPartyBest = 385;
    constexpr int kTextTrade = 1325;
    constexpr int kTextHistory = 1390;
    constexpr int kTextReplayVoice = 1391;
    constexpr int kTextDialogHistory = 1392;
    constexpr int kTextNoHistory = 1412;

    uint64_t hashOptionText(const char* text)
    {
        uint64_t h = 14695981039346656037ULL;
        if (text != nullptr) {
            for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p != '\0'; ++p) {
                h ^= *p;
                h *= 1099511628211ULL;
            }
        }
        return h;
    }

    float dialogTextScaleFactor()
    {
        static const float kTierMult[3] = { 1.0f, 1.18f, 1.36f };
        int tier = std::clamp(settings.handheld.dialog_font_tier, 0, 2);
        return std::clamp((settings.touch.game_text_scale / 130.0f) * kTierMult[tier], 0.75f, 1.75f);
    }

    bool canReplayDialogVoice()
    {
        return speechIsEnabled() && gLipsData.sound != nullptr && gLipsData.markers != nullptr && gLipsData.markerCount > 0;
    }

    void replayDialogVoice()
    {
        if (!canReplayDialogVoice()) {
            return;
        }
        soundStop(gLipsData.sound);
        lipsStart();
    }

    std::u32string hintBracketLabel(GamepadHintButton btn, const std::u32string& label)
    {
        if (gamepadIsActive()) {
            return gamepadHintLabel(btn) + U" " + label;
        }
        return label;
    }

    const char* const kPartyStatFallbacks[] = { "Hit points", "Skill", "Carrying", "Melee damage", "APs", "Level", "AC", "Addict" };
    const char* const kPartyDispositionFallbacks[kPartyControlDispositionCount] = { "Custom", "Coward", "Defensive", "Aggressive", "Berserk" };

    // Icons of the party member settings (burst, run away, weapon, distance,
    // attack who, chems).
    const MuiIcon kPartySettingIcons[kPartyControlSettingCount] = {
        MuiIcon::Burst,
        MuiIcon::Back,
        MuiIcon::FilterWeapons,
        MuiIcon::Spread,
        MuiIcon::Target,
        MuiIcon::Stimpak,
    };

    std::u32string partyText(int id, const char* fallback)
    {
        return muiDecodeGameText(muiText(id, fallback));
    }

    // A row of the party member's stats (as the game's combat control
    // panel): label (index in kPartyStatFallbacks), value (none: the label
    // alone, the addiction), whether it warns.
    struct PartyStat {
        int label;
        std::string value;
        bool warning;
    };

    std::vector<PartyStat> partyStats(const PartyControlView& view)
    {
        std::vector<PartyStat> stats = {
            { 0, std::to_string(view.hitPoints) + "/" + std::to_string(view.maximumHitPoints), false },
            { 1, skillGetName(view.bestSkill), false },
            { 2, std::to_string(view.weight) + "/" + std::to_string(view.carryWeight), view.encumbered },
            { 3, std::to_string(view.meleeDamage), false },
            { 4, std::to_string(view.actionPoints) + "/" + std::to_string(view.maximumActionPoints), false },
        };
        if (view.extraInfo) {
            stats.push_back({ 5, std::to_string(view.level), false });
            stats.push_back({ 6, std::to_string(view.armorClass), false });
            if (view.addicted) {
                stats.push_back({ 7, std::string(), true });
            }
        }
        return stats;
    }

    // Talk screen: speaker (talking head or map around the speaker, drawn by
    // the game) on the left with the reply below it, options on the right,
    // tabs at the right edge. Reply, options and review scroll in their own
    // areas. Party members also get the party member control panel (the
    // game's combat control and customization panels in one): their stats
    // and equipment under the head instead of the reply, the combat
    // settings instead of the options.
    class TalkScreen : public MuiScreen {
    public:
        bool reviewOpen = false;
        bool reviewScrollToEnd = false;
        bool compactMode = false;
        std::string lastReply;
        int lastOptionCount = -1;
        unsigned int headVersion = 0;
        std::vector<unsigned char> head;
        Object* sessionSpeaker = nullptr;
        std::unordered_set<uint64_t> visitedOptionHashes;
        unsigned int lastReplyStickMs = 0;

        // Review requested by the barter screen's review tab.
        bool reviewPending = false;

        bool partyOpen = false;
        bool partyPending = false;

        bool coversScreen() override { return !muiUsesWindows(); }
        bool isGameScreen() override { return true; }

        // Closes the review or party panel (the game's talk has no back:
        // answers end it).
        void back() override
        {
            reviewOpen = false;
            partyOpen = false;
        }

        bool isActive() override
        {
            bool inDialog = GameMode::isInGameMode(GameMode::kDialog);
            if (!inDialog || gGameDialogSpeaker != sessionSpeaker) {
                visitedOptionHashes.clear();
                sessionSpeaker = inDialog ? gGameDialogSpeaker : nullptr;
            }

            bool talking = gameDialogIsTalking();
            modal = talking;
            if (!talking) {
                reviewOpen = false;
                partyOpen = false;
            } else if (reviewPending) {
                reviewPending = false;
                reviewOpen = true;
                partyOpen = false;
                reviewScrollToEnd = true;
            } else if (partyPending) {
                partyPending = false;
                partyOpen = true;
                reviewOpen = false;
            }

            if (partyOpen && !gameDialogSpeakerIsPartyMember()) {
                partyOpen = false;
            }
            return talking;
        }

        // Talk and barter screens switch without the map showing between
        // them (while the game switches neither is up).
        bool holdsFrame() override
        {
            BarterView view;
            return !gameDialogIsTalking() && gameDialogIsInBarter() && !barterGetView(&view);
        }

        void build(MuiContext& ui) override;

    private:
        void buildLeftConsole(MuiContext& ui, const MuiRect& rect, bool tall, bool compact);
        void buildHead(MuiContext& ui, const MuiRect& rect);
        void buildIconButtons(MuiContext& ui, const MuiRect& column);
        void buildReply(MuiContext& ui, const MuiRect& rect, bool tall, bool showHeaderControls);
        void buildOptions(MuiContext& ui, const MuiRect& area, bool tall);
        void buildReview(MuiContext& ui, const MuiRect& rect);
        void buildPartyMember(MuiContext& ui, const MuiRect& rect, const PartyControlView& view, bool tall, bool compact);
        void buildPartyStats(MuiContext& ui, const MuiRect& rect, const std::vector<PartyStat>& stats, int columns, float rowHeight);
        bool buildPartyHand(MuiContext& ui, const MuiRect& rect, const std::string& id, Object* item, bool weapon, bool enabled, const std::u32string& emptyText, const std::vector<std::vector<InventoryTextPart>>& details, bool row);
        void buildPartySettings(MuiContext& ui, const MuiRect& rect, const PartyControlView& view, bool tall);
        void buildPartyDispositions(MuiContext& ui, const MuiRect& rect, const PartyControlView& view, bool tall);
    };

    TalkScreen* gTalkScreen = nullptr;

    void TalkScreen::build(MuiContext& ui)
    {
        // Opaque over the map, or a window over it. No tap outside: the
        // game's talk has no back, answers end it.
        MuiScreenFrame frame = muiScreenFrame(ui, kBackground);
        const MuiRect& content = frame.content;
        const MuiRect& iconColumn = frame.tabs;
        float gap = ui.dp(10.0f);

        // New reply: show it from the top.
        const char* reply = gameDialogGetReplyText();
        int optionCount = gameDialogGetOptionCount();
        if (lastReply != reply || lastOptionCount != optionCount) {
            lastReply = reply;
            lastOptionCount = optionCount;
            ui.setScroll("talk.reply", 0.0f);
            ui.setScroll("talk.options", 0.0f);
        }

        if (ui.interactive()) {
            if (muiFocusPollUiButton(MuiFocusAction::X) && gameDialogSpeakerCanBarter()) {
                muiSkinPlayButtonSound(false);
                reviewOpen = false;
                partyOpen = false;
                gameDialogRequestBarter();
            } else if (muiFocusPollUiButton(MuiFocusAction::Y)) {
                muiSkinPlayButtonSound(false);
                reviewOpen = !reviewOpen;
                if (reviewOpen) {
                    partyOpen = false;
                    reviewScrollToEnd = true;
                }
            } else if ((muiFocusPollUiButton(MuiFocusAction::LB) || muiFocusPollUiButton(MuiFocusAction::RB))
                && gameDialogSpeakerIsPartyMember()) {
                muiSkinPlayButtonSound(false);
                partyOpen = !partyOpen;
                if (partyOpen) {
                    reviewOpen = false;
                }
            }
        }

        bool tall = muiIsTallContent(ui);
        bool compact = !tall && muiIsCompactContent(ui);
        compactMode = compact;
        PartyControlView partyView;
        bool showParty = partyOpen && gameDialogGetPartyControlView(&partyView);

        if (tall) {
            MuiRect left = { content.x, content.y, std::floor(std::min(ui.dp(kTallLeftColumnDp), content.w * 0.53f)), content.h };
            float headHeight = std::floor(std::min(left.w * 200.0f / 388.0f, content.h * 0.42f));
            left.w = std::min(left.w, std::ceil(headHeight * 388.0f / 200.0f));
            MuiRect right = { left.right() + gap, content.y, content.right() - left.right() - gap, content.h };

            buildHead(ui, { left.x, left.y, left.w, headHeight });
            MuiRect below = { left.x, left.y + headHeight + gap, left.w, left.h - headHeight - gap };
            if (showParty) {
                buildPartyMember(ui, below, partyView, true, false);
                buildPartySettings(ui, right, partyView, true);
            } else {
                buildReply(ui, below, true, true);
                if (reviewOpen) {
                    buildReview(ui, right);
                } else {
                    buildOptions(ui, right, true);
                }
            }
        } else {
            // 5.5" 16:9 widescreen radio chassis: 38% left metal viewport + 62% right dual CRT.
            // Compact 4:3/3:2 mode clamps left width and adapts party/console layout.
            float leftWidth = compact
                ? std::clamp(std::floor(content.w * 0.36f), ui.dp(146.0f), ui.dp(196.0f))
                : std::floor(content.w * 0.38f);
            MuiRect left = { content.x, content.y, leftWidth, content.h };
            MuiRect right = { left.right() + gap, content.y, content.right() - left.right() - gap, content.h };

            if (showParty) {
                float headHeight = std::min(left.w * 200.0f / 388.0f, left.h * (compact ? 0.34f : 0.46f));
                buildHead(ui, { left.x, left.y, left.w, headHeight });
                MuiRect below = { left.x, left.y + headHeight + gap, left.w, left.h - headHeight - gap };
                buildPartyMember(ui, below, partyView, false, compact);
                buildPartySettings(ui, right, partyView, false);
            } else {
                buildLeftConsole(ui, left, false, compact);
                if (reviewOpen) {
                    buildReview(ui, right);
                } else {
                    bool fontInReplyHeader = compact && gameDialogSpeakerIsPartyMember() && settings.handheld.dialog_quick_bar;
                    float replyHeight = std::floor((right.h - gap) * 0.44f);
                    MuiRect topCrt = { right.x, right.y, right.w, replyHeight };
                    MuiRect botCrt = { right.x, topCrt.bottom() + gap, right.w, right.bottom() - (topCrt.bottom() + gap) };
                    buildReply(ui, topCrt, false, fontInReplyHeader);
                    buildOptions(ui, botCrt, false);
                }
            }
        }

        buildIconButtons(ui, iconColumn);
    }

    void TalkScreen::buildLeftConsole(MuiContext& ui, const MuiRect& rect, bool tall, bool compact)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        if (retro) {
            muiSkinDrawMetalPanel(rect, ui.pixelsPerDp, true, false);
        } else {
            ui.panel(rect);
        }

        float pad = ui.dp(compact ? 6.0f : 8.0f);
        float innerGap = ui.dp(compact ? 5.0f : 6.0f);
        MuiRect inner = rect.inset(pad);

        bool canBarter = gameDialogSpeakerCanBarter();
        bool isParty = gameDialogSpeakerIsPartyMember();
        float minBtnH = muiMinTouchPx(ui, 36.0f);
        float statusH = ui.dp(26.0f);
        float minConsoleBottom = statusH + innerGap * 2.0f + minBtnH * 2.0f + innerGap;

        // Talking head viewport at top, keeping 388:200 aspect ratio while
        // guaranteeing >= 36dp button rows below on compact 4:3/3:2 screens.
        float maxHeadCap = compact ? std::max(ui.dp(56.0f), inner.h - minConsoleBottom) : inner.h * 0.50f;
        float maxHeadH = std::min(inner.w * 200.0f / 388.0f, maxHeadCap);
        MuiRect headBox = { inner.x, inner.y, inner.w, maxHeadH };
        buildHead(ui, headBox);

        float y = headBox.bottom() + innerGap;

        // Speaker name + Voice playback status LED bar.
        MuiRect statusRect = { inner.x, y, inner.w, statusH };
        if (retro) {
            muiSkinDrawCrtPanel(statusRect, ui.pixelsPerDp, false);
        } else {
            muiFillRoundRect(statusRect, ui.dp(4.0f), pal.crtBg);
        }

        bool voicePlaying = (gLipsData.flags & LipsFlags::Playing) != LipsFlags::None;
        float ledR = ui.dp(4.0f);
        float ledX = statusRect.x + ui.dp(10.0f) + ledR;
        float ledY = statusRect.centerY();
        muiFillCircle(ledX, ledY, ledR * 1.25f, pal.bezelInner);
        if (voicePlaying) {
            muiFillCircle(ledX, ledY, ledR * 1.7f, pal.phosphorPrimary.withAlpha(65));
            muiFillCircle(ledX, ledY, ledR, pal.phosphorPrimary);
            muiFillCircle(ledX - ledR * 0.25f, ledY - ledR * 0.25f, ledR * 0.35f, pal.phosphorBright);
        } else {
            muiFillCircle(ledX, ledY, ledR, pal.ledOff);
        }

        if (gGameDialogSpeaker != nullptr) {
            std::u32string speaker = muiDecodeGameText(objectGetName(gGameDialogSpeaker));
            MuiRect nameRect = { ledX + ledR + ui.dp(8.0f), statusRect.y, statusRect.right() - (ledX + ledR + ui.dp(14.0f)), statusRect.h };
            float nameSize = muiFitTextSize(speaker, nameRect.w, ui.dp(14.0f), muiMinCjkTextPx(ui, 10.5f));
            muiPushClip(nameRect);
            muiDrawTextAligned(speaker, nameRect, nameSize, retro ? pal.warningAccent : muiTheme().accent, MuiAlign::Start, MuiAlign::Center);
            muiPopClip();
        }
        y = statusRect.bottom() + innerGap;

        // Console push-buttons at the bottom of the left metal window.
        float availH = inner.bottom() - y;
        float minRowH = compact ? minBtnH : ui.dp(32.0f);
        float rowH = std::clamp((availH - innerGap) * 0.5f, minRowH, ui.dp(44.0f));
        float topRowY = inner.bottom() - rowH * 2.0f - innerGap;
        if (topRowY < y) {
            rowH = std::max((availH - innerGap) * 0.5f, compact ? minBtnH : ui.dp(26.0f));
            topRowY = y;
        }

        auto drawConsoleBtn = [&](const std::string& id, const MuiRect& r, const std::u32string& label, bool redDome, bool active, bool enabled) {
            bool pressed = false;
            bool tapped = ui.touchable(id, r, &pressed);
            bool focused = ui.isFocused(id);
            float txtSize = std::max(ui.dp(tall ? 13.0f : 12.0f), muiMinCjkTextPx(ui, 10.5f));
            if (retro) {
                if (redDome) {
                    muiSkinDrawRedButton(r, ui.pixelsPerDp, label, txtSize, pressed || active, false, false);
                } else {
                    MuiButtonStyle style = !enabled ? MuiButtonStyle::Normal : (active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal);
                    muiSkinDrawIndustrialButton(r, ui.pixelsPerDp, label, txtSize, style, pressed, false);
                    if (!enabled) {
                        muiFillRoundRect(r, ui.dp(3.0f), muiRgb(0x000000, 120));
                    }
                }
            } else {
                const MuiTheme& theme = muiTheme();
                muiFillRoundRect(r, ui.dp(6.0f), pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button));
                muiStrokeRoundRect(r, ui.dp(6.0f), ui.dp(1.0f), active ? theme.accent : theme.buttonBorder);
                muiDrawTextAligned(label, r, muiFitTextSize(label, r.w - ui.dp(8.0f), txtSize, ui.dp(9.0f)), enabled ? theme.buttonText : theme.textDim, MuiAlign::Center, MuiAlign::Center);
            }
            if (focused) {
                ui.drawFocusBrackets(r);
            }
            return tapped && enabled;
        };

        // Row 1: [X] Trade (if barterable) + [Y] History
        if (canBarter) {
            float halfW = (inner.w - innerGap) * 0.5f;
            MuiRect tradeRect = { inner.x, topRowY, halfW, rowH };
            MuiRect histRect = { tradeRect.right() + innerGap, topRowY, inner.right() - (tradeRect.right() + innerGap), rowH };
            if (drawConsoleBtn("talk.console.barter", tradeRect, hintBracketLabel(GamepadHintButton::X, partyText(kTextTrade, "Trade")), true, false, true)) {
                muiSkinPlayButtonSound(false);
                reviewOpen = false;
                partyOpen = false;
                gameDialogRequestBarter();
            }
            if (drawConsoleBtn("talk.console.history", histRect, hintBracketLabel(GamepadHintButton::Y, partyText(kTextHistory, "History")), false, reviewOpen, true)) {
                muiSkinPlayButtonSound(false);
                reviewOpen = !reviewOpen;
                if (reviewOpen) {
                    partyOpen = false;
                    reviewScrollToEnd = true;
                }
            }
        } else {
            MuiRect histRect = { inner.x, topRowY, inner.w, rowH };
            if (drawConsoleBtn("talk.console.history", histRect, hintBracketLabel(GamepadHintButton::Y, partyText(kTextHistory, "History")), false, reviewOpen, true)) {
                muiSkinPlayButtonSound(false);
                reviewOpen = !reviewOpen;
                if (reviewOpen) {
                    partyOpen = false;
                    reviewScrollToEnd = true;
                }
            }
        }

        // Row 2: [🔊] Replay Voice (+ Dialog Font Tier chip + Party Control toggle if speaker is party member).
        // In compact mode when both isParty && showFontChip, Font moves to Reply CRT header so Row 2 stays <= 2 buttons.
        float row2Y = topRowY + rowH + innerGap;
        bool hasVoice = canReplayDialogVoice();
        std::u32string replayLabel = U"♪ " + partyText(kTextReplayVoice, "Replay Voice");
        bool showFontChip = settings.handheld.dialog_quick_bar && !(compact && isParty);
        static const int kTierIds[3] = { 1531, 1532, 1533 };
        static const char* const kTierFallbacks[3] = { "Standard", "Large", "Extra Large" };
        int curTier = std::clamp(settings.handheld.dialog_font_tier, 0, 2);
        std::u32string fontLabel = partyText(1557, "Font") + U": " + partyText(kTierIds[curTier], kTierFallbacks[curTier]);

        if (isParty && showFontChip) {
            float thirdW = (inner.w - innerGap * 2.0f) / 3.0f;
            MuiRect replayRect = { inner.x, row2Y, thirdW, rowH };
            MuiRect fontRect = { replayRect.right() + innerGap, row2Y, thirdW, rowH };
            MuiRect partyRect = { fontRect.right() + innerGap, row2Y, inner.right() - (fontRect.right() + innerGap), rowH };
            if (drawConsoleBtn("talk.console.replay", replayRect, replayLabel, false, false, hasVoice)) {
                muiSkinPlayButtonSound(false);
                replayDialogVoice();
            }
            if (drawConsoleBtn("talk.console.font", fontRect, fontLabel, false, curTier > 0, true)) {
                muiSkinPlayButtonSound(false);
                settings.handheld.dialog_font_tier = (curTier + 1) % 3;
                settingsSave();
            }
            if (drawConsoleBtn("talk.console.party", partyRect, hintBracketLabel(GamepadHintButton::RB, partyText(kTextPartyOrders, "Party orders")), false, partyOpen, true)) {
                muiSkinPlayButtonSound(false);
                partyOpen = !partyOpen;
                if (partyOpen) {
                    reviewOpen = false;
                }
            }
        } else if (isParty) {
            float halfW = (inner.w - innerGap) * 0.5f;
            MuiRect replayRect = { inner.x, row2Y, halfW, rowH };
            MuiRect partyRect = { replayRect.right() + innerGap, row2Y, inner.right() - (replayRect.right() + innerGap), rowH };
            if (drawConsoleBtn("talk.console.replay", replayRect, replayLabel, false, false, hasVoice)) {
                muiSkinPlayButtonSound(false);
                replayDialogVoice();
            }
            if (drawConsoleBtn("talk.console.party", partyRect, hintBracketLabel(GamepadHintButton::RB, partyText(kTextPartyOrders, "Party orders")), false, partyOpen, true)) {
                muiSkinPlayButtonSound(false);
                partyOpen = !partyOpen;
                if (partyOpen) {
                    reviewOpen = false;
                }
            }
        } else if (showFontChip) {
            float halfW = (inner.w - innerGap) * 0.5f;
            MuiRect replayRect = { inner.x, row2Y, halfW, rowH };
            MuiRect fontRect = { replayRect.right() + innerGap, row2Y, inner.right() - (replayRect.right() + innerGap), rowH };
            if (drawConsoleBtn("talk.console.replay", replayRect, replayLabel, false, false, hasVoice)) {
                muiSkinPlayButtonSound(false);
                replayDialogVoice();
            }
            if (drawConsoleBtn("talk.console.font", fontRect, fontLabel, false, curTier > 0, true)) {
                muiSkinPlayButtonSound(false);
                settings.handheld.dialog_font_tier = (curTier + 1) % 3;
                settingsSave();
            }
        } else {
            MuiRect replayRect = { inner.x, row2Y, inner.w, rowH };
            if (drawConsoleBtn("talk.console.replay", replayRect, replayLabel, false, false, hasVoice)) {
                muiSkinPlayButtonSound(false);
                replayDialogVoice();
            }
        }
    }

    void TalkScreen::buildHead(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();

        // Talking head as the game draws it (animated, lips), or the map
        // around the speaker.
        const unsigned char* data;
        int width;
        int height;
        int pitch;
        if (!gameDialogGetHeadImage(&data, &width, &height, &pitch)) {
            return;
        }

        head.resize(static_cast<size_t>(width) * height);
        for (int row = 0; row < height; row++) {
            std::copy(data + row * pitch, data + row * pitch + width, head.begin() + row * width);
        }

        SDL_Texture* texture = muiIndexedTexture("talk.head", head.data(), width, height, ++headVersion);
        MuiRect headRect = muiFitRect(rect, static_cast<float>(width), static_cast<float>(height));
        if (muiSkinIsRetroTheme()) {
            muiSkinDrawCrtPanel(headRect, ui.pixelsPerDp, false);
            muiDrawTexture(texture, headRect.inset(ui.dp(2.0f)));
        } else {
            muiFillRoundRect(headRect, ui.dp(6.0f), muiSkinPalette().screenBg);
            muiDrawTexture(texture, headRect);
            muiStrokeRoundRect(headRect.inset(-ui.dp(1.0f)), ui.dp(6.0f), ui.dp(theme.borderWidth), theme.panelBorder);
        }
    }

    // Tabs at the right edge: talk, barter (traders only), review, party
    // member control (party members only).
    void TalkScreen::buildIconButtons(MuiContext& ui, const MuiRect& column)
    {
        MuiDialogTab active = partyOpen ? MuiDialogTab::Party : (reviewOpen ? MuiDialogTab::Review : MuiDialogTab::Talk);
        int tab = muiDialogTabs(ui, column, active, gameDialogSpeakerCanBarter(), gameDialogSpeakerIsPartyMember());
        switch (tab) {
        case static_cast<int>(MuiDialogTab::Talk):
            reviewOpen = false;
            partyOpen = false;
            break;
        case static_cast<int>(MuiDialogTab::Barter):
            reviewOpen = false;
            partyOpen = false;
            gameDialogRequestBarter();
            break;
        case static_cast<int>(MuiDialogTab::Review):
            reviewOpen = true;
            partyOpen = false;
            reviewScrollToEnd = true;
            break;
        case static_cast<int>(MuiDialogTab::Party):
            partyOpen = true;
            reviewOpen = false;
            break;
        }
    }

    void TalkScreen::buildReply(MuiContext& ui, const MuiRect& rect, bool tall, bool showHeaderControls)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        if (retro) {
            muiSkinDrawMetalPanel(rect, ui.pixelsPerDp, false, false);
            muiSkinDrawCrtPanel(rect.inset(ui.dp(4.0f)), ui.pixelsPerDp, true);
        } else {
            ui.panel(rect);
        }

        float scale = dialogTextScaleFactor();
        float minTextPx = muiMinCjkTextPx(ui, 13.5f);
        float size = std::max(ui.dp((tall ? 19.0f : 18.5f) * scale), minTextPx);
        float lineHeight = std::max(muiLineHeight(size), size * 1.42f);
        MuiRect content = tall ? rect.inset(ui.dp(18.0f), ui.dp(12.0f)) : rect.inset(ui.dp(14.0f), ui.dp(10.0f));

        // Speaker name + compact voice replay & quick font tier controls in tall mode
        // (or compact party-speaker mode where left console keeps 2 buttons/row).
        bool showTallFont = settings.handheld.dialog_quick_bar;
        bool showTallReplay = tall && canReplayDialogVoice();
        if (showHeaderControls && (gGameDialogSpeaker != nullptr || showTallFont || showTallReplay)) {
            float nameSize = ui.dp(16.0f);
            float headerH = std::max(muiLineHeight(nameSize), tall ? ui.dp(28.0f) : muiMinTouchPx(ui, 36.0f));
            float ctrlGap = ui.dp(6.0f);
            float rightX = content.right();

            if (showTallFont) {
                static const int kTierIds[3] = { 1531, 1532, 1533 };
                static const char* const kTierFallbacks[3] = { "Standard", "Large", "Extra Large" };
                int curTier = std::clamp(settings.handheld.dialog_font_tier, 0, 2);
                std::u32string fontLabel = partyText(1557, "Font") + U": " + partyText(kTierIds[curTier], kTierFallbacks[curTier]);
                float chipSize = ui.dp(11.5f);
                float chipW = std::min(content.w * (tall ? 0.34f : 0.45f), muiTextWidth(fontLabel, chipSize) + ui.dp(16.0f));
                MuiRect fontRect = { rightX - chipW, content.y, chipW, headerH };
                if (ui.button("talk.tall.font", fontRect, fontLabel, curTier > 0 ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                    muiSkinPlayButtonSound(false);
                    settings.handheld.dialog_font_tier = (curTier + 1) % 3;
                    settingsSave();
                }
                rightX = fontRect.x - ctrlGap;
            }

            if (showTallReplay) {
                std::u32string replayLabel = U"♪ " + partyText(kTextReplayVoice, "Replay Voice");
                float chipSize = ui.dp(11.5f);
                float replayW = std::min(content.w * 0.30f, muiTextWidth(replayLabel, chipSize) + ui.dp(16.0f));
                MuiRect replayRect = { rightX - replayW, content.y, replayW, headerH };
                if (ui.button("talk.tall.replay", replayRect, replayLabel, MuiButtonStyle::Normal)) {
                    muiSkinPlayButtonSound(false);
                    replayDialogVoice();
                }
                rightX = replayRect.x - ctrlGap;
            }

            if (gGameDialogSpeaker != nullptr && rightX > content.x + ui.dp(24.0f)) {
                std::u32string speaker = muiDecodeGameText(objectGetName(gGameDialogSpeaker));
                MuiRect nameRect = { content.x, content.y, rightX - content.x, headerH };
                float fitName = muiFitTextSize(speaker, nameRect.w, nameSize, muiMinCjkTextPx(ui, 11.0f));
                muiPushClip(nameRect);
                muiDrawTextAligned(speaker, nameRect, fitName, retro ? pal.warningAccent : theme.accent, MuiAlign::Start, MuiAlign::Center);
                muiPopClip();
            }

            content.y += headerH + ui.dp(4.0f);
            content.h = std::max(0.0f, content.h - (headerH + ui.dp(4.0f)));
        }

        std::vector<std::u32string> lines = muiWrapText(muiDecodeGameText(gameDialogGetReplyText()), content.w, size);
        float height = lines.size() * lineHeight;

        float offset = ui.scroll("talk.reply", content, height);
        float maxOffset = std::max(height - content.h, 0.0f);

        // Right stick directly scrolls long NPC reply text inside the top-right CRT.
        if (ui.interactive() && gamepadIsActive() && maxOffset > 0.0f) {
            float rx = 0.0f;
            float ry = 0.0f;
            gamepadRightStick(&rx, &ry);
            unsigned int dt = lastReplyStickMs != 0 && ui.now >= lastReplyStickMs ? std::min(ui.now - lastReplyStickMs, 50u) : 16u;
            if (std::fabs(ry) > 0.15f) {
                float next = std::clamp(offset + ry * ui.dp(480.0f) * (dt / 1000.0f), 0.0f, maxOffset);
                ui.setScroll("talk.reply", next);
                offset = next;
            }
        }
        lastReplyStickMs = ui.now;

        MuiColor textColor = retro ? pal.phosphorPrimary : theme.text;
        muiPushClip(content);
        float y = content.y - offset;
        for (const std::u32string& line : lines) {
            if (y + lineHeight >= content.y && y <= content.bottom()) {
                muiDrawTextAligned(line, { content.x, y, content.w, lineHeight }, size, textColor, MuiAlign::Start, MuiAlign::Center);
            }
            y += lineHeight;
        }
        muiPopClip();
    }

    void TalkScreen::buildOptions(MuiContext& ui, const MuiRect& area, bool tall)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();

        MuiRect panelRect = area;
        if (retro) {
            muiSkinDrawMetalPanel(panelRect, ui.pixelsPerDp, false, false);
            muiSkinDrawCrtPanel(panelRect.inset(ui.dp(4.0f)), ui.pixelsPerDp, true);
        } else {
            ui.panel(panelRect);
        }

        MuiRect rect = panelRect.inset(ui.dp(retro ? 10.0f : 8.0f));
        if (tall) {
            rect.w -= ui.dp(8.0f);
        }

        float scale = dialogTextScaleFactor();
        float size = std::max(ui.dp((tall ? 17.5f : 17.0f) * scale), muiMinCjkTextPx(ui, 13.5f));
        float dotAreaW = ui.dp(42.0f);
        float paddingX = ui.dp(10.0f);
        float paddingY = ui.dp(tall ? 11.0f : 9.0f);
        float gap = ui.dp(tall ? 7.0f : 6.0f);
        float minHeight = muiMinTouchPx(ui, tall ? 50.0f : 44.0f);
        float radius = ui.dp(4.0f);
        float lineHeight = std::max(muiLineHeight(size), size * 1.40f);
        float textWidth = std::max(rect.w - dotAreaW - paddingX * 2.0f, ui.dp(60.0f));

        int count = gameDialogGetOptionCount();
        std::vector<const char*> rawTexts(count);
        std::vector<uint64_t> hashes(count);
        std::vector<std::vector<std::u32string>> texts;
        std::vector<float> heights;
        texts.reserve(count);
        heights.reserve(count);
        float total = 0.0f;
        for (int index = 0; index < count; index++) {
            rawTexts[index] = gameDialogGetOptionText(index);
            hashes[index] = hashOptionText(rawTexts[index]);
            texts.push_back(muiWrapText(muiDecodeGameText(rawTexts[index]), textWidth, size));
            heights.push_back(std::max(texts.back().size() * lineHeight + paddingY * 2.0f, minHeight));
            total += heights.back() + (index > 0 ? gap : 0.0f);
        }

        float offset = ui.scroll("talk.options", rect, total);
        bool scrolling = ui.isScrolling("talk.options");

        muiPushClip(rect);
        float y = rect.y - offset;
        for (int index = 0; index < count; index++) {
            MuiRect optionRect = { rect.x, y, rect.w, heights[index] };
            y += heights[index] + gap;

            if (optionRect.bottom() < rect.y || optionRect.y > rect.bottom()) {
                continue;
            }

            // Visible part only, so a half hidden option can't be tapped
            // outside the area.
            MuiRect touchRect = optionRect;
            touchRect.y = std::max(optionRect.y, rect.y);
            touchRect.h = std::min(optionRect.bottom(), rect.bottom()) - touchRect.y;

            std::string optionId = "talk.options." + std::to_string(index);
            bool pressed = false;
            bool tapped = ui.touchable(optionId, touchRect, &pressed);
            bool focused = ui.isFocused(optionId);

            bool visited = settings.handheld.visited_dialog_dim && visitedOptionHashes.count(hashes[index]) > 0;

            if (retro) {
                MuiColor rowFill = pressed ? pal.phosphorDim.withAlpha(110) : (focused ? pal.focusWash : pal.crtBg.withAlpha(190));
                MuiColor rowBorder = pressed || focused ? pal.focusBracket : pal.bezelInner;
                muiFillRoundRect(optionRect, radius, rowFill);
                muiStrokeRoundRect(optionRect, radius, ui.dp(pressed || focused ? 1.5f : 1.0f), rowBorder);
            } else {
                muiFillRoundRect(optionRect, radius, pressed ? theme.buttonPressed : theme.button);
                muiStrokeRoundRect(optionRect, radius, ui.dp(1.0f), pressed ? theme.accent : theme.buttonBorder);
            }

            // Classic small red dot + [1]~[9] index prefix.
            float dotR = ui.dp(4.0f);
            float dotX = optionRect.x + ui.dp(12.0f);
            float firstLineCenterY = optionRect.y + (optionRect.h - texts[index].size() * lineHeight) / 2.0f + lineHeight * 0.5f;
            MuiColor dotColor = visited ? pal.dangerFill : (pressed || focused ? pal.dangerFg : pal.dangerBorder);
            muiFillCircle(dotX, firstLineCenterY, dotR * 1.2f, pal.bezelInner);
            muiFillCircle(dotX, firstLineCenterY, dotR, dotColor);

            std::u32string numLabel = index < 9
                ? U"[" + muiDecodeUtf8(std::to_string(index + 1).c_str()) + U"]"
                : U"•";
            MuiColor numColor = visited ? pal.phosphorDim : (pressed || focused ? pal.warningAccent : pal.phosphorBright);
            muiDrawTextAligned(numLabel, { dotX + dotR + ui.dp(4.0f), firstLineCenterY - lineHeight * 0.5f, ui.dp(26.0f), lineHeight }, ui.dp(13.0f), numColor, MuiAlign::Start, MuiAlign::Center);

            MuiColor color = retro ? pal.phosphorPrimary : theme.text;
            if (visited) {
                color = pal.phosphorDim;
            } else {
                switch (gameDialogGetOptionReaction(index)) {
                case 0:
                    color = kReactionGood;
                    break;
                case 2:
                    color = kReactionBad;
                    break;
                default:
                    if (retro && (pressed || focused)) {
                        color = pal.phosphorBright;
                    }
                    break;
                }
            }

            float textX = optionRect.x + dotAreaW + paddingX * 0.5f;
            float textY = optionRect.y + (optionRect.h - texts[index].size() * lineHeight) / 2.0f;
            for (const std::u32string& line : texts[index]) {
                muiDrawTextAligned(line, { textX, textY, textWidth, lineHeight }, size, color, MuiAlign::Start, MuiAlign::Center);
                textY += lineHeight;
            }

            if (focused) {
                ui.drawFocusBrackets(optionRect);
            }

            if (tapped && !scrolling) {
                visitedOptionHashes.insert(hashes[index]);
                muiSkinPlayButtonSound(false);
                gameDialogChooseOption(index);
            }
        }
        muiPopClip();
    }

    // Under the head, in the reply's panel (talk's frame stays): the party
    // member's name as the reply's header, its stats and a line, its weapon
    // and armor (an item cell, the name, "use best"). Windows: the stats in
    // two columns over the line, the hands in rows with the weapon's
    // details (beside each other where rows don't fit, 7" tablets); phones:
    // the stats in a column at the left of the line, the hands over each
    // other at its right.
    void TalkScreen::buildPartyMember(MuiContext& ui, const MuiRect& rect, const PartyControlView& view, bool tall, bool compact)
    {
        const MuiTheme& theme = muiTheme();
        if (muiSkinIsRetroTheme()) {
            muiSkinDrawMetalPanel(rect, ui.pixelsPerDp, false, false);
            muiSkinDrawCrtPanel(rect.inset(ui.dp(4.0f)), ui.pixelsPerDp, true);
        } else {
            ui.panel(rect);
        }
        MuiRect content = tall ? rect.inset(ui.dp(18.0f), ui.dp(12.0f)) : rect.inset(ui.dp(compact ? 8.0f : 10.0f), ui.dp(compact ? 6.0f : 8.0f));
        std::vector<PartyStat> stats = partyStats(view);

        float nameSize = ui.dp(tall ? 16.0f : 14.0f);
        float nameHeight = std::max(muiLineHeight(nameSize), ui.dp(tall ? 24.0f : 18.0f));
        std::u32string name = muiDecodeGameText(objectGetName(gGameDialogSpeaker));
        float lineGap = ui.dp(compact ? 6.0f : 10.0f);
        float line = ui.dp(1.0f);

        MuiRect weapon;
        MuiRect armor;
        bool rows = false;
        if (tall) {
            muiDrawTextAligned(name, { content.x, content.y, content.w, nameHeight }, muiFitTextSize(name, content.w, nameSize, ui.dp(11.0f)), theme.accent, MuiAlign::Start, MuiAlign::Center);
            float y = content.y + nameHeight + ui.dp(4.0f);

            // The stats' rows as high as the hands' biggest cells leave (a
            // little higher than their least on big screens).
            int statRows = (static_cast<int>(stats.size()) + 1) / 2;
            float handGap = ui.dp(10.0f);
            float wanted = ui.dp(kPartyHandCellDp) * 2.0f + handGap;
            float rowHeight = std::clamp((content.bottom() - y - lineGap * 2.0f - line - wanted) / statRows, ui.dp(22.0f), ui.dp(32.0f));
            buildPartyStats(ui, { content.x, y, content.w, statRows * rowHeight }, stats, 2, rowHeight);
            y += statRows * rowHeight + lineGap;

            // The hands with their line at the panel's bottom, as the
            // settings at the right end: what's left goes between them and
            // the stats, not under them.
            MuiRect hands = { content.x, y + line + lineGap, content.w, content.bottom() - y - line - lineGap };
            float cell = std::min(ui.dp(kPartyHandCellDp), (hands.h - handGap) / 2.0f);
            rows = cell >= ui.dp(52.0f);
            if (rows) {
                hands.y = content.bottom() - cell * 2.0f - handGap;
                hands.h = cell * 2.0f + handGap;
            }
            muiFillRect({ content.x, hands.y - lineGap - line, content.w, line }, theme.panelBorder);
            if (rows) {
                weapon = { hands.x, hands.y, hands.w, cell };
                armor = { hands.x, hands.y + cell + handGap, hands.w, cell };
            } else {
                float halfGap = ui.dp(12.0f);
                float half = std::floor((hands.w - halfGap) / 2.0f);
                weapon = { hands.x, hands.y, half, hands.h };
                armor = { hands.x + half + halfGap, hands.y, hands.right() - hands.x - half - halfGap, hands.h };
            }
        } else if (compact) {
            // Compact 4:3/3:2 mode: stack stats above weapon & armor across full left column width
            // instead of splitting into two 71dp horizontal strips.
            muiDrawTextAligned(name, { content.x, content.y, content.w, nameHeight }, muiFitTextSize(name, content.w, nameSize, muiMinCjkTextPx(ui, 10.5f)), theme.accent, MuiAlign::Start, MuiAlign::Center);
            float y = content.y + nameHeight + ui.dp(2.0f);
            float availH = std::max(content.bottom() - y, ui.dp(40.0f));
            float statsH = std::floor((availH - lineGap * 2.0f - line) * 0.44f);
            float rowHeight = std::clamp(statsH / std::max<size_t>(stats.size(), 1), ui.dp(16.0f), ui.dp(22.0f));
            buildPartyStats(ui, { content.x, y, content.w, statsH }, stats, 1, rowHeight);

            float lineY = y + statsH + lineGap;
            muiFillRect({ content.x, lineY, content.w, line }, theme.panelBorder);
            float handTop = lineY + line + lineGap;
            float handGap = ui.dp(4.0f);
            float handHeight = std::max((content.bottom() - handTop - handGap) / 2.0f, ui.dp(36.0f));
            weapon = { content.x, handTop, content.w, handHeight };
            armor = { content.x, handTop + handHeight + handGap, content.w, std::max(content.bottom() - (handTop + handHeight + handGap), ui.dp(36.0f)) };
        } else {
            float statsWidth = std::floor((content.w - lineGap * 2.0f - line) / 2.0f);
            muiDrawTextAligned(name, { content.x, content.y, statsWidth, nameHeight }, muiFitTextSize(name, statsWidth, nameSize, ui.dp(10.0f)), theme.accent, MuiAlign::Start, MuiAlign::Center);
            float y = content.y + nameHeight + ui.dp(2.0f);
            float rowHeight = std::clamp((content.bottom() - y) / stats.size(), ui.dp(14.0f), ui.dp(23.0f));
            buildPartyStats(ui, { content.x, y, statsWidth, content.bottom() - y }, stats, 1, rowHeight);

            float lineX = content.x + statsWidth + lineGap;
            muiFillRect({ lineX, content.y, line, content.h }, theme.panelBorder);
            float x = lineX + line + lineGap;
            float handGap = ui.dp(6.0f);
            float handHeight = (content.h - handGap) / 2.0f;
            weapon = { x, content.y, content.right() - x, handHeight };
            armor = { x, content.bottom() - handHeight, content.right() - x, handHeight };
        }

        // The weapon's damage and ammo, the armor's class (windows).
        std::vector<InventoryTextPart> damage;
        std::vector<InventoryTextPart> ammo;
        std::vector<InventoryTextPart> armorClass;
        if (tall) {
            inventoryGetWeaponParts(gGameDialogSpeaker, view.weapon, &damage, &ammo);
            inventoryGetArmorParts(view.armor, &armorClass);
        }

        if (buildPartyHand(ui, weapon, "talk.party.weapon", view.weapon, true, true, partyText(kTextPartyNoWeapon, "No weapon"), { damage, ammo }, rows)) {
            _gsound_red_butt_press(-1, 0);
            gameDialogQueuePartyControlAction(PartyControlAction::UseBestWeapon);
        }
        std::u32string noArmor = view.canEquipArmor ? partyText(kTextPartyNoArmor, "No armor") : partyText(kTextPartyWearsNoArmor, "Wears no armor");
        if (buildPartyHand(ui, armor, "talk.party.armor", view.armor, false, view.canEquipArmor, noArmor, { armorClass }, rows)) {
            _gsound_red_butt_press(-1, 0);
            gameDialogQueuePartyControlAction(PartyControlAction::UseBestArmor);
        }
    }

    // The stats in [columns] (down each column first) of [rowHeight] rows;
    // they scroll where even those don't fit.
    void TalkScreen::buildPartyStats(MuiContext& ui, const MuiRect& rect, const std::vector<PartyStat>& stats, int columns, float rowHeight)
    {
        const MuiTheme& theme = muiTheme();
        int rows = (static_cast<int>(stats.size()) + columns - 1) / columns;
        float labelSize = std::min(ui.dp(columns > 1 ? 14.0f : 15.0f), rowHeight * (columns > 1 ? 0.6f : 0.74f));
        float valueSize = columns > 1 ? std::min(ui.dp(15.0f), labelSize + ui.dp(1.0f)) : labelSize;
        float columnGap = columns > 1 ? std::min(ui.dp(28.0f), rect.w * 0.08f) : 0.0f;
        float columnWidth = (rect.w - columnGap * (columns - 1)) / columns;

        float offset = ui.scroll("talk.party.stats", rect, rows * rowHeight);
        muiPushClip(rect);
        for (size_t index = 0; index < stats.size(); index++) {
            const PartyStat& stat = stats[index];
            int column = static_cast<int>(index) / rows;
            int row = static_cast<int>(index) % rows;
            MuiRect cell = { rect.x + column * (columnWidth + columnGap), rect.y - offset + row * rowHeight, columnWidth, rowHeight };
            std::u32string label = partyText(kTextPartyStats + stat.label, kPartyStatFallbacks[stat.label]);
            MuiColor valueColor = stat.warning ? muiRgb(0xFF6E5E) : theme.text;
            if (stat.value.empty()) {
                muiDrawTextAligned(label, cell, labelSize, valueColor, MuiAlign::Start, MuiAlign::Center);
            } else {
                // The value fits beside its label (the best skill's name).
                std::u32string value = muiDecodeGameText(stat.value.c_str());
                float labelWidth = muiTextWidth(label, labelSize) + ui.dp(8.0f);
                muiDrawTextAligned(label, cell, labelSize, theme.textDim, MuiAlign::Start, MuiAlign::Center);
                muiDrawTextAligned(value, cell, muiFitTextSize(value, cell.w - labelWidth, valueSize, ui.dp(9.0f)), valueColor, MuiAlign::End, MuiAlign::Center);
            }
        }
        muiPopClip();
    }

    // Weapon or armor: its item cell (the empty slot's mark without one),
    // the name and [details] (lines of labels and values, as many as fit) -
    // in a row with the "use best" button at the right, or with the button
    // under the name (short where the whole text doesn't fit: the cell
    // tells which); returns true if the button was tapped.
    bool TalkScreen::buildPartyHand(MuiContext& ui, const MuiRect& rect, const std::string& id, Object* item, bool weapon, bool enabled, const std::u32string& emptyText, const std::vector<std::vector<InventoryTextPart>>& details, bool row)
    {
        const MuiTheme& theme = muiTheme();
        float cellSize = std::min(rect.h, ui.dp(row ? kPartyHandCellDp : 72.0f));
        MuiRect cell = { rect.x, rect.centerY() - cellSize / 2.0f, cellSize, cellSize };
        if (item != nullptr) {
            muiDrawItemImage(ui, cell, item, false);
        } else {
            muiFillRoundRect(cell, ui.dp(5.0f), theme.button);
            muiStrokeRoundRect(cell, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);
            muiDrawIcon(weapon ? MuiIcon::Use : MuiIcon::FilterArmor, cell.centerX(), cell.centerY(), std::min(cellSize * 0.45f, ui.dp(44.0f)), theme.buttonBorder);
        }

        float gap = ui.dp(row ? 14.0f : 8.0f);
        MuiRect text = { cell.right() + gap, rect.y, rect.right() - cell.right() - gap, rect.h };
        MuiRect button;
        if (row) {
            float buttonWidth = std::min(ui.dp(150.0f), text.w * 0.5f);
            float buttonHeight = std::min(ui.dp(44.0f), rect.h);
            button = { rect.right() - buttonWidth, rect.centerY() - buttonHeight / 2.0f, buttonWidth, buttonHeight };
            text.w = button.x - gap - text.x;
        } else {
            float buttonHeight = std::min(ui.dp(32.0f), rect.h * 0.45f);
            button = { text.x, 0.0f, text.w, buttonHeight };
        }

        // The name: up to two lines, one smaller before it's cut.
        float nameSize = ui.dp(row ? 16.0f : 13.0f);
        float nameLine = std::max(muiLineHeight(nameSize), ui.dp(row ? 22.0f : 16.0f));
        float detailSize = ui.dp(row ? 14.0f : 12.0f);
        float detailLine = std::max(muiLineHeight(detailSize), ui.dp(row ? 20.0f : 16.0f));
        float buttonGap = ui.dp(4.0f);
        float room = row ? rect.h : rect.h - button.h - buttonGap;
        std::u32string name = item != nullptr ? muiDecodeGameText(itemGetName(item)) : emptyText;
        std::vector<std::u32string> lines = muiWrapText(name, text.w, nameSize);
        size_t maxLines = room >= nameLine * 2.0f ? 2 : 1;
        if (maxLines == 1 && lines.size() > 1) {
            float fitted = muiFitTextSize(name, text.w, nameSize, ui.dp(10.0f));
            if (muiTextWidth(name, fitted) <= text.w) {
                lines = { name };
                nameSize = fitted;
            }
        }
        if (lines.size() > maxLines) {
            lines.resize(maxLines);
        }

        // Details: each label on its line where there's room, else the
        // parts run on; lines that don't fit left out.
        float left = room - lines.size() * nameLine;
        bool labelOnNewLine = true;
        float detailsHeight = 0.0f;
        for (const std::vector<InventoryTextPart>& parts : details) {
            detailsHeight += muiDrawTextParts(parts, text.x, 0.0f, text.w, detailLine, detailSize, true, false);
        }
        if (detailsHeight > left) {
            labelOnNewLine = false;
        }
        std::vector<float> heights;
        detailsHeight = 0.0f;
        for (const std::vector<InventoryTextPart>& parts : details) {
            float height = muiDrawTextParts(parts, text.x, 0.0f, text.w, detailLine, detailSize, labelOnNewLine, false);
            if (detailsHeight + height > left) {
                break;
            }
            heights.push_back(height);
            detailsHeight += height;
        }

        float block = lines.size() * nameLine + detailsHeight + (row ? 0.0f : buttonGap + button.h);
        float y = rect.centerY() - block / 2.0f;
        muiPushClip(text);
        for (const std::u32string& nameText : lines) {
            muiDrawTextAligned(nameText, { text.x, y, text.w, nameLine }, nameSize, item != nullptr ? theme.text : theme.textDim, MuiAlign::Start, MuiAlign::Center);
            y += nameLine;
        }
        for (size_t index = 0; index < heights.size(); index++) {
            muiDrawTextParts(details[index], text.x, y, text.w, detailLine, detailSize, labelOnNewLine, true);
            y += heights[index];
        }
        muiPopClip();
        if (!row) {
            button.y = y + buttonGap;
        }

        // Both short where either doesn't fit, so the two buttons match.
        std::u32string bestWeapon = partyText(kTextPartyBestWeapon, "Use best weapon");
        std::u32string bestArmor = partyText(kTextPartyBestArmor, "Use best armor");
        std::u32string buttonText = weapon ? bestWeapon : bestArmor;
        if (std::max(muiTextWidth(bestWeapon, ui.dp(12.0f)), muiTextWidth(bestArmor, ui.dp(12.0f))) > button.w - ui.dp(12.0f)) {
            buttonText = partyText(kTextPartyBest, "Best");
        }
        bool pressed;
        bool tapped = ui.touchable(id, button, &pressed) && enabled;
        pressed = pressed && enabled;
        muiFillRoundRect(button, ui.dp(8.0f), !enabled ? muiRgb(0x0F1C14) : (pressed ? theme.buttonPressed : theme.button));
        muiStrokeRoundRect(button, ui.dp(8.0f), ui.dp(1.0f), !enabled ? theme.panelBorder : (pressed ? theme.accent : theme.buttonBorder));
        float buttonSize = muiFitTextSize(buttonText, button.w - ui.dp(12.0f), ui.dp(row ? 14.0f : 13.0f), ui.dp(10.0f));
        muiDrawTextAligned(buttonText, button, buttonSize, enabled ? theme.buttonText : theme.textDim, MuiAlign::Center, MuiAlign::Center);
        return tapped;
    }

    // The right column: the title (in windows), the dispositions (the
    // game's presets) in a row, the six settings under them one per row
    // (their name, the value; a tap opens the values). The settings scroll
    // only if even their least rows don't fit. Their values are the chosen
    // disposition's; changing one switches to the custom one, as in the
    // game.
    void TalkScreen::buildPartySettings(MuiContext& ui, const MuiRect& rect, const PartyControlView& view, bool tall)
    {
        const MuiTheme& theme = muiTheme();
        float y = rect.y;
        if (tall) {
            float titleHeight = ui.dp(28.0f);
            std::u32string title = partyText(kTextPartyDisposition, "Disposition");
            muiDrawTextAligned(title, { rect.x, y, rect.w, titleHeight }, muiFitTextSize(title, rect.w, ui.dp(17.0f), ui.dp(11.0f)), theme.accent, MuiAlign::Start, MuiAlign::Center);
            y += titleHeight + ui.dp(8.0f);
        }
        float dispositionHeight = ui.dp(tall ? 48.0f : 36.0f);
        buildPartyDispositions(ui, { rect.x, y, rect.w, dispositionHeight }, view, tall);
        y += dispositionHeight + ui.dp(tall ? 10.0f : 6.0f);

        MuiRect area = { rect.x, y, rect.w, rect.bottom() - y };
        float rowGap = ui.dp(tall ? 8.0f : 4.0f);
        float rowHeight = std::clamp((area.h - rowGap * (kPartyControlSettingCount - 1)) / kPartyControlSettingCount,
            ui.dp(tall ? 52.0f : 40.0f), ui.dp(tall ? 96.0f : 64.0f));
        float total = rowHeight * kPartyControlSettingCount + rowGap * (kPartyControlSettingCount - 1);

        float offset = ui.scroll("talk.party", area, total);
        bool scrolling = ui.isScrolling("talk.party");

        float iconSize = ui.dp(tall ? 24.0f : 18.0f);
        float padding = ui.dp(tall ? 16.0f : 10.0f);
        float chevronWidth = ui.dp(tall ? 16.0f : 12.0f);
        float nameSize = ui.dp(tall ? 13.0f : 11.0f);
        float nameHeight = std::max(muiLineHeight(nameSize), ui.dp(tall ? 18.0f : 13.0f));
        float valueSize = ui.dp(tall ? 17.0f : 13.0f);
        float valueLine = std::max(muiLineHeight(valueSize), ui.dp(tall ? 24.0f : 17.0f));
        int maxLines = rowHeight >= nameHeight + valueLine * 2.0f + ui.dp(8.0f) ? 2 : 1;

        float textX = area.x + padding * 2.0f + iconSize;
        float textWidth = area.right() - padding - chevronWidth - ui.dp(8.0f) - textX;
        std::u32string values[kPartyControlSettingCount];
        for (int setting = 0; setting < kPartyControlSettingCount; setting++) {
            values[setting] = muiDecodeGameText(view.settings[setting] != -1
                    ? gameDialogPartyControlValueName(setting, view.settings[setting])
                    : gameDialogPartyControlNotApplicable());
        }

        // One line: the values in one size, as small as the longest needs
        // (cut below the least).
        if (maxLines == 1) {
            for (const std::u32string& value : values) {
                valueSize = std::min(valueSize, muiFitTextSize(value, textWidth, valueSize, ui.dp(10.0f)));
            }
        }

        // The settings are the custom disposition's: none without it.
        bool customizable = view.dispositionSupported[0];

        muiPushClip(area);
        for (int setting = 0; setting < kPartyControlSettingCount; setting++) {
            MuiRect row = { area.x, area.y - offset + setting * (rowHeight + rowGap), area.w, rowHeight };

            bool pressed;
            bool tapped = ui.touchable("talk.party.setting." + std::to_string(setting), row, &pressed) && customizable;
            pressed = pressed && customizable;
            muiFillRoundRect(row, ui.dp(8.0f), pressed ? theme.buttonPressed : theme.button);
            muiStrokeRoundRect(row, ui.dp(8.0f), ui.dp(1.0f), pressed ? theme.accent : theme.buttonBorder);

            muiDrawIcon(kPartySettingIcons[setting], row.x + padding + iconSize / 2.0f, row.centerY(), iconSize, customizable ? theme.accent : theme.textDim);

            MuiRect text = { textX, row.y, textWidth, row.h };
            std::u32string name = muiDecodeGameText(gameDialogPartyControlSettingName(setting));

            // Two lines where the row is high enough.
            std::vector<std::u32string> lines = maxLines == 1 ? std::vector<std::u32string> { values[setting] } : muiWrapText(values[setting], text.w, valueSize);
            if (static_cast<int>(lines.size()) > maxLines) {
                lines.resize(maxLines);
            }
            float blockHeight = nameHeight + ui.dp(2.0f) + lines.size() * valueLine;
            float ty = row.centerY() - blockHeight / 2.0f;
            muiDrawTextAligned(name, { text.x, ty, text.w, nameHeight }, muiFitTextSize(name, text.w, nameSize, ui.dp(9.0f)), theme.textDim, MuiAlign::Start, MuiAlign::Center);
            ty += nameHeight + ui.dp(2.0f);
            MuiColor valueColor = view.settings[setting] != -1 && customizable ? theme.accent : theme.textDim;
            for (const std::u32string& line : lines) {
                muiDrawTextAligned(line, { text.x, ty, text.w, valueLine }, valueSize, valueColor, MuiAlign::Start, MuiAlign::Center);
                ty += valueLine;
            }
            float chevronX = row.right() - padding - chevronWidth / 2.0f;
            float chevron = ui.dp(tall ? 5.0f : 4.0f);
            muiDrawPolyline({ { chevronX - chevron / 2.0f, row.centerY() - chevron }, { chevronX + chevron / 2.0f, row.centerY() }, { chevronX - chevron / 2.0f, row.centerY() + chevron } }, ui.dp(1.8f), theme.textDim);

            if (tapped && !scrolling) {
                _gsound_red_butt_press(-1, 0);

                std::vector<MuiActionItem> items;
                int count = gameDialogPartyControlValueCount(setting);
                for (int value = 0; value < count; value++) {
                    MuiActionItem item;
                    item.icon = kPartySettingIcons[setting];
                    item.label = muiDecodeGameText(gameDialogPartyControlValueName(setting, value));
                    item.detail = value == view.settings[setting] ? U"•" : U"";
                    item.enabled = gameDialogPartyControlValueSupported(setting, value);
                    items.push_back(item);
                }

                muiShowActionList(
                    "talk.party.values", items, row, row,
                    [setting](int value) {
                        gameDialogQueuePartyControlAction(PartyControlAction::SetSetting, setting, value);
                    },
                    []() { return gTalkScreen != nullptr && gTalkScreen->partyOpen && gameDialogIsTalking(); });
            }
        }
        muiPopClip();
    }

    // The dispositions in one row, each as wide as its name and the room
    // left shared out; the names smaller where they don't fit together.
    void TalkScreen::buildPartyDispositions(MuiContext& ui, const MuiRect& rect, const PartyControlView& view, bool tall)
    {
        const MuiTheme& theme = muiTheme();
        float gap = ui.dp(tall ? 6.0f : 4.0f);
        float padding = ui.dp(6.0f);
        float size = ui.dp(tall ? 14.0f : 12.0f);

        std::u32string labels[kPartyControlDispositionCount];
        float textWidth = 0.0f;
        for (int disposition = 0; disposition < kPartyControlDispositionCount; disposition++) {
            labels[disposition] = partyText(kTextPartyDispositions + disposition, kPartyDispositionFallbacks[disposition]);
            textWidth += muiTextWidth(labels[disposition], size);
        }
        float room = rect.w - gap * (kPartyControlDispositionCount - 1) - padding * 2.0f * kPartyControlDispositionCount;
        if (textWidth > room && textWidth > 0.0f) {
            float fitted = std::max(size * room / textWidth, ui.dp(9.0f));
            textWidth *= fitted / size;
            size = fitted;
        }
        float extra = std::max(room - textWidth, 0.0f) / kPartyControlDispositionCount;

        float x = rect.x;
        for (int disposition = 0; disposition < kPartyControlDispositionCount; disposition++) {
            float width = disposition == kPartyControlDispositionCount - 1
                ? rect.right() - x
                : muiTextWidth(labels[disposition], size) + padding * 2.0f + extra;
            MuiRect cell = { x, rect.y, width, rect.h };
            x += width + gap;
            bool supported = view.dispositionSupported[disposition];
            bool active = view.disposition == disposition;

            bool pressed;
            bool tapped = ui.touchable("talk.party.disposition." + std::to_string(disposition), cell, &pressed) && supported;
            pressed = pressed && supported;

            MuiColor fill = pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button);
            muiFillRoundRect(cell, ui.dp(tall ? 8.0f : 7.0f), fill);
            muiStrokeRoundRect(cell, ui.dp(tall ? 8.0f : 7.0f), ui.dp(1.0f), active || pressed ? theme.accent : theme.buttonBorder);

            MuiColor color = !supported ? theme.textDim : (active && !pressed ? theme.buttonPrimaryText : theme.buttonText);
            muiDrawTextAligned(labels[disposition], cell, size, color, MuiAlign::Center, MuiAlign::Center);

            if (tapped && !active) {
                _gsound_red_butt_press(-1, 0);
                gameDialogQueuePartyControlAction(PartyControlAction::SetDisposition, disposition);
            }
        }
    }

    // Everything said in this conversation, like the game's review window.
    void TalkScreen::buildReview(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool retro = muiSkinIsRetroTheme();
        if (retro) {
            muiSkinDrawMetalPanel(rect, ui.pixelsPerDp, false, true, partyText(kTextDialogHistory, "Dialog History"));
        } else {
            ui.panel(rect);
        }

        float topInset = retro ? ui.dp(28.0f) : ui.dp(10.0f);
        MuiRect crtRect = { rect.x + ui.dp(6.0f), rect.y + topInset, rect.w - ui.dp(12.0f), std::max(rect.h - topInset - ui.dp(6.0f), ui.dp(20.0f)) };
        if (retro) {
            muiSkinDrawCrtPanel(crtRect, ui.pixelsPerDp, true);
        }

        float size = std::max(ui.dp(16.0f * dialogTextScaleFactor()), muiMinCjkTextPx(ui, 13.0f));
        float lineHeight = std::max(muiLineHeight(size), size * 1.35f);
        float paragraphGap = ui.dp(8.0f);
        MuiRect content = crtRect.inset(ui.dp(12.0f), ui.dp(10.0f));

        struct Line {
            std::u32string text;
            MuiColor color;
            float gapBefore;
        };

        std::u32string speaker = gGameDialogSpeaker != nullptr ? muiDecodeGameText(objectGetName(gGameDialogSpeaker)) : U"";
        std::u32string dude = muiDecodeGameText(objectGetName(gDude));

        std::vector<Line> lines;
        int count = gameDialogGetReviewCount();
        for (int index = 0; index < count; index++) {
            const char* reply;
            const char* option;
            gameDialogGetReviewEntry(index, &reply, &option);

            bool first = true;
            for (const std::u32string& text : muiWrapText(speaker + U": " + muiDecodeGameText(reply), content.w, size)) {
                lines.push_back({ text, retro ? pal.phosphorPrimary : theme.text, first && !lines.empty() ? paragraphGap : 0.0f });
                first = false;
            }

            if (option != nullptr) {
                first = true;
                for (const std::u32string& text : muiWrapText(dude + U": " + muiDecodeGameText(option), content.w, size)) {
                    lines.push_back({ text, retro ? pal.warningAccent : theme.accent, first ? paragraphGap / 2.0f : 0.0f });
                    first = false;
                }
            }
        }

        if (lines.empty()) {
            muiDrawTextAligned(partyText(kTextNoHistory, "No history yet"), content, size, retro ? pal.phosphorDim : theme.textDim, MuiAlign::Center, MuiAlign::Center);
            reviewScrollToEnd = false;
            return;
        }

        float height = 0.0f;
        for (const Line& line : lines) {
            height += line.gapBefore + lineHeight;
        }

        if (reviewScrollToEnd) {
            ui.setScroll("talk.review", std::max(height - content.h, 0.0f));
            reviewScrollToEnd = false;
        }

        float offset = ui.scroll("talk.review", content, height);

        muiPushClip(content);
        float y = content.y - offset;
        for (const Line& line : lines) {
            y += line.gapBefore;
            if (y + lineHeight >= content.y && y <= content.bottom()) {
                muiDrawText(line.text, content.x, y, size, line.color);
            }
            y += lineHeight;
        }
        muiPopClip();
    }

} // namespace

void muiDialogLayout(MuiContext& ui, MuiRect* content, MuiRect* tabs)
{
    MuiRect safe = ui.safeRect().inset(ui.dp(screen_plan::kScreenMarginDp));
    MuiScreenPlan plan = muiCurrentScreenPlan();
    float baseSafeWidthDp = ui.safeRect().w / std::max(ui.basePixelsPerDp, 0.25f);
    float tabWidthDp = (plan.compact && baseSafeWidthDp < 480.0f)
        ? screen_plan::kCompactTabColumnWidthDp
        : kTabColumnWidthDp;
    float width = ui.dp(tabWidthDp);
    *tabs = { safe.right() - width, safe.y, width, safe.h };
    *content = { safe.x, safe.y, tabs->x - ui.dp(screen_plan::kScreenTabsGapDp) - safe.x, safe.h };
}

MuiScreenFrame muiScreenFrameLayout(MuiContext& ui)
{
    // Window or the whole screen, the layouts, the size (`muiScreenPlan`):
    // the frame and all inside it in the plan's dp. The same for every game
    // screen: tabs between them keep their size.
    MuiScreenPlan plan = muiCurrentScreenPlan();
    ui.pixelsPerDp = ui.basePixelsPerDp * plan.scale;

    MuiScreenFrame frame;
    if (!plan.windowed) {
        frame.window = ui.screenRect();
        muiDialogLayout(ui, &frame.content, &frame.tabs);
        return frame;
    }

    MuiRect safe = ui.safeRect();

    // The window: at most the size the screens are laid out for, the
    // screen's margins and the tab column outside it kept. In the UI's dp
    // like everything inside: a UI size works as a screen of that many dp
    // (at 100% a 10" tablet shows the windows' mockups as they are).
    float margin = ui.dp(kWindowMarginDp);
    float tabsWidth = ui.dp(kTabColumnWidthDp);
    float tabsGap = ui.dp(kWindowTabsGapDp);
    float width = std::min(ui.dp(kWindowWidthDp), safe.w - margin * 2.0f - tabsGap - tabsWidth);
    float height = std::min(ui.dp(kWindowHeightDp), safe.h - margin * 2.0f);
    float x = safe.centerX() - width / 2.0f;
    x = std::min(x, safe.right() - margin - tabsWidth - tabsGap - width);
    x = std::max(x, safe.x + margin);
    float y = safe.centerY() - height / 2.0f;

    frame.windowed = true;
    frame.window = { x, y, width, height };
    frame.content = frame.window.inset(ui.dp(kWindowPaddingDp));
    frame.tabs = muiTabsBeside(ui, frame.window);
    return frame;
}

bool muiIsTallContent(MuiContext& ui)
{
    return muiCurrentScreenPlan().tablet;
}

bool muiIsCompactContent(MuiContext& ui)
{
    return muiCurrentScreenPlan().compact;
}

float muiMinTouchPx(const MuiContext& ui, float wantedDp)
{
    float density = std::max(hudGetScreenDensity(), 0.25f);
    return std::max(ui.dp(wantedDp), std::ceil(wantedDp * density));
}

float muiMinCjkTextPx(const MuiContext& ui, float wantedDp)
{
    float density = std::max(hudGetScreenDensity(), 0.25f);
    return std::max(ui.dp(wantedDp), wantedDp * density);
}

MuiScreenFrame muiScreenFrame(MuiContext& ui, MuiColor background, bool overTitle)
{
    MuiScreenFrame frame = muiScreenFrameLayout(ui);
    const MuiThemePalette& pal = muiSkinPalette();
    if (!frame.windowed) {
        muiFillRect(ui.screenRect(), muiSkinIsRetroTheme() ? pal.screenBg : background);
        return frame;
    }

    // The title menu's picture instead of the world (the menu itself is
    // closed under its screens).
    if (overTitle) {
        muiDrawTitleArt(ui, ui.screenRect().x);
    }

    // Decided when the screen opens: it fades the world in, or goes on from
    // the window just closed.
    unsigned int openTime = ui.current != nullptr ? ui.current->openTime : 0;
    if (openTime != gWindowOpenTime) {
        gWindowOpenTime = openTime;
        gWindowContinued = gWindowShownTime != 0 && ui.now - gWindowShownTime < kWindowContinueMs;
    }
    gWindowShownTime = ui.now;
    // Over the title picture the window fades in as a whole (the rest of
    // the screen's build, `muiRender` resets it).
    if (overTitle && !gWindowContinued) {
        muiSetLayerAlpha(ui.appear());
    }
    ui.dim(!gWindowContinued);
    const MuiTheme& theme = muiTheme();
    if (muiSkinIsRetroTheme()) {
        muiSkinDrawMetalPanel(frame.window, ui.pixelsPerDp, true, false);
    } else {
        MuiColor fill = background.withAlpha(kWindowAlpha);
        float radius = ui.dp(kWindowRadiusDp);
        muiFillRoundRect(frame.window, radius, fill);
        muiStrokeRoundRect(frame.window, radius, ui.dp(theme.borderWidth), theme.panelBorder);
    }

    // Like the game menu: a tap past the window's edge closes it, only a
    // finger missing a tab sideways doesn't.
    MuiRect around = { frame.window.x, frame.window.y, frame.tabs.right() + ui.dp(kWindowTabsSlopDp) - frame.window.x, frame.window.h };
    ui.mark(kMuiWindowTapArea, around);
    frame.tappedOutside = settings.touch.windows_tap_outside && ui.tappedOutside(around);
    return frame;
}

MuiRect muiTabsBeside(MuiContext& ui, const MuiRect& rect)
{
    return { rect.right() + ui.dp(kWindowTabsGapDp), rect.y, ui.dp(kTabColumnWidthDp), rect.h };
}

int muiDialogTabs(MuiContext& ui, const MuiRect& column, MuiDialogTab active, bool barterAvailable, bool partyAvailable)
{
    int count = (active == MuiDialogTab::Barter ? 1 : 0) + 2 + (barterAvailable ? 1 : 0) + (partyAvailable ? 1 : 0);
    float minSz = muiMinTouchPx(ui, 36.0f);
    float size = std::min(column.w, column.h);
    float gap = ui.dp(8.0f);
    if (count > 1 && count * size + (count - 1) * gap > column.h) {
        gap = std::clamp((column.h - count * size) / (count - 1), ui.dp(2.0f), ui.dp(8.0f));
        if (count * size + (count - 1) * gap > column.h) {
            float maxFit = std::max(ui.dp(24.0f), std::floor((column.h - (count - 1) * gap) / count));
            size = std::min(size, std::max(std::min(minSz, maxFit), maxFit));
        }
    }
    float colX = column.x + (column.w - size) * 0.5f;
    float y = column.y;
    int result = -1;

    if (active == MuiDialogTab::Barter) {
        MuiRect backRect = { colX, y, size, size };
        y += size + gap;
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        bool pressed = false;
        bool tapped = ui.touchable("dialog.tab.back", backRect, &pressed);
        bool focused = ui.isFocused("dialog.tab.back");
        std::u32string label = muiDecodeGameText(muiText(1326, "Back"));
        MuiRect lblRect = { backRect.x + ui.dp(3.0f), backRect.y + backRect.h * 0.58f, backRect.w - ui.dp(6.0f), backRect.h * 0.36f };
        float fit = muiFitTextSize(label, lblRect.w, ui.dp(10.0f), ui.dp(7.5f));

        if (muiSkinIsRetroTheme()) {
            muiSkinDrawIndustrialButton(backRect, ui.pixelsPerDp, U"", 0.0f, MuiButtonStyle::AccentBorder, pressed, focused);
            MuiColor fg = pressed ? pal.phosphorBright : pal.phosphorPrimary;
            muiDrawIcon(MuiIcon::Back, backRect.centerX(), backRect.y + backRect.h * 0.38f, backRect.w * 0.36f, fg);
            muiDrawTextAligned(label, lblRect, fit, fg, MuiAlign::Center, MuiAlign::Center);
            if (focused) {
                ui.drawFocusBrackets(backRect);
            }
        } else {
            MuiColor fill = pressed ? theme.buttonPressed : theme.button;
            muiFillRoundRect(backRect, ui.dp(theme.radius), fill);
            muiStrokeRoundRect(backRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), pressed ? theme.accent : theme.buttonBorder);
            muiDrawIcon(MuiIcon::Back, backRect.centerX(), backRect.y + backRect.h * 0.38f, backRect.w * 0.36f, theme.accent);
            muiDrawTextAligned(label, lblRect, fit, theme.accent, MuiAlign::Center, MuiAlign::Center);
        }

        if (tapped) {
            _gsound_red_butt_press(-1, 0);
            result = static_cast<int>(MuiDialogTab::Talk);
        }
    }

    struct Tab {
        MuiDialogTab tab;
        const char* id;
        MuiIcon icon;
    };

    const Tab tabs[] = {
        { MuiDialogTab::Talk, "dialog.tab.talk", MuiIcon::Talk },
        { MuiDialogTab::Barter, "dialog.tab.barter", MuiIcon::Barter },
        { MuiDialogTab::Review, "dialog.tab.review", MuiIcon::Review },
        { MuiDialogTab::Party, "dialog.tab.party", MuiIcon::PartyOrders },
    };

    for (const Tab& tab : tabs) {
        if ((tab.tab == MuiDialogTab::Barter && !barterAvailable) || (tab.tab == MuiDialogTab::Party && !partyAvailable)) {
            continue;
        }

        MuiRect rect = { colX, y, size, size };
        y += size + gap;

        if (muiTabButton(ui, tab.id, rect, tab.icon, tab.tab == active)) {
            result = static_cast<int>(tab.tab);
        }
    }

    return result;
}

int muiSectionList(MuiContext& ui, const std::string& idPrefix, const MuiRect& column, const std::vector<std::u32string>& labels, int selected, const std::vector<bool>& marked, bool roomy)
{
    const MuiTheme& theme = muiTheme();
    ui.panel(column);

    MuiRect inner = column.inset(ui.dp(roomy ? 8.0f : 6.0f));
    float gap = ui.dp(4.0f);
    float height = std::min(ui.dp(roomy ? 56.0f : 46.0f), (inner.h - gap * (labels.size() - 1)) / std::max<size_t>(labels.size(), 1));
    float radius = ui.dp(theme.radius);

    int result = selected;
    for (size_t index = 0; index < labels.size(); index++) {
        MuiRect rect = { inner.x, inner.y + (height + gap) * index, inner.w, height };
        bool on = static_cast<int>(index) == selected;
        bool pressed;
        if (ui.touchable(idPrefix + "." + std::to_string(index), rect, &pressed) && !on) {
            _gsound_red_butt_press(-1, 0);
            result = static_cast<int>(index);
        }

        if (on || pressed) {
            muiFillRoundRect(rect, radius, on ? theme.buttonPrimary : theme.buttonPressed);
        }

        float padding = ui.dp(roomy ? 16.0f : 12.0f);
        float textX = rect.x + padding;
        if (index < marked.size() && marked[index]) {
            float dot = ui.dp(4.0f);
            muiFillCircle(textX + dot, rect.centerY(), dot, on ? theme.buttonPrimaryText : kSectionMarkColor);
            textX += dot * 2.0f + ui.dp(8.0f);
        }

        MuiRect textRect = { textX, rect.y, rect.right() - textX - padding, rect.h };
        float size = muiFitTextSize(labels[index], textRect.w, ui.dp(roomy ? 17.0f : 15.0f), ui.dp(11.0f));
        muiDrawTextAligned(labels[index], textRect, size, on ? theme.buttonPrimaryText : theme.text, MuiAlign::Start, MuiAlign::Center);
    }

    return result;
}

MuiGameScreenTab muiGameScreenTabs(MuiContext& ui, const MuiRect& column, const std::string& idPrefix, MuiGameScreenTab active, bool screens)
{
    struct Tab {
        MuiGameScreenTab tab;
        const char* id;
        MuiIcon icon;
    };

    const Tab tabs[] = {
        { MuiGameScreenTab::Back, "back", MuiIcon::Back },
        { MuiGameScreenTab::Inventory, "inventory", MuiIcon::Inventory },
        { MuiGameScreenTab::Character, "character", MuiIcon::Character },
        { MuiGameScreenTab::Pipboy, "pipboy", MuiIcon::Pipboy },
        { MuiGameScreenTab::Map, "map", MuiIcon::Map },
    };

    int count = screens ? 5 : 1;
    float minSz = muiMinTouchPx(ui, 36.0f);
    float size = std::min(column.w, column.h);
    float gap = ui.dp(8.0f);
    if (count > 1 && count * size + (count - 1) * gap > column.h) {
        gap = std::clamp((column.h - count * size) / (count - 1), ui.dp(2.0f), ui.dp(8.0f));
        if (count * size + (count - 1) * gap > column.h) {
            float maxFit = std::max(ui.dp(24.0f), std::floor((column.h - (count - 1) * gap) / count));
            size = std::min(size, std::max(std::min(minSz, maxFit), maxFit));
        }
    }
    float colX = column.x + (column.w - size) * 0.5f;
    MuiRect rect = { colX, column.y, size, size };
    MuiGameScreenTab result = MuiGameScreenTab::None;

    for (const Tab& tab : tabs) {
        if (tab.tab != MuiGameScreenTab::Back && !screens) {
            break;
        }

        // Game screens play the game's sound when they open.
        if (muiTabButton(ui, idPrefix + "." + tab.id, rect, tab.icon, tab.tab == active, tab.tab == MuiGameScreenTab::Back)) {
            result = tab.tab;
        }

        // In combat: what opening the inventory costs; no Pip-Boy in combat
        // or before the vault suit. The overlay is visual only; blocked taps
        // still show the game's message.
        if (tab.tab == MuiGameScreenTab::Inventory && tab.tab != active) {
            std::u32string cost;
            bool blocked = false;
            if (muiInventoryCost(&cost, &blocked)) {
                if (blocked) {
                    muiDrawUnavailableOverlay(ui, rect, muiTheme().radius);
                }
                muiDrawCostBadge(ui, rect, cost, blocked);
            }
        } else if (tab.tab == MuiGameScreenTab::Pipboy && tab.tab != active && pipboyUnavailableReason() != PipboyUnavailable::None) {
            muiDrawUnavailableOverlay(ui, rect, muiTheme().radius);
        }
        rect.y += size + gap;
    }

    return result;
}

bool muiSwitchGameScreen(MuiContext& ui, MuiGameScreenTab tab)
{
    GameCommandType command;

    switch (tab) {
    case MuiGameScreenTab::Inventory: {
        int actionPoints;
        switch (inventoryCheckOpen(gDude, &actionPoints)) {
        case InventoryOpenCheck::NotYourTurn:
            return false;
        case InventoryOpenCheck::NoActionPoints:
            inventoryReportNoActionPoints();
            return false;
        case InventoryOpenCheck::Ok:
            break;
        }
        command = GameCommandType::Inventory;
        break;
    }
    case MuiGameScreenTab::Character:
        command = GameCommandType::Character;
        break;
    case MuiGameScreenTab::Pipboy: {
        // The screen stays, the game's message says why.
        PipboyUnavailable reason = pipboyUnavailableReason();
        if (reason != PipboyUnavailable::None) {
            if (reason == PipboyUnavailable::InCombat) {
                soundPlayFile("iisxxxx1");
            }
            muiNotify(pipboyUnavailableText(reason), MuiNoticeKind::Warning);
            return false;
        }
        command = GameCommandType::Pipboy;
        break;
    }
    case MuiGameScreenTab::Map:
        command = GameCommandType::Automap;
        break;
    default:
        return false;
    }

    gameCommandPost(command);
    muiHoldFrameForSwitch(ui.current);
    return true;
}

bool muiInventoryCost(std::u32string* text, bool* blocked)
{
    int actionPoints;
    InventoryOpenCheck check = inventoryCheckOpen(gDude, &actionPoints);
    if (check == InventoryOpenCheck::NotYourTurn || actionPoints <= 0) {
        return false;
    }

    std::string value = std::to_string(actionPoints);
    *text = std::u32string(value.begin(), value.end());
    *blocked = check == InventoryOpenCheck::NoActionPoints;
    return true;
}

void muiDrawCostBadge(MuiContext& ui, const MuiRect& button, const std::u32string& text, bool warning)
{
    const MuiTheme& theme = muiTheme();
    float size = ui.dp(11.0f);
    float height = ui.dp(17.0f);
    float width = std::max(height, muiTextWidth(text, size) + ui.dp(8.0f));
    MuiRect badge = { button.right() - width + ui.dp(3.0f), button.y - ui.dp(3.0f), width, height };
    MuiColor color = warning ? muiRgb(0xFF6E5E) : theme.accent;
    muiFillRoundRect(badge, height / 2.0f, muiRgb(0x0B120D));
    muiStrokeRoundRect(badge, height / 2.0f, ui.dp(1.2f), color);
    muiDrawTextAligned(text, badge, size, color, MuiAlign::Center, MuiAlign::Center);
}

void muiDrawUnavailableOverlay(MuiContext& ui, const MuiRect& button, float radiusDp)
{
    muiFillRoundRect(button, ui.dp(radiusDp), muiRgb(0x000000, 140));
}

bool muiTabButton(MuiContext& ui, const std::string& id, const MuiRect& rect, MuiIcon icon, bool active, bool sound)
{
    const MuiTheme& theme = muiTheme();
    const MuiThemePalette& pal = muiSkinPalette();

    bool pressed;
    bool tapped = ui.touchable(id, rect, &pressed);
    bool focused = ui.isFocused(id);
    if (muiSkinIsRetroTheme()) {
        muiSkinDrawIndustrialButton(rect, ui.pixelsPerDp, U"", 0.0f, active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal, pressed, focused);
        MuiColor iconColor = active && !pressed ? pal.selectedFg : (pressed ? pal.phosphorBright : pal.phosphorPrimary);
        muiDrawIcon(icon, rect.centerX(), rect.centerY(), rect.w * 0.46f, iconColor);
        if (focused) {
            ui.drawFocusBrackets(rect);
        }
    } else {
        MuiColor fill = pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button);
        MuiColor iconColor = active && !pressed ? theme.buttonPrimaryText : theme.accent;
        muiFillRoundRect(rect, ui.dp(theme.radius), fill);
        muiStrokeRoundRect(rect, ui.dp(theme.radius), ui.dp(theme.borderWidth), pressed || active ? theme.accent : theme.buttonBorder);
        muiDrawIcon(icon, rect.centerX(), rect.centerY(), rect.w * 0.46f, iconColor);
    }

    if (tapped && !active) {
        if (sound) {
            _gsound_red_butt_press(-1, 0);
        }
        return true;
    }
    return false;
}

void muiGameDialogOpenReview()
{
    if (gTalkScreen != nullptr) {
        gTalkScreen->reviewPending = true;
    }
}

void muiGameDialogOpenParty()
{
    if (gTalkScreen != nullptr) {
        gTalkScreen->partyPending = true;
    }
}

void muiGameDialogInit()
{
    if (!muiIsEnabled() || gTalkScreen != nullptr) {
        return;
    }

    gTalkScreen = new TalkScreen();
    muiPush(gTalkScreen);
}

void muiGameDialogExit()
{
    if (gTalkScreen == nullptr) {
        return;
    }

    muiRemove(gTalkScreen);
    delete gTalkScreen;
    gTalkScreen = nullptr;
}

void muiGameDialogRecordVisitedOption(const char* optionText)
{
    if (gTalkScreen == nullptr || optionText == nullptr) {
        return;
    }
    gTalkScreen->visitedOptionHashes.insert(hashOptionText(optionText));
}

bool muiGameDialogBack()
{
    if (gTalkScreen == nullptr || (!gTalkScreen->reviewOpen && !gTalkScreen->partyOpen)) {
        return false;
    }

    gTalkScreen->reviewOpen = false;
    gTalkScreen->partyOpen = false;
    return true;
}

} // namespace fallout
