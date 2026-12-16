#include "mui_cheats.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "cheat_controller.h"
#include "critter.h"
#include "dev_autotest.h"
#include "fps_limiter.h"
#include "game.h"
#include "gamepad_input.h"
#include "input.h"
#include "item.h"
#include "kb.h"
#include "mui.h"
#include "mui_draw.h"
#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"
#include "object.h"
#include "settings.h"
#include "stat.h"
#include "stat_defs.h"
#include "svga.h"

namespace fallout {

namespace {

    enum class CheatCategory : int {
        Combat = 0,
        Stats = 1,
        Supply = 2,
        Sustain = 3,
        Count,
    };

    struct CategoryDef {
        CheatCategory cat;
        int msgId;
        const char* fallback;
    };

    constexpr CategoryDef kCategories[static_cast<int>(CheatCategory::Count)] = {
        { CheatCategory::Combat, 1715, "Combat" },
        { CheatCategory::Stats, 1716, "Stats" },
        { CheatCategory::Supply, 1717, "Supply" },
        { CheatCategory::Sustain, 1718, "Sustain" },
    };

    class CheatsScreen : public MuiScreen {
    public:
        CheatsScreen()
        {
            modal = true;
        }

        void build(MuiContext& ui) override;
        void back() override { finished = true; }
        void key(int keyCode) override;

    private:
        CheatCategory category = CheatCategory::Combat;
        bool resetScroll = true;

        void switchCategory(CheatCategory next);
        void buildCombatTab(MuiContext& ui, const MuiRect& rect);
        void buildStatsTab(MuiContext& ui, const MuiRect& rect);
        void buildSupplyTab(MuiContext& ui, const MuiRect& rect);
        void buildSustainTab(MuiContext& ui, const MuiRect& rect);

        bool drawActionRow(
            MuiContext& ui,
            const std::string& id,
            const MuiRect& rowRect,
            const std::u32string& title,
            const std::u32string& note,
            const std::u32string& verb,
            MuiButtonStyle style,
            bool enabled);
    };

    void CheatsScreen::key(int keyCode)
    {
        if (keyCode == KEY_ESCAPE) {
            back();
        }
    }

    void CheatsScreen::switchCategory(CheatCategory next)
    {
        if (next != category) {
            muiSkinPlayButtonSound(false);
            category = next;
            resetScroll = true;
        }
    }

    bool CheatsScreen::drawActionRow(
        MuiContext& ui,
        const std::string& id,
        const MuiRect& rowRect,
        const std::u32string& title,
        const std::u32string& note,
        const std::u32string& verb,
        MuiButtonStyle style,
        bool enabled)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        float touchMin = muiMinTouchPx(ui, 38.0f);
        float cjkMin = muiMinCjkTextPx(ui, 10.5f);

        muiFillRect({ rowRect.x, rowRect.bottom() - ui.dp(1.0f), rowRect.w, ui.dp(1.0f) }, pal.divider);

        float btnW = std::clamp(rowRect.w * 0.34f, ui.dp(92.0f), ui.dp(156.0f));
        float btnH = std::max(touchMin, rowRect.h - ui.dp(12.0f));
        MuiRect btnRect = { rowRect.right() - btnW, rowRect.centerY() - btnH * 0.5f, btnW, btnH };

        float textX = rowRect.x + ui.dp(4.0f);
        float textW = std::max(ui.dp(60.0f), btnRect.x - textX - ui.dp(10.0f));

        float titleSz = std::max(cjkMin, muiFitTextSize(title, textW, ui.dp(13.5f), cjkMin));
        if (note.empty()) {
            muiDrawTextAligned(title, { textX, rowRect.y, textW, rowRect.h }, titleSz, enabled ? pal.textPrimary : pal.textMuted, MuiAlign::Start, MuiAlign::Center);
        } else {
            float noteSz = std::max(cjkMin, muiFitTextSize(note, textW, ui.dp(11.0f), cjkMin));
            MuiRect titleRect = { textX, rowRect.y + ui.dp(4.0f), textW, ui.dp(22.0f) };
            MuiRect noteRect = { textX, titleRect.bottom(), textW, std::max(ui.dp(16.0f), rowRect.bottom() - titleRect.bottom() - ui.dp(4.0f)) };
            muiDrawTextAligned(title, titleRect, titleSz, enabled ? pal.textPrimary : pal.textMuted, MuiAlign::Start, MuiAlign::Center);
            muiDrawTextAligned(note, noteRect, noteSz, pal.textMuted, MuiAlign::Start, MuiAlign::Center);
        }

        if (!enabled) {
            muiFillRoundRect(btnRect, ui.dp(5.0f), pal.crtBg);
            muiStrokeRoundRect(btnRect, ui.dp(5.0f), ui.dp(1.0f), pal.divider);
            float lblSz = std::max(cjkMin, muiFitTextSize(verb, btnRect.w - ui.dp(8.0f), ui.dp(12.5f), cjkMin));
            muiDrawTextAligned(verb, btnRect, lblSz, pal.textMuted, MuiAlign::Center, MuiAlign::Center);
            return false;
        }

        return ui.button(id, btnRect, verb, style);
    }

    void CheatsScreen::buildCombatTab(MuiContext& ui, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        float cjkMin = muiMinCjkTextPx(ui, 10.5f);
        bool worldOk = !cheatControllerIsBlockedByModalOrMode();
        float rowH = std::max(muiMinTouchPx(ui, 38.0f) + ui.dp(18.0f), ui.dp(58.0f));
        float infoH = ui.dp(28.0f);
        float totalH = infoH + rowH * 2.0f;

        if (resetScroll) {
            ui.setScroll("cheats.rows", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("cheats.rows", rect, totalH);
        muiPushClip(rect);

        float y = rect.y - offset;
        if (gDude != nullptr) {
            int hp = critterGetHitPoints(gDude);
            int maxHp = critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS);
            int rad = critterGetRadiation(gDude);
            int psn = critterGetPoison(gDude);
            char statusBuf[128];
            std::snprintf(statusBuf, sizeof(statusBuf), "HP: %d/%d   RAD: %d   POISON: %d", hp, maxHp, rad, psn);
            muiDrawTextAligned(muiDecodeUtf8(statusBuf), { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), infoH }, std::max(cjkMin, ui.dp(11.5f)), pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
        }
        y += infoH;

        if (drawActionRow(
                ui,
                "cheats.rows.heal",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1719, "Full Heal & Uncripple")),
                muiDecodeGameText(muiText(1720, "Restore HP to max and heal crippled limbs")),
                muiDecodeGameText(muiText(1719, "Full Heal & Uncripple")),
                MuiButtonStyle::Primary,
                worldOk)) {
            muiSkinPlayButtonSound(true);
            cheatControllerEnqueue({ CheatCommandType::FullHealUncripple, 0, 0 });
        }
        y += rowH;

        if (drawActionRow(
                ui,
                "cheats.rows.cure",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1721, "Cure Poison & Radiation")),
                muiDecodeGameText(muiText(1722, "Clear poison, radiation, and radiation debuffs")),
                muiDecodeGameText(muiText(1721, "Cure Poison & Radiation")),
                MuiButtonStyle::Normal,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::CurePoisonRad, 0, 0 });
        }

        muiPopClip();
    }

    void CheatsScreen::buildStatsTab(MuiContext& ui, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        float touchMin = muiMinTouchPx(ui, 38.0f);
        float cjkMin = muiMinCjkTextPx(ui, 10.5f);
        bool worldOk = !cheatControllerIsBlockedByModalOrMode();
        float actionH = std::max(touchMin + ui.dp(12.0f), ui.dp(50.0f));
        float statH = std::max(touchMin + ui.dp(6.0f), ui.dp(46.0f));
        float infoH = ui.dp(26.0f);
        float totalH = infoH + actionH * 2.0f + statH * static_cast<float>(PRIMARY_STAT_COUNT);

        if (resetScroll) {
            ui.setScroll("cheats.rows", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("cheats.rows", rect, totalH);
        muiPushClip(rect);

        float y = rect.y - offset;
        if (gDude != nullptr) {
            int lvl = pcGetStat(PC_STAT_LEVEL);
            int xp = pcGetStat(PC_STAT_EXPERIENCE);
            int sp = pcGetStat(PC_STAT_UNSPENT_SKILL_POINTS);
            char statusBuf[128];
            std::snprintf(statusBuf, sizeof(statusBuf), "LV %d   XP %d   SP %d", lvl, xp, sp);
            muiDrawTextAligned(muiDecodeUtf8(statusBuf), { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), infoH }, std::max(cjkMin, ui.dp(11.5f)), pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
        }
        y += infoH;

        if (drawActionRow(
                ui,
                "cheats.rows.xp",
                { rect.x, y, rect.w, actionH },
                muiDecodeGameText(muiText(1725, "+5,000 XP")),
                U"",
                muiDecodeGameText(muiText(1725, "+5,000 XP")),
                MuiButtonStyle::Primary,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::AddExperience, 5000, 0 });
        }
        y += actionH;

        if (drawActionRow(
                ui,
                "cheats.rows.sp",
                { rect.x, y, rect.w, actionH },
                muiDecodeGameText(muiText(1726, "+10 Skill Points")),
                U"",
                muiDecodeGameText(muiText(1726, "+10 Skill Points")),
                MuiButtonStyle::Normal,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::AddSkillPoints, 10, 0 });
        }
        y += actionH;

        static const char* const kSpecialNames[PRIMARY_STAT_COUNT] = {
            "STR", "PER", "END", "CHA", "INT", "AGI", "LCK",
        };
        for (int i = 0; i < PRIMARY_STAT_COUNT; i++) {
            MuiRect row = { rect.x, y, rect.w, statH };
            y += statH;
            if (row.bottom() < rect.y || row.y > rect.bottom()) {
                continue;
            }
            muiFillRect({ row.x, row.bottom() - ui.dp(1.0f), row.w, ui.dp(1.0f) }, pal.divider);

            Stat st = static_cast<Stat>(i);
            const char* rawName = statGetName(st);
            std::u32string label = (rawName != nullptr && rawName[0] != '\0')
                ? muiDecodeGameText(rawName)
                : muiDecodeUtf8(kSpecialNames[i]);

            int baseVal = gDude != nullptr ? critterGetBaseStatWithTraitModifier(gDude, st) : 5;
            int effVal = gDude != nullptr ? critterGetStat(gDude, st) : baseVal;

            float stepW = std::max(touchMin, ui.dp(40.0f));
            float stepH = touchMin;
            float valW = ui.dp(48.0f);
            float cy = row.centerY() - stepH * 0.5f;
            MuiRect plusRect = { row.right() - stepW, cy, stepW, stepH };
            MuiRect valRect = { plusRect.x - valW - ui.dp(4.0f), cy, valW, stepH };
            MuiRect minusRect = { valRect.x - stepW - ui.dp(4.0f), cy, stepW, stepH };

            float lblW = std::max(ui.dp(60.0f), minusRect.x - row.x - ui.dp(10.0f));
            float lblSz = std::max(cjkMin, muiFitTextSize(label, lblW, ui.dp(13.0f), cjkMin));
            muiDrawTextAligned(label, { row.x + ui.dp(4.0f), row.y, lblW, row.h }, lblSz, pal.textPrimary, MuiAlign::Start, MuiAlign::Center);

            char valBuf[24];
            if (effVal != baseVal) {
                std::snprintf(valBuf, sizeof(valBuf), "%d(%d)", baseVal, effVal);
            } else {
                std::snprintf(valBuf, sizeof(valBuf), "%d", baseVal);
            }
            muiDrawTextAligned(muiDecodeUtf8(valBuf), valRect, std::max(cjkMin, ui.dp(12.5f)), pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);

            std::string minusId = "cheats.rows.stat." + std::to_string(i) + ".minus";
            std::string plusId = "cheats.rows.stat." + std::to_string(i) + ".plus";
            if (worldOk && baseVal > kCheatPrimaryStatMin) {
                if (ui.button(minusId, minusRect, U"-", MuiButtonStyle::Normal)) {
                    muiSkinPlayButtonSound(false);
                    cheatControllerEnqueue({ CheatCommandType::AdjustSpecial, i, -1 });
                }
            } else {
                muiFillRoundRect(minusRect, ui.dp(4.0f), pal.crtBg);
                muiStrokeRoundRect(minusRect, ui.dp(4.0f), ui.dp(1.0f), pal.divider);
                muiDrawTextAligned(U"-", minusRect, std::max(cjkMin, ui.dp(13.0f)), pal.textMuted, MuiAlign::Center, MuiAlign::Center);
            }

            if (worldOk && baseVal < kCheatPrimaryStatMax) {
                if (ui.button(plusId, plusRect, U"+", MuiButtonStyle::Normal)) {
                    muiSkinPlayButtonSound(false);
                    cheatControllerEnqueue({ CheatCommandType::AdjustSpecial, i, 1 });
                }
            } else {
                muiFillRoundRect(plusRect, ui.dp(4.0f), pal.crtBg);
                muiStrokeRoundRect(plusRect, ui.dp(4.0f), ui.dp(1.0f), pal.divider);
                muiDrawTextAligned(U"+", plusRect, std::max(cjkMin, ui.dp(13.0f)), pal.textMuted, MuiAlign::Center, MuiAlign::Center);
            }
        }

        muiPopClip();
    }

    void CheatsScreen::buildSupplyTab(MuiContext& ui, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        float touchMin = muiMinTouchPx(ui, 38.0f);
        float cjkMin = muiMinCjkTextPx(ui, 10.5f);
        bool worldOk = !cheatControllerIsBlockedByModalOrMode();
        float rowH = std::max(touchMin + ui.dp(16.0f), ui.dp(56.0f));
        float infoH = ui.dp(26.0f);
        float totalH = infoH + rowH * 5.0f;

        if (resetScroll) {
            ui.setScroll("cheats.rows", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("cheats.rows", rect, totalH);
        muiPushClip(rect);

        float y = rect.y - offset;
        if (gDude != nullptr) {
            int caps = itemGetTotalCaps(gDude);
            int curW = objectGetInventoryWeight(gDude);
            int maxW = critterGetStat(gDude, STAT_CARRY_WEIGHT);
            char statusBuf[128];
            std::snprintf(statusBuf, sizeof(statusBuf), "CAPS: %d   WT: %d/%d", caps, curW, maxW);
            muiDrawTextAligned(muiDecodeUtf8(statusBuf), { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), infoH }, std::max(cjkMin, ui.dp(11.5f)), pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
        }
        y += infoH;

        if (drawActionRow(
                ui,
                "cheats.rows.caps1k",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1723, "+1,000 Caps")),
                U"",
                muiDecodeGameText(muiText(1723, "+1,000 Caps")),
                MuiButtonStyle::Normal,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::AddCaps, 1000, 0 });
        }
        y += rowH;

        if (drawActionRow(
                ui,
                "cheats.rows.caps10k",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1724, "+10,000 Caps")),
                U"",
                muiDecodeGameText(muiText(1724, "+10,000 Caps")),
                MuiButtonStyle::Primary,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::AddCaps, 10000, 0 });
        }
        y += rowH;

        if (drawActionRow(
                ui,
                "cheats.rows.pack_med",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1727, "Medical Supply Pack")),
                muiDecodeGameText(muiText(1728, "Stimpaks, RadAway, Rad-X, Antidote & Trauma Kits")),
                muiDecodeGameText(muiText(1717, "Supply")),
                MuiButtonStyle::Normal,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::SpawnItemPack, static_cast<int>(CheatItemPack::Medical), 0 });
        }
        y += rowH;

        if (drawActionRow(
                ui,
                "cheats.rows.pack_tech",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1729, "Explorer Tech Pack")),
                muiDecodeGameText(muiText(1730, "Stealth Boy, Motion Sensor, Shades & Energy Cells")),
                muiDecodeGameText(muiText(1717, "Supply")),
                MuiButtonStyle::Normal,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::SpawnItemPack, static_cast<int>(CheatItemPack::Tech), 0 });
        }
        y += rowH;

        if (drawActionRow(
                ui,
                "cheats.rows.pack_power",
                { rect.x, y, rect.w, rowH },
                muiDecodeGameText(muiText(1731, "Endgame Power Pack")),
                muiDecodeGameText(muiText(1732, "Advanced Power Armor, Solar Scorcher & Mega Power Fist")),
                muiDecodeGameText(muiText(1717, "Supply")),
                MuiButtonStyle::Normal,
                worldOk)) {
            muiSkinPlayButtonSound(false);
            cheatControllerEnqueue({ CheatCommandType::SpawnItemPack, static_cast<int>(CheatItemPack::Power), 0 });
        }

        muiPopClip();
    }

    void CheatsScreen::buildSustainTab(MuiContext& ui, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        float touchMin = muiMinTouchPx(ui, 38.0f);
        float cjkMin = muiMinCjkTextPx(ui, 10.5f);

        struct SustainRowDef {
            CheatSustainToggle toggle;
            int titleId;
            const char* titleFallback;
            int noteId;
            const char* noteFallback;
            bool value;
        };
        const SustainRowDef items[] = {
            { CheatSustainToggle::InfiniteCarry, 1733, "Infinite Carry Weight", 1734, "No encumbrance penalty; config-only (SAVE.DAT stays vanilla)", settings.handheld.cheat_infinite_carry },
            { CheatSustainToggle::InfiniteAp, 1735, "Infinite Combat AP", 1736, "Refills AP during player turn (auto-paused during Auto-Combat)", settings.handheld.cheat_infinite_ap },
            { CheatSustainToggle::GodMode, 1737, "God Mode (No Damage)", 1738, "Blocks player HP loss, cripple, and lethal hits at runtime", settings.handheld.cheat_god_mode },
            { CheatSustainToggle::AlwaysHit, 1739, "Always Hit (95% VATS)", 1740, "Forces 95% hit chance against hostile targets", settings.handheld.cheat_always_hit },
        };

        float rowH = std::max(touchMin + ui.dp(20.0f), ui.dp(60.0f));
        float resetBtnH = std::max(touchMin + ui.dp(4.0f), ui.dp(42.0f));
        float totalH = rowH * 4.0f + resetBtnH + ui.dp(12.0f);

        if (resetScroll) {
            ui.setScroll("cheats.rows", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("cheats.rows", rect, totalH);
        muiPushClip(rect);

        float y = rect.y - offset;
        for (int i = 0; i < 4; i++) {
            MuiRect row = { rect.x, y, rect.w, rowH };
            y += rowH;
            if (row.bottom() < rect.y || row.y > rect.bottom()) {
                continue;
            }
            muiFillRect({ row.x, row.bottom() - ui.dp(1.0f), row.w, ui.dp(1.0f) }, pal.divider);

            float swW = ui.dp(54.0f);
            float swH = touchMin;
            MuiRect swRect = { row.right() - swW, row.centerY() - swH * 0.5f, swW, swH };

            float textX = row.x + ui.dp(4.0f);
            float textW = std::max(ui.dp(60.0f), swRect.x - textX - ui.dp(10.0f));
            std::u32string title = muiDecodeGameText(muiText(items[i].titleId, items[i].titleFallback));
            std::u32string note = muiDecodeGameText(muiText(items[i].noteId, items[i].noteFallback));

            float titleSz = std::max(cjkMin, muiFitTextSize(title, textW, ui.dp(13.5f), cjkMin));
            float noteSz = std::max(cjkMin, muiFitTextSize(note, textW, ui.dp(11.0f), cjkMin));
            MuiRect titleRect = { textX, row.y + ui.dp(4.0f), textW, ui.dp(22.0f) };
            MuiRect noteRect = { textX, titleRect.bottom(), textW, std::max(ui.dp(18.0f), row.bottom() - titleRect.bottom() - ui.dp(4.0f)) };
            muiDrawTextAligned(title, titleRect, titleSz, pal.textPrimary, MuiAlign::Start, MuiAlign::Center);
            muiDrawTextAligned(note, noteRect, noteSz, pal.textMuted, MuiAlign::Start, MuiAlign::Center);

            bool on = items[i].value;
            std::string swId = "cheats.rows.sustain." + std::to_string(i);
            if (ui.toggle(swId, swRect, &on)) {
                muiSkinPlayButtonSound(false);
                cheatControllerEnqueue({ CheatCommandType::SetSustainToggle, static_cast<int>(items[i].toggle), on ? 1 : 0 });
            }
        }

        y += ui.dp(6.0f);
        MuiRect resetBtn = { rect.x, y, rect.w, resetBtnH };
        if (ui.button("cheats.rows.reset_sustain", resetBtn, muiDecodeGameText(muiText(1741, "Reset All Sustain Toggles")), MuiButtonStyle::Danger)) {
            muiSkinPlayButtonSound(true);
            cheatControllerEnqueue({ CheatCommandType::ResetAllSustain, 0, 0 });
        }

        muiPopClip();
    }

    void CheatsScreen::build(MuiContext& ui)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        float touchMin = muiMinTouchPx(ui, 38.0f);
        float cjkMin = muiMinCjkTextPx(ui, 10.5f);
        ui.dim();

        MuiRect safe = ui.safeRect().inset(ui.dp(8.0f));
        float cardW = std::min(safe.w, ui.dp(680.0f));
        float cardH = std::min(safe.h, ui.dp(520.0f));
        MuiRect card = { safe.centerX() - cardW * 0.5f, safe.centerY() - cardH * 0.5f, cardW, cardH };

        if (ui.tappedOutside(card)) {
            back();
        }

        ui.region(card);
        std::u32string title = muiDecodeGameText(muiText(1712, "Built-in Cheats"));
        muiSkinDrawSurfacePanel(card, ui.pixelsPerDp, MuiSurfaceVariant::Window, true, title);

        float pad = ui.dp(10.0f);
        float topExtra = ui.dp(24.0f);
        MuiRect inner = { card.x + pad, card.y + pad + topExtra, card.w - pad * 2.0f, card.h - pad * 2.0f - topExtra };

        // Gamepad LB/RB category switching and X quick-reset sustain toggles.
        if (ui.interactive()) {
            if (muiFocusPollUiButton(MuiFocusAction::LB)) {
                int idx = (static_cast<int>(category) + static_cast<int>(CheatCategory::Count) - 1) % static_cast<int>(CheatCategory::Count);
                switchCategory(static_cast<CheatCategory>(idx));
            } else if (muiFocusPollUiButton(MuiFocusAction::RB)) {
                int idx = (static_cast<int>(category) + 1) % static_cast<int>(CheatCategory::Count);
                switchCategory(static_cast<CheatCategory>(idx));
            } else if (muiFocusPollUiButton(MuiFocusAction::X)) {
                muiSkinPlayButtonSound(true);
                cheatControllerEnqueue({ CheatCommandType::ResetAllSustain, 0, 0 });
            }
        }

        // 4 concise category tabs (>= 38dp tall; fits 4:3 640x480@1.5 ~92dp/tab cleanly).
        float tabH = std::max(touchMin, ui.dp(40.0f));
        float tabGap = ui.dp(6.0f);
        float tabW = (inner.w - tabGap * 3.0f) * 0.25f;
        for (int i = 0; i < static_cast<int>(CheatCategory::Count); i++) {
            MuiRect tabRect = { inner.x + i * (tabW + tabGap), inner.y, tabW, tabH };
            bool active = (category == kCategories[i].cat);
            std::string tabId = "cheats.tab." + std::to_string(i);
            std::u32string tabLabel = muiDecodeGameText(muiText(kCategories[i].msgId, kCategories[i].fallback));
            if (ui.button(tabId, tabRect, tabLabel, active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                switchCategory(kCategories[i].cat);
            }
            if (active && muiSkinIsRetroTheme() && !ui.isFocused(tabId)) {
                muiStrokeRoundRect(tabRect.inset(ui.dp(1.0f)), ui.dp(3.0f), ui.dp(1.2f), pal.warningAccent);
            }
        }

        // Footer bar: Back button (>= 38dp tall) + config-only notice.
        float footerH = std::max(touchMin, ui.dp(40.0f));
        float gap = ui.dp(8.0f);
        MuiRect footerRect = { inner.x, inner.bottom() - footerH, inner.w, footerH };
        float backW = std::min(ui.dp(120.0f), footerRect.w * 0.34f);
        MuiRect backRect = { footerRect.right() - backW, footerRect.y, backW, footerRect.h };
        if (ui.button("cheats.back", backRect, muiDecodeGameText(muiText(1326, "Back")), MuiButtonStyle::Normal)) {
            muiSkinPlayButtonSound(false);
            back();
        }
        MuiRect hintRect = { footerRect.x + ui.dp(4.0f), footerRect.y, std::max(ui.dp(40.0f), backRect.x - footerRect.x - ui.dp(10.0f)), footerRect.h };
        std::u32string hintText = muiDecodeGameText(muiText(1734, "No encumbrance penalty; config-only (SAVE.DAT stays vanilla)"));
        float hintSz = std::max(cjkMin, muiFitTextSize(hintText, hintRect.w, ui.dp(11.0f), cjkMin));
        muiDrawTextAligned(hintText, hintRect, hintSz, pal.textMuted, MuiAlign::Start, MuiAlign::Center);

        // Recessed CRT content area.
        MuiRect bodyRect = { inner.x, inner.y + tabH + gap, inner.w, std::max(ui.dp(60.0f), footerRect.y - gap - (inner.y + tabH + gap)) };
        muiSkinDrawSurfacePanel(bodyRect, ui.pixelsPerDp, MuiSurfaceVariant::RecessedCrt);
        MuiRect contentRect = bodyRect.inset(ui.dp(6.0f));

        switch (category) {
        case CheatCategory::Combat:
            buildCombatTab(ui, contentRect);
            break;
        case CheatCategory::Stats:
            buildStatsTab(ui, contentRect);
            break;
        case CheatCategory::Supply:
            buildSupplyTab(ui, contentRect);
            break;
        case CheatCategory::Sustain:
            buildSustainTab(ui, contentRect);
            break;
        case CheatCategory::Count:
            break;
        }
    }

} // namespace

void muiCheatsScreenRun()
{
    if (!settings.handheld.cheats_enabled) {
        return;
    }

    if (cheatControllerIsBlockedByModalOrMode()) {
        CheatWorldContext ctx = cheatControllerCaptureWorldContext();
        if (ctx.inventoryOrDialogBlocking) {
            muiNotify(muiText(1743, "Close dialog, barter, loot, or inventory before editing"), MuiNoticeKind::Warning);
        } else {
            muiNotify(muiText(1714, "Available in-game only"), MuiNoticeKind::Warning);
        }
        return;
    }

    CheatsScreen screen;
    muiPush(&screen);
    screen.animated = true;

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE || (gamepadIsActive() && gamepadUiJustPressed(GamepadButton::B))) {
            screen.back();
        } else if (keyCode != -1) {
            screen.key(keyCode);
        }

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            screen.finished = true;
        }

        devAutotestTick();
        renderPresent();

        // Execute queued commands strictly after renderPresent() returns.
        cheatControllerFlushPending();

        sharedFpsLimiter.throttle();
    }

    cheatControllerClearPending();
    muiRemove(&screen);
}

} // namespace fallout
