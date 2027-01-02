#include "mui.h"
#include "mui_screens.h"

#include <stdio.h>

#include <algorithm>
#include <string>

#include "app_update.h"
#include "app_version.h"
#include "art.h"
#include "error_report.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_card.h"
#include "input.h"
#include "loadsave.h"
#include "mainmenu.h"
#include "message.h"
#include "mui_disclosure.h"
#include "mui_draw.h"
#include "mui_retro_atlas.h"
#include "mui_skin.h"
#include "mui_update.h"
#include "platform_compat.h"
#include "settings.h"
#include "svga.h"

#include <SDL.h>

namespace fallout {

namespace {

    // The buttons going away before a screen opens in windows.
    constexpr unsigned int kLeaveMs = 150;

    const MuiColor kBackground = muiRgb(0x000000);

    // Texts in `game\ce.msg`.
    constexpr int kTextContinue = 214;
    constexpr int kTextLoadGame = 216;
    constexpr int kTextSettings = 217;
    constexpr int kTextExit = 218;
    constexpr int kTextNewGame = 290;
    constexpr int kTextIntro = 291;
    constexpr int kTextCredits = 292;
    constexpr int kTextChangeGame = 520;

    // The game's 640x480 menu picture (used only when the high resolution
    // one is missing) has its button plates drawn at the left: the part
    // right of them is shown.
    constexpr int kVanillaArtLeft = 215;

    // Title menu: the game's picture fit to the screen height at the right
    // edge (a wider picture shows more of itself on wider screens), buttons at
    // the left. Continue loads the save made last, the rest are the game's
    // buttons (the menu's loop runs them).
    class MainMenuScreen : public MuiScreen {
    public:
        MainMenuScreen();

        bool coversScreen() override { return true; }
        void build(MuiContext& ui) override;
        // Exit, as the game's menu does on Esc (closing the More drawer first if open).
        void back() override
        {
            if (moreDrawerOpen) {
                moreDrawerOpen = false;
                moreDrawerToggleMs = SDL_GetTicks();
                return;
            }
#ifdef __SWITCH__
            // Root title menu: Back closes More drawer or does nothing; use More > Exit to quit.
            choice = MainMenuOption::Invalid;
#else
            choice = MainMenuOption::Exit;
#endif
        }

        MainMenuOption choice = MainMenuOption::Invalid;
        // Going away in windows (`muiMainMenuLeave`): the buttons fade out
        // over the picture.
        unsigned int leaveTime = 0;
        bool pendingUpdate = false;
        bool pendingFeedback = false;

    private:
        // The save Continue loads, -1 - none (or the button is off).
        int continueSlot = -1;
        // Load game only when there's a save to load (as Continue).
        bool hasSaves = false;
        std::u32string continuePlace;
        // Progressive Disclosure secondary drawer for Intro/Credits/Feedback/Switch/Exit.
        bool moreDrawerOpen = false;
        unsigned int moreDrawerToggleMs = 0;

        void buildButtons(MuiContext& ui, const MuiRect& column);
        void buildRetroSwitchboard(MuiContext& ui, const MuiRect& safe);
        void buildLinks(MuiContext& ui, const MuiRect& safe);
        void buildGame(MuiContext& ui, const MuiRect& safe);
    };

    MainMenuScreen::MainMenuScreen()
    {
        modal = true;
        hasSaves = lsgMobileNewestSlot() != -1;

        // Where the newest save is: on Continue, and on the game's card in
        // the app's list of games (game_card.h).
        int newest = lsgMobileNewestSlot();
        std::u32string place;
        MobileSaveSlotInfo info;
        if (newest != -1 && lsgMobileGetSlotInfo(newest, &info)) {
            // Map names aren't loaded before a game starts.
            MessageList names;
            if (messageListInit(&names)) {
                char path[COMPAT_MAX_PATH];
                snprintf(path, sizeof(path), "%smap.msg", gGameMsgPath);
                if (messageListLoad(&names, path)) {
                    place = muiPlaceText(info.map, info.elevation, &names);
                }
                messageListFree(&names);
            }
            if (place.empty()) {
                place = muiDecodeGameText(info.characterName);
            }
        }

        if (settings.enhancements.main_menu_continue) {
            continueSlot = newest;
            continuePlace = place;
        }

        gameCardWrite(place);
        gameCardStarted();
    }

    void MainMenuScreen::build(MuiContext& ui)
    {
        MuiRect safe = ui.safeRect();
        float margin = ui.dp(24.0f);
        float width = muiSkinIsRetroTheme()
            ? std::clamp(safe.w * 0.40f, ui.dp(236.0f), ui.dp(344.0f))
            : std::min(ui.dp(300.0f), safe.w * 0.42f);
        MuiRect column = { safe.x + margin, safe.y + margin, width, safe.h - margin * 2.0f };
        muiDrawTitleArt(ui, column.right() + (muiSkinIsRetroTheme() ? ui.dp(8.0f) : margin));

        // The buttons fade in and out over the picture (which stays: the
        // screens opened over it in windows draw it too).
        float alpha = ui.appear();
        if (leaveTime != 0 && !muiReduceMotion()) {
            alpha = 1.0f - std::min(static_cast<float>(ui.now - leaveTime) / kLeaveMs, 1.0f);
        }
        float layer = muiLayerAlpha();
        muiSetLayerAlpha(alpha);
        if (muiSkinIsRetroTheme()) {
            buildRetroSwitchboard(ui, safe);
        } else {
            buildButtons(ui, column);
            buildLinks(ui, safe);
            buildGame(ui, safe);
        }
        muiSetLayerAlpha(layer);
    }

    void MainMenuScreen::buildRetroSwitchboard(MuiContext& ui, const MuiRect& safe)
    {
        const bool emptySavesMode = (continueSlot == -1 && !hasSaves);
        float padOuter = ui.dp(10.0f);
        float boardW = std::clamp(safe.w * 0.41f, ui.dp(244.0f), ui.dp(362.0f));
        float targetBoardH = emptySavesMode ? ui.dp(412.0f) : ui.dp(474.0f);
        float boardH = std::min(safe.h - padOuter * 2.0f, targetBoardH);
        MuiRect board = {
            safe.x + padOuter,
            safe.centerY() - boardH * 0.5f,
            boardW,
            boardH,
        };

        // Deep grounded drop shadow + tiled heavy-rust Pip-Boy / Vault-Tec riveted steel switchboard.
        muiSkinDrawCastShadow(board, ui.pixelsPerDp, 1.85f, 6.0f);
        muiSkinDrawMetalPanel(board, ui.pixelsPerDp, true, false);

        MuiRect inner = board.inset(ui.dp(18.0f), ui.dp(16.0f));
        float gap = ui.dp(9.0f);
        float y = inner.y;

        // Top riveted brass nameplate (game title / HF pack).
        float headerH = std::clamp(inner.h * 0.10f, ui.dp(28.0f), ui.dp(36.0f));
        MuiRect header = { inner.x, y, inner.w, headerH };
        muiSkinDrawTooltipFrame(header, ui.pixelsPerDp);
        std::string titleRaw = gameCardName().empty() ? "FALLOUT II · HANDHELD" : gameCardName();
        std::u32string titleStr = muiDecodeUtf8(titleRaw.c_str());
        float titleSz = muiFitTextSize(titleStr, std::max(header.w - ui.dp(18.0f), ui.dp(40.0f)), ui.dp(kUiFontSubBtnDp), ui.dp(10.0f));
        muiPushClip(header.inset(ui.dp(6.0f), 0.0f));
        muiDrawTextAligned(titleStr, { header.x + ui.dp(0.7f), header.y + ui.dp(0.9f), header.w, header.h }, titleSz, muiRgb(0x0B0804, 230), MuiAlign::Center, MuiAlign::Center);
        muiDrawTextAligned(titleStr, header, titleSz, kSkinBronze, MuiAlign::Center, MuiAlign::Center);
        muiPopClip();
        y += headerH + gap;

        // Reserve space for bottom hinge bar + ornament strip + version stamp.
        bool update = appUpdateHasRelease();
        float verH = ui.dp(13.0f);
        float bottomBarH = std::clamp(inner.h * 0.115f, ui.dp(38.0f), ui.dp(44.0f));
        float ornamentH = std::clamp(inner.h * 0.105f, ui.dp(24.0f), ui.dp(40.0f));
        float footerReserve = bottomBarH + ornamentH + verH + gap * 2.0f;
        float coreAvail = std::max(inner.bottom() - y - footerReserve, ui.dp(116.0f));

        // Unified typography sizes across main actions & secondary actions.
        const float primaryFontPx = ui.dp(kUiFontPrimaryBtnDp);
        const float subFontPx = ui.dp(kUiFontSubBtnDp);

        // L0 Core Actions:
        // - With saves: Continue hero CRT card + New Game + Load Game (+ Update).
        // - Without saves: Heroic New Game CRT card + Intro + Credits (+ Update) so the chassis
        //   always looks full, grounded, and authentic instead of a lone button floating in empty steel.
        const bool hasHeroCard = (continueSlot != -1) || emptySavesMode;
        float heroH = hasHeroCard ? std::clamp(coreAvail * 0.36f, ui.dp(60.0f), ui.dp(82.0f)) : 0.0f;
        int stdCount = emptySavesMode ? (2 + (update ? 1 : 0)) : (1 + (hasSaves ? 1 : 0) + (update ? 1 : 0));
        float remainForStd = std::max(coreAvail - (hasHeroCard ? heroH + gap : 0.0f) - gap * std::max(stdCount - 1, 0), ui.dp(64.0f));
        float btnH = std::clamp(remainForStd / static_cast<float>(std::max(stdCount, 1)), ui.dp(40.0f), ui.dp(50.0f));

        // Center L0 action stack vertically within coreAvail.
        float stackH = (hasHeroCard ? heroH + gap : 0.0f) + btnH * static_cast<float>(stdCount) + gap * std::max(stdCount - 1, 0);
        y += std::max((coreAvail - stackH) * 0.45f, 0.0f);

        // Reusable authentic 1998 Pip-Boy recessed smoked-glass CRT showcase + glossy ruby-red Bakelite start dome.
        auto drawHeroStartCard = [&](const char* id, const MuiRect& rect, const std::u32string& label, const std::u32string& subtitle) -> bool {
            bool pressed = false;
            bool tapped = ui.touchable(id, rect, &pressed);
            bool focused = ui.isFocused(id);

            float sink = pressed ? ui.dp(1.0f) : 0.0f;
            MuiRect box = { rect.x, rect.y + sink, rect.w, std::max(rect.h - sink * 0.4f, 1.0f) };
            muiSkinDrawCastShadow(box, ui.pixelsPerDp, pressed ? 0.35f : 1.15f, 4.0f);
            muiSkinDrawMetalPanel(box, ui.pixelsPerDp, false, false);

            float domeSz = std::clamp(box.h * 0.56f, ui.dp(28.0f), ui.dp(40.0f));
            MuiRect dome = { box.x + ui.dp(11.0f), box.centerY() - domeSz * 0.5f, domeSz, domeSz };
            muiSkinDrawRedButton(dome, ui.pixelsPerDp, U"", 0.0f, pressed || focused, false, false);

            MuiRect crt = { dome.right() + ui.dp(8.0f), box.y + ui.dp(6.0f), std::max(box.right() - dome.right() - ui.dp(16.0f), ui.dp(44.0f)), box.h - ui.dp(12.0f) };
            muiSkinDrawCrtPanel(crt, ui.pixelsPerDp, true);

            MuiRect glass = crt.inset(ui.dp(10.0f), ui.dp(8.0f));
            muiPushClip(glass);
            float lblSz = muiFitTextSize(label, glass.w, primaryFontPx, ui.dp(11.5f));
            if (!subtitle.empty()) {
                MuiRect titleR = { glass.x, glass.y, glass.w, glass.h * 0.56f };
                MuiRect placeR = { glass.x, titleR.bottom(), glass.w, std::max(glass.bottom() - titleR.bottom(), ui.dp(12.0f)) };
                muiDrawTextAligned(label, { titleR.x + ui.dp(0.8f), titleR.y + ui.dp(1.0f), titleR.w, titleR.h }, lblSz, muiRgb(0x030804, 235), MuiAlign::Center, MuiAlign::Center);
                muiDrawTextAligned(label, titleR, lblSz, pressed ? kSkinFocusGold : kSkinAmber, MuiAlign::Center, MuiAlign::Center);
                float placeSz = muiFitTextSize(subtitle, placeR.w, ui.dp(11.5f), ui.dp(9.0f));
                muiDrawTextAligned(subtitle, { placeR.x + ui.dp(0.6f), placeR.y + ui.dp(0.8f), placeR.w, placeR.h }, placeSz, muiRgb(0x020603, 220), MuiAlign::Center, MuiAlign::Center);
                muiDrawTextAligned(subtitle, placeR, placeSz, kSkinCrtGreenBright, MuiAlign::Center, MuiAlign::Center);
            } else {
                muiDrawTextAligned(label, { glass.x + ui.dp(0.8f), glass.y + ui.dp(1.0f), glass.w, glass.h }, lblSz, muiRgb(0x030804, 235), MuiAlign::Center, MuiAlign::Center);
                muiDrawTextAligned(label, glass, lblSz, pressed ? kSkinFocusGold : kSkinAmber, MuiAlign::Center, MuiAlign::Center);
            }
            muiPopClip();

            if (focused) {
                muiSkinDrawFocusBrackets(rect, ui.pixelsPerDp, ui.now);
            }
            return tapped;
        };

        // Helper for symmetrical riveted primary plates with decorative ruby-red stud and dead-center text.
        auto drawPrimaryMenuPlate = [&](const char* id, const MuiRect& rect, const std::u32string& label) -> bool {
            bool pressed = false;
            bool tapped = ui.touchable(id, rect, &pressed);
            bool focused = ui.isFocused(id);
            muiSkinDrawIndustrialButton(rect, ui.pixelsPerDp, label, primaryFontPx, MuiButtonStyle::Normal, pressed, focused);
            // Small recessed ruby-red Bakelite stud on the left rim (never shifts centered label!).
            float studSz = std::clamp(rect.h * 0.42f, ui.dp(15.0f), ui.dp(20.0f));
            MuiRect stud = { rect.x + ui.dp(11.0f), rect.centerY() - studSz * 0.5f + (pressed ? ui.dp(1.0f) : 0.0f), studSz, studSz };
            muiRetroDrawSprite((pressed || focused) ? RetroSpriteId::RedRoundDown : RetroSpriteId::RedRoundUp, stud);
            return tapped;
        };

        if (continueSlot != -1) {
            if (drawHeroStartCard("mainmenu.continue", { inner.x, y, inner.w, heroH }, muiDecodeGameText(muiText(kTextContinue, "Continue")), continuePlace)) {
                muiSkinPlayButtonSound(true);
                choice = MainMenuOption::Continue;
            }
            y += heroH + gap;
        }

        if (emptySavesMode) {
            // No saves yet: elevate New Game into the iconic Ruby-Dome + CRT Start Card,
            // followed by classic Intro & Credits riveted plates for a full, authentic switchboard.
            if (drawHeroStartCard("mainmenu.new", { inner.x, y, inner.w, heroH }, muiDecodeGameText(muiText(kTextNewGame, "New game")), U"ARROYO · 2241 // VAULT 13")) {
                muiSkinPlayButtonSound(true);
                choice = MainMenuOption::NewGame;
            }
            y += heroH + gap;

            if (drawPrimaryMenuPlate("mainmenu.intro", { inner.x, y, inner.w, btnH }, muiDecodeGameText(muiText(kTextIntro, "Intro")))) {
                muiSkinPlayButtonSound(false);
                choice = MainMenuOption::Intro;
            }
            y += btnH + gap;

            if (drawPrimaryMenuPlate("mainmenu.credits", { inner.x, y, inner.w, btnH }, muiDecodeGameText(muiText(kTextCredits, "Credits")))) {
                muiSkinPlayButtonSound(false);
                choice = MainMenuOption::Credits;
            }
            y += btnH + gap;
        } else {
            // New Game
            if (drawPrimaryMenuPlate("mainmenu.new", { inner.x, y, inner.w, btnH }, muiDecodeGameText(muiText(kTextNewGame, "New game")))) {
                muiSkinPlayButtonSound(false);
                choice = MainMenuOption::NewGame;
            }
            y += btnH + gap;

            // Load Game (when saves exist)
            if (hasSaves) {
                if (drawPrimaryMenuPlate("mainmenu.load", { inner.x, y, inner.w, btnH }, muiDecodeGameText(muiText(kTextLoadGame, "Load game")))) {
                    muiSkinPlayButtonSound(false);
                    choice = MainMenuOption::LoadGame;
                }
                y += btnH + gap;
            }
        }

        // Optional OTA Update alert (only surfaced when a release is available)
        if (update) {
            AppUpdateState upState = appUpdateState();
            std::u32string label;
            if (appUpdateReady()) {
                label = muiDecodeGameText(muiText(406, "Update ready"));
            } else if (upState == AppUpdateState::Downloading) {
                long long done = 0;
                long long total = 0;
                appUpdateProgress(&done, &total);
                if (total > 0) {
                    int pct = std::clamp(static_cast<int>((done * 100LL) / total), 0, 100);
                    char buf[96];
                    snprintf(buf, sizeof(buf), muiText(1870, "Downloading (%d%%)"), pct);
                    label = muiDecodeGameText(buf);
                } else {
                    label = muiDecodeGameText(muiText(409, "Downloading update..."));
                }
            } else {
                label = muiDecodeGameText(muiText(405, "Update available"));
            }
            MuiRect rect = { inner.x, y, inner.w, btnH };
            bool p = false;
            if (ui.touchable("mainmenu.update", rect, &p)) {
                muiSkinPlayButtonSound(false);
                pendingUpdate = true;
            }
            muiSkinDrawIndustrialButton(rect, ui.pixelsPerDp, label, subFontPx, MuiButtonStyle::AccentBorder, p, ui.isFocused("mainmenu.update"));
            y += btnH + gap;
        }

        // Pip-Boy 2000 hardware ornament strip (winged Vault-Tec dial + rusted speaker vent)
        float bottomY = inner.bottom() - verH - bottomBarH - ui.dp(4.0f);
        MuiRect ornRow = { inner.x, bottomY - ornamentH - ui.dp(6.0f), inner.w, ornamentH };
        if (ornRow.y >= y - ui.dp(2.0f) && ornamentH >= ui.dp(22.0f)) {
            muiDrawLine(ornRow.x, ornRow.y, ornRow.right(), ornRow.y, std::max(1.0f, ui.dp(1.2f)), kSkinSteelDark.withAlpha(200));
            MuiRect dialRect = { ornRow.x + ui.dp(12.0f), ornRow.y + ui.dp(3.0f), std::min(ornRow.w * 0.42f, ornamentH * 1.45f), ornamentH - ui.dp(5.0f) };
            muiSkinDrawVaultDial(dialRect);
            MuiRect ventRect = { ornRow.right() - std::min(ornRow.w * 0.34f, ornamentH * 1.2f) - ui.dp(10.0f), ornRow.y + ui.dp(3.0f), std::min(ornRow.w * 0.34f, ornamentH * 1.2f), ornamentH - ui.dp(5.0f) };
            muiSkinDrawSpeakerVent(ventRect);
        }

        // L1 Progressive Disclosure Bottom Hinge Bar: [Settings] | [More >] (identical unified font & dead-center!)
        float halfW = (inner.w - gap) * 0.5f;
        MuiRect settingsRect = { inner.x, bottomY, halfW, bottomBarH };
        {
            bool sp = false;
            if (ui.touchable("mainmenu.settings", settingsRect, &sp)) {
                muiSkinPlayButtonSound(false);
                choice = MainMenuOption::Options;
            }
            muiSkinDrawIndustrialButton(settingsRect, ui.pixelsPerDp, muiDecodeGameText(muiText(kTextSettings, "Settings")), subFontPx, MuiButtonStyle::Normal, sp, ui.isFocused("mainmenu.settings"));
        }

        MuiRect moreRect = { settingsRect.right() + gap, bottomY, halfW, bottomBarH };
        {
            std::u32string moreLbl = muiDecodeGameText(muiText(1956, "More")) + (moreDrawerOpen ? U" <" : U" >");
            bool mp = false;
            if (ui.touchable("mainmenu.more_drawer", moreRect, &mp)) {
                muiSkinPlayButtonSound(false);
                moreDrawerOpen = !moreDrawerOpen;
                moreDrawerToggleMs = ui.now;
            }
            muiSkinDrawIndustrialButton(moreRect, ui.pixelsPerDp, moreLbl, subFontPx, moreDrawerOpen ? MuiButtonStyle::Primary : MuiButtonStyle::Normal, mp, ui.isFocused("mainmenu.more_drawer"));
        }

        // Prominent riveted brass anti-resale / free open-source attribution plaque in the top-right sky
        // (clear of the Enclave Power Armor helmet eyes, immediately visible on launch).
        {
            float plaqueW = std::clamp(safe.right() - board.right() - ui.dp(24.0f), ui.dp(244.0f), ui.dp(376.0f));
            float plaqueH = ui.dp(66.0f);
            MuiRect plaque = { safe.right() - padOuter - plaqueW, board.y, plaqueW, plaqueH };
            bool pPressed = false;
            if (ui.touchable("mainmenu.attribution", plaque, &pPressed)) {
                muiSkinPlayButtonSound(false);
                SDL_OpenURL(kPortSourceUrl);
            }
            muiSkinDrawTooltipFrame(plaque, ui.pixelsPerDp);

            MuiRect pIn = plaque.inset(ui.dp(12.0f), ui.dp(7.0f));
            float rowH = pIn.h / 3.0f;
            std::u32string line1 = muiDecodeGameText(muiText(1982, "Fallout 2 Handheld (haha2345) - Free & Open Source"));
            std::u32string line2 = muiDecodeGameText(muiText(1983, "100% Free & Open-Source. Strictly Not For Sale!"));
            std::u32string line3 = muiDecodeGameText(muiText(1984, "Free Official Repo: github.com/haha2345/fallout2-handheld"))
                + muiDecodeUtf8((std::string(" · v") + appVersion()).c_str());

            muiPushClip(pIn);
            float sz1 = muiFitTextSize(line1, pIn.w, ui.dp(12.0f), ui.dp(9.0f));
            float sz2 = muiFitTextSize(line2, pIn.w, ui.dp(11.5f), ui.dp(8.5f));
            float sz3 = muiFitTextSize(line3, pIn.w, ui.dp(10.0f), ui.dp(8.0f));
            muiDrawTextAligned(line1, { pIn.x, pIn.y, pIn.w, rowH }, sz1, kSkinFocusGold, MuiAlign::End, MuiAlign::Center);
            muiDrawTextAligned(line2, { pIn.x, pIn.y + rowH, pIn.w, rowH }, sz2, muiRgb(0xFF7B63), MuiAlign::End, MuiAlign::Center);
            muiDrawTextAligned(line3, { pIn.x, pIn.y + rowH * 2.0f, pIn.w, rowH }, sz3, kSkinCrtGreenBright, MuiAlign::End, MuiAlign::Center);
            muiPopClip();
        }

        // Subtle etched ochre stencil version stamp at bottom-left corner of the metal frame.
        std::string verStr = std::string("v") + appVersion() + " (" + appBuild() + ")";
        MuiRect verRect = { inner.x, inner.bottom() - verH + ui.dp(2.0f), inner.w, verH };
        muiDrawTextAligned(muiDecodeUtf8(verStr.c_str()), verRect, ui.dp(9.5f), kSkinBronze.withAlpha(175), MuiAlign::Start, MuiAlign::Center);

        // L1 Slide-Out Mechanical Secondary Drawer (Intro / Credits / Switch Game / Feedback / Links / Exit)
        float slide = muiDisclosureSlideProgress(moreDrawerOpen, moreDrawerToggleMs, ui.now, muiReduceMotion());
        if (slide > 0.01f) {
            float drawerW = std::clamp(safe.w * 0.28f, ui.dp(190.0f), ui.dp(244.0f));
            bool hasGameSwitch = !gameCardName().empty();
            float itemH = ui.dp(40.0f);
            float dGap = ui.dp(7.0f);
            int rowCount = (emptySavesMode ? 2 : 4) + (hasGameSwitch ? 1 : 0) + 1;
            float drawerH = std::min(board.h - ui.dp(12.0f), ui.dp(28.0f) + rowCount * itemH + (rowCount - 1) * dGap);
            float targetX = board.right() + ui.dp(8.0f);
            float startX = board.right() - drawerW * 0.4f;
            float drawerX = startX + (targetX - startX) * slide;
            drawerX = std::min(drawerX, safe.right() - drawerW - ui.dp(8.0f));
            MuiRect drawer = { drawerX, board.bottom() - drawerH, drawerW, drawerH };

            float prevAlpha = muiLayerAlpha();
            muiSetLayerAlpha(prevAlpha * slide);
            muiSkinDrawCastShadow(drawer, ui.pixelsPerDp, 1.6f, 5.0f);
            muiSkinDrawMetalPanel(drawer, ui.pixelsPerDp, true, false);

            MuiRect dIn = drawer.inset(ui.dp(14.0f), ui.dp(14.0f));
            float dy = dIn.y;
            float avail = dIn.h;
            float effBtnH = std::min(itemH, (avail - dGap * std::max(rowCount - 1, 0)) / static_cast<float>(rowCount));

            auto drawDrawerBtn = [&](const char* id, const std::u32string& lbl, MuiButtonStyle style) -> bool {
                MuiRect r = { dIn.x, dy, dIn.w, effBtnH };
                dy += effBtnH + dGap;
                bool p = false;
                bool hit = ui.touchable(id, r, &p);
                muiSkinDrawIndustrialButton(r, ui.pixelsPerDp, lbl, subFontPx, style, p, ui.isFocused(id));
                if (hit) {
                    muiSkinPlayButtonSound(style == MuiButtonStyle::Danger);
                }
                return hit;
            };

            if (!emptySavesMode) {
                if (drawDrawerBtn("mainmenu.intro", muiDecodeGameText(muiText(kTextIntro, "Intro")), MuiButtonStyle::Normal)) {
                    choice = MainMenuOption::Intro;
                }
                if (drawDrawerBtn("mainmenu.credits", muiDecodeGameText(muiText(kTextCredits, "Credits")), MuiButtonStyle::Normal)) {
                    choice = MainMenuOption::Credits;
                }
            }
            if (hasGameSwitch) {
                if (drawDrawerBtn("mainmenu.games", muiDecodeGameText(muiText(kTextChangeGame, "Change game")), MuiButtonStyle::Normal)) {
                    gameCardOpenGames();
                }
            }
            if (drawDrawerBtn("mainmenu.feedback", muiDecodeGameText(muiText(1871, "Feedback")), MuiButtonStyle::AccentBorder)) {
                pendingFeedback = true;
            }

            // Compact external link icons row (Email + GitHub)
            float halfLinkW = (dIn.w - dGap) * 0.5f;
            {
                MuiRect mailR = { dIn.x, dy, halfLinkW, effBtnH };
                bool p = false;
                if (ui.touchable("mainmenu.email", mailR, &p)) {
                    muiSkinPlayButtonSound(false);
                    SDL_OpenURL(kPortEmailUrl);
                }
                muiSkinDrawIndustrialButton(mailR, ui.pixelsPerDp, U"", 0.0f, MuiButtonStyle::Normal, p, ui.isFocused("mainmenu.email"));
                muiDrawIcon(MuiIcon::Email, mailR.centerX(), mailR.centerY(), effBtnH * 0.46f, kSkinBronze);

                MuiRect ghR = { mailR.right() + dGap, dy, halfLinkW, effBtnH };
                bool p2 = false;
                if (ui.touchable("mainmenu.github", ghR, &p2)) {
                    muiSkinPlayButtonSound(false);
                    SDL_OpenURL(kPortSourceUrl);
                }
                muiSkinDrawIndustrialButton(ghR, ui.pixelsPerDp, U"", 0.0f, MuiButtonStyle::Normal, p2, ui.isFocused("mainmenu.github"));
                muiDrawIcon(MuiIcon::GitHub, ghR.centerX(), ghR.centerY(), effBtnH * 0.46f, kSkinBronze);
            }
            dy += effBtnH + dGap;

            if (drawDrawerBtn("mainmenu.exit", muiDecodeGameText(muiText(kTextExit, "Exit")), MuiButtonStyle::Danger)) {
                choice = MainMenuOption::Exit;
            }

            muiSetLayerAlpha(prevAlpha);
        }
    }

    void MainMenuScreen::buildButtons(MuiContext& ui, const MuiRect& column)
    {
        const MuiTheme& theme = muiTheme();
        float gap = ui.dp(8.0f);
        float buttonHeight = ui.dp(44.0f);
        float continueHeight = continueSlot != -1 ? ui.dp(56.0f) : 0.0f;
        float smallHeight = ui.dp(38.0f);

        // Center the actions that are actually visible, including the
        // update row only once a release is available.
        bool update = appUpdateHasRelease();
        float height = (continueSlot != -1 ? continueHeight + gap : 0.0f) + (buttonHeight + gap) * (hasSaves ? 3.0f : 2.0f) + smallHeight
            + (update ? buttonHeight + gap : 0.0f);
        float scale = std::min(1.0f, std::max(column.h, 0.0f) / height);
        buttonHeight *= scale;
        continueHeight *= scale;
        smallHeight *= scale;
        gap *= scale;
        height *= scale;
        float y = column.y + std::max((column.h - height) / 2.0f, 0.0f);

        if (continueSlot != -1) {
            MuiRect rect = { column.x, y, column.w, continueHeight };
            bool pressed = false;
            if (ui.touchable("mainmenu.continue", rect, &pressed)) {
                choice = MainMenuOption::Continue;
            }
            muiFillRoundRect(rect, ui.dp(theme.radius), pressed ? theme.buttonPressed : theme.buttonPrimary);
            MuiColor text = pressed ? theme.buttonText : theme.buttonPrimaryText;
            MuiRect title = { rect.x + ui.dp(12.0f), rect.y + ui.dp(6.0f), rect.w - ui.dp(24.0f), rect.h * 0.55f - ui.dp(6.0f) };
            MuiRect place = { title.x, title.bottom(), title.w, rect.bottom() - title.bottom() - ui.dp(6.0f) };
            std::u32string label = muiDecodeGameText(muiText(kTextContinue, "Continue"));
            muiDrawTextAligned(label, title, ui.dp(theme.buttonTextSize), text, MuiAlign::Center, MuiAlign::Center);
            if (!continuePlace.empty()) {
                muiDrawTextAligned(continuePlace, place, muiFitTextSize(continuePlace, place.w, ui.dp(11.0f), ui.dp(9.0f)), text.withAlpha(200), MuiAlign::Center, MuiAlign::Center);
            }
            y += continueHeight + gap;
        }

        struct Button {
            const char* id;
            int textId;
            const char* fallback;
            MainMenuOption choice;
        };
        const Button buttons[] = {
            { "mainmenu.new", kTextNewGame, "New game", MainMenuOption::NewGame },
            { "mainmenu.load", kTextLoadGame, "Load game", MainMenuOption::LoadGame },
            { "mainmenu.settings", kTextSettings, "Settings", MainMenuOption::Options },
        };
        for (const Button& button : buttons) {
            if (button.choice == MainMenuOption::LoadGame && !hasSaves) {
                continue;
            }
            if (ui.button(button.id, { column.x, y, column.w, buttonHeight }, muiDecodeGameText(muiText(button.textId, button.fallback)))) {
                choice = button.choice;
            }
            y += buttonHeight + gap;
        }

        if (update) {
            AppUpdateState upState = appUpdateState();
            std::u32string label;
            if (appUpdateReady()) {
                label = muiDecodeGameText(muiText(406, "Update ready"));
            } else if (upState == AppUpdateState::Downloading) {
                long long done = 0;
                long long total = 0;
                appUpdateProgress(&done, &total);
                if (total > 0) {
                    int pct = std::clamp(static_cast<int>((done * 100LL) / total), 0, 100);
                    char buf[96];
                    snprintf(buf, sizeof(buf), muiText(1870, "Downloading in background (%d%%)"), pct);
                    label = muiDecodeGameText(buf);
                } else {
                    label = muiDecodeGameText(muiText(409, "Downloading update…"));
                }
            } else if (upState == AppUpdateState::Paused) {
                long long done = 0;
                long long total = 0;
                appUpdateProgress(&done, &total);
                int pct = total > 0 ? std::clamp(static_cast<int>((done * 100LL) / total), 0, 100) : 0;
                char buf[96];
                snprintf(buf, sizeof(buf), muiText(1869, "Update paused (%d%%)"), pct);
                label = muiDecodeGameText(buf);
            } else {
                label = muiDecodeGameText(muiText(405, "Update available"));
            }
            if (ui.button("mainmenu.update", { column.x, y, column.w, buttonHeight }, label, MuiButtonStyle::AccentBorder)) pendingUpdate = true;
            y += buttonHeight + gap;
        }

        // Seldom used ones in a row.
        const Button small[] = {
            { "mainmenu.intro", kTextIntro, "Intro", MainMenuOption::Intro },
            { "mainmenu.credits", kTextCredits, "Credits", MainMenuOption::Credits },
            { "mainmenu.exit", kTextExit, "Exit", MainMenuOption::Exit },
        };
        float smallWidth = (column.w - gap * 2.0f) / 3.0f;
        for (int index = 0; index < 3; index++) {
            MuiRect rect = { column.x + (smallWidth + gap) * index, y, smallWidth, smallHeight };
            if (ui.button(small[index].id, rect, muiDecodeGameText(muiText(small[index].textId, small[index].fallback)))) {
                choice = small[index].choice;
            }
        }
    }

    // The port author's pages at the top right, over the picture: small, as
    // HUD buttons are, and open in the browser.
    void MainMenuScreen::buildLinks(MuiContext& ui, const MuiRect& safe)
    {
        const MuiTheme& theme = muiTheme();
        struct Link {
            const char* id;
            MuiIcon icon;
            const char* url;
        };
        const Link links[] = {
            { "mainmenu.email", MuiIcon::Email, kPortEmailUrl },
            { "mainmenu.github", MuiIcon::GitHub, kPortSourceUrl },
        };
        float size = ui.dp(38.0f);
        float gap = ui.dp(8.0f);
        float margin = ui.dp(16.0f);
        float x = safe.right() - margin - size * 2.0f - gap;
        float fbW = std::clamp(ui.dp(96.0f), ui.dp(78.0f), std::max(ui.dp(78.0f), safe.w * 0.22f));
        MuiRect fbRect = { x - gap - fbW, safe.y + margin, fbW, size };
        std::u32string fbLabel = muiDecodeGameText(muiText(1871, "Feedback"));
        if (ui.button("mainmenu.feedback", fbRect, fbLabel, MuiButtonStyle::AccentBorder)) {
            pendingFeedback = true;
        }
        for (const Link& link : links) {
            MuiRect rect = { x, safe.y + margin, size, size };
            bool pressed;
            if (ui.touchable(link.id, rect, &pressed)) SDL_OpenURL(link.url);
            muiFillRoundRect(rect, size / 2.0f, pressed ? theme.buttonPressed : theme.button);
            muiStrokeRoundRect(rect, size / 2.0f, ui.dp(1.0f), pressed ? theme.accent : theme.buttonBorder);
            muiDrawIcon(link.icon, rect.centerX(), rect.centerY(), size * 0.5f, theme.accent);
            x += size + gap;
        }
        // Whose pages they are: the port's author and version, not Fallout's.
        float right = safe.right() - margin;
        float captionW = size * 2.0f + gap + ui.dp(150.0f);
        MuiRect caption = { right - captionW, safe.y + margin + size + ui.dp(7.0f), captionW, ui.dp(15.0f) };
        muiDrawTextAligned(muiDecodeGameText(muiText(463, "Fallout 2 Handheld (haha2345)")), caption, ui.dp(11.0f), theme.textDim, MuiAlign::End, MuiAlign::Center);
        std::string verLine = std::string("v") + appVersion() + " (" + appBuild() + ")";
        MuiRect verRect = { right - captionW, caption.bottom() + ui.dp(1.0f), captionW, ui.dp(14.0f) };
        muiDrawTextAligned(muiDecodeUtf8(verLine.c_str()), verRect, ui.dp(10.5f), theme.accent.withAlpha(210), MuiAlign::End, MuiAlign::Center);
    }

    // The game played, at the bottom right (the port's pages are at the top
    // right): one button to the app's list of games, where there is one
    // (game_card.h). The game's copyright and version are in that list.
    void MainMenuScreen::buildGame(MuiContext& ui, const MuiRect& safe)
    {
        const std::string& name = gameCardName();
        if (name.empty()) {
            return;
        }

        const MuiTheme& theme = muiTheme();
        std::u32string game = muiDecodeUtf8(name.c_str());
        std::u32string separator = U"  \u00B7  ";
        std::u32string action = muiDecodeGameText(muiText(kTextChangeGame, "Change game"));
        float margin = ui.dp(16.0f);
        float padding = ui.dp(14.0f);
        float height = ui.dp(38.0f);
        float maxWidth = safe.w * 0.5f;
        float size = muiFitTextSize(game + separator + action, maxWidth - padding * 2.0f, ui.dp(13.0f), ui.dp(10.0f));
        float gameWidth = muiTextWidth(game, size);
        float separatorWidth = muiTextWidth(separator, size);
        float actionWidth = muiTextWidth(action, size);
        float width = gameWidth + separatorWidth + actionWidth + padding * 2.0f;
        MuiRect rect = { safe.right() - margin - width, safe.bottom() - margin - height, width, height };

        bool pressed = false;
        if (ui.touchable("mainmenu.games", rect, &pressed)) {
            gameCardOpenGames();
        }
        muiFillRoundRect(rect, ui.dp(theme.radius), pressed ? theme.buttonPressed : theme.panel.withAlpha(235));
        muiStrokeRoundRect(rect, ui.dp(theme.radius), ui.dp(1.0f), pressed ? theme.accent : theme.panelBorder);
        float x = rect.x + padding;
        muiDrawTextAligned(game, { x, rect.y, gameWidth, rect.h }, size, theme.buttonText, MuiAlign::Start, MuiAlign::Center);
        x += gameWidth;
        muiDrawTextAligned(separator, { x, rect.y, separatorWidth, rect.h }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
        x += separatorWidth;
        muiDrawTextAligned(action, { x, rect.y, actionWidth, rect.h }, size, theme.accent, MuiAlign::Start, MuiAlign::Center);
    }

    MainMenuScreen* gMainMenuScreen = nullptr;

} // namespace

void muiDrawTitleArt(MuiContext& ui, float fadeRight)
{
    MuiRect screen = ui.screenRect();
    muiFillRect(screen, kBackground);

    // The high resolution menu picture (f2_res.dat) has no button plates.
    int width;
    int height;
    int left = 0;
    SDL_Texture* texture = muiPictureTexture(InterfaceFrmId("HR_MAINMENU.FRM"), &width, &height);
    if (texture == nullptr) {
        texture = muiPictureTexture(FrmId(InterfaceFrameId::MainMenuBackgroundImage), &width, &height);
        left = kVanillaArtLeft;
    }
    if (texture == nullptr || height <= 0 || width <= left) {
        return;
    }

    SDL_Rect source = { left, 0, width - left, height };
    float scale = screen.h / height;
    MuiRect rect = { screen.right() - source.w * scale, screen.y, source.w * scale, screen.h };
    muiDrawTexturePart(texture, source, rect);

    // Its left edge fades into the background: a narrow strip, or up to
    // the buttons when the picture goes under them.
    float fadeWidth = std::max(rect.w * 0.08f, fadeRight - rect.x);
    MuiRect fadeRect = { rect.x, rect.y, std::min(fadeWidth, rect.w), rect.h };
    muiFillHorizontalGradient(fadeRect, kBackground, kBackground.withAlpha(0));
    if (rect.x > screen.x) {
        muiFillRect({ screen.x, screen.y, rect.x - screen.x, screen.h }, kBackground);
    }
}

void muiMainMenuShow()
{
    if (gMainMenuScreen != nullptr) {
        return;
    }

    gMainMenuScreen = new MainMenuScreen();
    muiPush(gMainMenuScreen);
    if (settings.touch.update_check) appUpdateCheck(false);
}

void muiMainMenuLeave()
{
    if (gMainMenuScreen == nullptr || muiReduceMotion()) {
        return;
    }

    gMainMenuScreen->leaveTime = SDL_GetTicks();
    while (SDL_GetTicks() - gMainMenuScreen->leaveTime < kLeaveMs) {
        sharedFpsLimiter.mark();
        inputGetInput();
        renderPresent();
        sharedFpsLimiter.throttle();
    }
}

void muiMainMenuHide()
{
    if (gMainMenuScreen == nullptr) {
        return;
    }

    muiRemove(gMainMenuScreen);
    delete gMainMenuScreen;
    gMainMenuScreen = nullptr;
}

MainMenuOption muiMainMenuTakeChoice()
{
    if (gMainMenuScreen == nullptr) {
        return MainMenuOption::Invalid;
    }

    if (gMainMenuScreen->pendingUpdate) {
        gMainMenuScreen->pendingUpdate = false;
        muiUpdateShow();
    }
    if (gMainMenuScreen->pendingFeedback) {
        gMainMenuScreen->pendingFeedback = false;
        errorReportShowManual();
    }

    MainMenuOption choice = gMainMenuScreen->choice;
    gMainMenuScreen->choice = MainMenuOption::Invalid;
    return choice;
}

} // namespace fallout
