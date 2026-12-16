#include "mui.h"
#include "mui_icons.h"
#include "mui_map_view.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <cmath>
#include <string>
#include <vector>

#include "automap.h"
#include "dev_autotest.h"
#include "exploration_ux.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_sound.h"
#include "input.h"
#include "kb.h"
#include "map.h"
#include "object.h"
#include "settings.h"
#include "svga.h"

namespace fallout {

namespace {

    const MuiColor kBackground = muiRgb(0x060A07);
    const MuiColor kListBackground = muiRgb(0x0B120D);
    const MuiColor kDude = muiRgb(0xFF5A4A);
    const MuiColor kExit = muiRgb(0xFFB000);
    const MuiColor kCritter = muiRgb(0xFF3B30);

    // Texts in `game\ce.msg`.
    constexpr int kTextDetails = 212;
    constexpr int kTextMotionSensor = 213;

    // Map: the automap of the current map as the game's window shows it
    // (seen walls, scenery with details, the player, exit grids, critters
    // with the motion sensor), dragged and pinched; the game screens' tabs at
    // the edge.
    class AutomapScreen : public MuiScreen {
    public:
        AutomapScreen()
        {
            modal = true;
        }

        bool coversScreen() override { return !muiUsesWindows(); }
        bool isGameScreen() override { return true; }

        void reset();
        void build(MuiContext& ui) override;
        void back() override { finished = true; }

    private:
        MuiMapView mapView;
        bool opened = false;
        // Tablet windows: the roomy sizes (`muiIsTallContent`).
        bool tall = false;

        // What the automap shows, taken again when it changes (the game is
        // paused under the screen).
        AutomapView view;
        bool viewDirty = true;
        bool pinsOpen = false;
        bool showLootMarkers = true;
        bool showInteractMarkers = true;
        bool showNpcMarkers = true;

        bool toggle(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::u32string& label, bool on, bool enabled);
    };

    AutomapScreen gAutomapScreen;

    void AutomapScreen::reset()
    {
        finished = false;
        opened = false;
        viewDirty = true;
        pinsOpen = false;
    }

    bool AutomapScreen::toggle(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::u32string& label, bool on, bool enabled)
    {
        const MuiTheme& theme = muiTheme();
        bool pressed;
        bool tapped = ui.touchable(id, rect, &pressed);
        float size = muiFitTextSize(label, rect.w - ui.dp(12.0f), ui.dp(tall ? 16.0f : 14.0f), ui.dp(10.0f));
        if (muiSkinIsRetroTheme()) {
            muiSkinDrawRedButton(rect, ui.pixelsPerDp, label, size, pressed || on, false, ui.isFocused(id));
            if (!enabled && !on) {
                muiFillRect(rect.inset(ui.dp(2.0f)), muiRgb(0x000000, 90));
            }
            return tapped;
        }
        MuiColor fill = pressed ? theme.buttonPressed : (on ? theme.buttonPrimary : theme.button);
        MuiColor text = on && !pressed ? theme.buttonPrimaryText : theme.buttonText;
        if (!enabled && !on) {
            text = text.withAlpha(90);
        }
        muiFillRoundRect(rect, ui.dp(6.0f), fill);
        muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(1.0f), on || pressed ? theme.accent : theme.buttonBorder);
        muiDrawTextAligned(label, rect, size, text, MuiAlign::Center, MuiAlign::Center);
        return tapped;
    }

    void AutomapScreen::build(MuiContext& ui)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        const bool retro = muiSkinIsRetroTheme();
        // Opaque over the map, or a window over it.
        MuiScreenFrame frame = muiScreenFrame(ui, retro ? pal.screenBg : kBackground);
        const MuiRect& content = frame.content;

        MuiGameScreenTab tab = muiGameScreenTabs(ui, frame.tabs, "automap", MuiGameScreenTab::Map, true);
        if (tab == MuiGameScreenTab::Back || frame.tappedOutside) {
            back();
        } else if (tab != MuiGameScreenTab::None && muiSwitchGameScreen(ui, tab)) {
            finished = true;
        }

        // Header: where (the game's names), details and motion sensor at the
        // right. Tablet windows: the roomy sizes.
        tall = muiIsTallContent(ui);
        float headerHeight = ui.dp(tall ? 44.0f : 32.0f);
        MuiRect header = { content.x, content.y, content.w, headerHeight };
        float size = ui.dp(tall ? 16.0f : 14.0f);
        float padding = ui.dp(tall ? 16.0f : 9.0f);
        float gap = ui.dp(tall ? 8.0f : 6.0f);

        float buttonWidth = ui.dp(tall ? 170.0f : 140.0f);
        float detailsWidth = ui.dp(tall ? 115.0f : 96.0f);
        float pinsWidth = ui.dp(tall ? 120.0f : 102.0f);
        MuiRect sensor = { header.right() - buttonWidth, header.y, buttonWidth, header.h };
        MuiRect details = { sensor.x - gap - detailsWidth, header.y, detailsWidth, header.h };
        MuiRect pinsBtn = { details.x - gap - pinsWidth, header.y, pinsWidth, header.h };

        Map map = mapGetCurrentMap();
        float x = header.x;
        float maxChipsRight = pinsBtn.x - gap;
        if (mapIsValid(map) && maxChipsRight > x + ui.dp(24.0f)) {
            std::u32string city = muiDecodeGameText(mapGetCityName(map));
            std::u32string name = muiDecodeGameText(mapGetName(map, gElevation));
            std::pair<std::u32string, MuiColor> chips[2] = {
                { city, theme.accent },
                { name, theme.textDim },
            };
            int activeCount = (!city.empty() ? 1 : 0) + (!name.empty() ? 1 : 0);
            int drawn = 0;
            for (const auto& chip : chips) {
                if (chip.first.empty()) {
                    continue;
                }
                float remaining = maxChipsRight - x;
                if (remaining < ui.dp(24.0f)) {
                    break;
                }
                float desired = muiTextWidth(chip.first, size) + padding * 2.0f;
                int leftAfter = activeCount - drawn - 1;
                float chipMax = leftAfter > 0
                    ? std::max(ui.dp(40.0f), (remaining - gap) * 0.55f)
                    : remaining;
                float width = std::min(desired, std::min(remaining, chipMax));
                MuiRect rect = { x, header.y, width, header.h };
                muiFillRoundRect(rect, ui.dp(6.0f), kListBackground);
                muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(1.0f), theme.panelBorder);
                MuiRect textRect = { rect.x + ui.dp(4.0f), rect.y, std::max(0.0f, rect.w - ui.dp(8.0f)), rect.h };
                float fitSize = muiFitTextSize(chip.first, textRect.w, size, ui.dp(9.0f));
                muiPushClip(textRect);
                muiDrawTextAligned(chip.first, textRect, fitSize, chip.second, MuiAlign::Center, MuiAlign::Center);
                muiPopClip();
                x += width + gap;
                drawn++;
            }
        }

        if (toggle(ui, "automap.pins", pinsBtn, muiDecodeGameText(muiText(1402, "Map Pins")), pinsOpen, true)) {
            _gsound_red_butt_press(-1, 0);
            pinsOpen = !pinsOpen;
        }

        // High details: scenery too (the game's switch, remembered).
        if (toggle(ui, "automap.details", details, muiDecodeGameText(muiText(kTextDetails, "Details")), automapGetHighDetails(), true)) {
            _gsound_toggle_butt_press_(-1, 0);
            automapSetHighDetails(!automapGetHighDetails());
            viewDirty = true;
        }

        // Motion sensor in the hands: critters for this look (a charge).
        bool scanner = automapIsScannerActive();
        if (toggle(ui, "automap.sensor", sensor, muiDecodeGameText(muiText(kTextMotionSensor, "Motion sensor")), scanner, !scanner) && !scanner) {
            const char* error = automapActivateScanner();
            if (error != nullptr) {
                soundPlayFile("iisxxxx1");
                muiNotify(error, MuiNoticeKind::Warning);
            } else {
                _gsound_red_butt_press(-1, 0);
                viewDirty = true;
            }
        }

        float bodyGap = ui.dp(tall ? 10.0f : 8.0f);
        MuiRect body = { content.x, header.bottom() + bodyGap, content.w, content.bottom() - header.bottom() - bodyGap };
        if (pinsOpen) {
            float pinBarH = ui.dp(tall ? 44.0f : 38.0f);
            MuiRect pinBar = { body.x, body.y, body.w, pinBarH };
            float btnGap = ui.dp(6.0f);
            float bw = (pinBar.w - btnGap * 3.0f) / 4.0f;
            const struct {
                int msgId;
                const char* fallback;
                HandheldPinType type;
                bool remove;
            } actions[4] = {
                { 1403, "Add Lock Pin", HandheldPinType::Lock, false },
                { 1404, "Add Stash Pin", HandheldPinType::Stash, false },
                { 1405, "Add Quest Pin", HandheldPinType::Quest, false },
                { 1406, "Remove Pin", HandheldPinType::Quest, true },
            };
            for (int i = 0; i < 4; i++) {
                MuiRect r = { pinBar.x + i * (bw + btnGap), pinBar.y, bw, pinBar.h };
                if (ui.button("automap.pin_action." + std::to_string(i), r, muiDecodeGameText(muiText(actions[i].msgId, actions[i].fallback)), actions[i].remove ? MuiButtonStyle::Danger : MuiButtonStyle::Normal)) {
                    if (view.dudeX != -1) {
                        if (actions[i].remove) {
                            if (handheldPinsRemoveNearest(static_cast<int>(map), static_cast<int>(gElevation), static_cast<float>(view.dudeX), static_cast<float>(view.dudeY), 24.0f)) {
                                _gsound_red_butt_press(-1, 0);
                            } else {
                                soundPlayFile("iisxxxx1");
                            }
                        } else {
                            HandheldMapPin pin;
                            pin.mapId = static_cast<int>(map);
                            pin.elevation = static_cast<int>(gElevation);
                            pin.x = static_cast<float>(view.dudeX);
                            pin.y = static_cast<float>(view.dudeY);
                            pin.type = actions[i].type;
                            handheldPinsAdd(pin);
                            _gsound_red_butt_press(-1, 0);
                        }
                    }
                }
            }
            body.y += pinBarH + ui.dp(6.0f);
            body.h = std::max(ui.dp(40.0f), body.h - pinBarH - ui.dp(6.0f));
        }

        if (retro) {
            ui.region(body);
            muiSkinDrawMetalPanel(body, ui.pixelsPerDp, true, false);
            muiSkinDrawCrtPanel(body.inset(ui.dp(4.0f)), ui.pixelsPerDp, true);
        } else {
            ui.panel(body);
        }

        if (viewDirty) {
            viewDirty = false;
            automapGetView(gElevation, &view);
        }
        mapView.setTiles("automap." + std::to_string(map) + "." + std::to_string(gElevation), view.tiles, HEX_GRID_WIDTH, HEX_GRID_HEIGHT);
        if (!opened) {
            opened = true;
            mapView.fit();
        }

        std::vector<MuiMapMarker> markers;
        for (const auto& exit : view.exits) {
            markers.push_back({ static_cast<float>(exit.first), static_cast<float>(exit.second), kExit, 2.5f });
        }
        for (const auto& critter : view.critters) {
            markers.push_back({ static_cast<float>(critter.first), static_cast<float>(critter.second), kCritter, 3.0f });
        }
        if (settings.handheld.automap_rich_markers) {
            std::vector<RichMapMarker> rich;
            explorationUxCollectRichMapMarkers(static_cast<int>(gElevation), showLootMarkers, showInteractMarkers, showNpcMarkers, &rich);
            for (const RichMapMarker& rm : rich) {
                markers.push_back({ rm.x, rm.y, rm.color, rm.radiusDp });
            }
        }
        for (const HandheldMapPin& pin : handheldPinsGetAll()) {
            if (pin.mapId == static_cast<int>(map) && pin.elevation == static_cast<int>(gElevation)) {
                MuiColor col = pin.type == HandheldPinType::Lock ? muiRgb(0xFF7043)
                    : (pin.type == HandheldPinType::Stash ? muiRgb(0x4FC3F7) : pal.warningAccent);
                markers.push_back({ pin.x, pin.y, col, 4.0f });
            }
        }
        if (view.dudeX != -1) {
            markers.push_back({ static_cast<float>(view.dudeX), static_cast<float>(view.dudeY), kDude, 4.0f });
        }

        MuiRect mapArea = body.inset(ui.dp(retro ? 7.0f : 4.0f));
        if (settings.handheld.automap_rich_markers) {
            float barH = ui.dp(tall ? 32.0f : 26.0f);
            MuiRect filterBar = { mapArea.x, mapArea.bottom() - barH, mapArea.w, barH };
            mapArea.h = std::max(ui.dp(40.0f), mapArea.h - barH - ui.dp(4.0f));

            const struct {
                const char* id;
                int msgId;
                const char* fallback;
                bool* flag;
                MuiColor dotCol;
            } filters[3] = {
                { "automap.flt.loot", 1558, "Loot", &showLootMarkers, muiRgb(0xFFD54F) },
                { "automap.flt.obj", 1559, "Interact", &showInteractMarkers, muiRgb(0x2DD4BF) },
                { "automap.flt.npc", 1560, "NPCs", &showNpcMarkers, muiRgb(0x38BDF8) },
            };
            float fGap = ui.dp(6.0f);
            float fW = std::min(ui.dp(116.0f), (filterBar.w - fGap * 2.0f) / 3.0f);
            for (int i = 0; i < 3; i++) {
                MuiRect chip = { filterBar.x + i * (fW + fGap), filterBar.y, fW, barH };
                bool on = *(filters[i].flag);
                bool pressed = false;
                if (ui.touchable(filters[i].id, chip, &pressed)) {
                    _gsound_toggle_butt_press_(-1, 0);
                    *(filters[i].flag) = !on;
                }
                muiFillRoundRect(chip, ui.dp(4.0f), pressed ? muiRgb(0x234227) : (on ? muiRgb(0x112617) : muiRgb(0x080F0A)));
                muiStrokeRoundRect(chip, ui.dp(4.0f), ui.dp(1.0f), on ? filters[i].dotCol : pal.phosphorDim.withAlpha(110));
                muiFillCircle(chip.x + ui.dp(10.0f), chip.centerY(), ui.dp(3.5f), on ? filters[i].dotCol : filters[i].dotCol.withAlpha(70));
                std::u32string flabel = muiDecodeGameText(muiText(filters[i].msgId, filters[i].fallback));
                MuiRect txtR = { chip.x + ui.dp(18.0f), chip.y, std::max(ui.dp(16.0f), chip.w - ui.dp(22.0f)), chip.h };
                muiDrawTextAligned(flabel, txtR, muiFitTextSize(flabel, txtR.w, ui.dp(11.5f), ui.dp(8.5f)), on ? pal.phosphorBright : pal.phosphorDim, MuiAlign::Start, MuiAlign::Center);
            }
        }

        mapView.build(ui, "automap.map", mapArea, markers);
    }

} // namespace

void muiAutomapScreenRun()
{
    AutomapScreen& screen = gAutomapScreen;
    screen.reset();
    muiPush(&screen);

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        switch (keyCode) {
        // The game's keys closing the automap.
        case KEY_ESCAPE:
        case KEY_TAB:
        case KEY_UPPERCASE_A:
        case KEY_LOWERCASE_A:
            screen.back();
            break;
        }

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            screen.finished = true;
        }

        devAutotestTick();

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    muiRemove(&screen);
}

} // namespace fallout
