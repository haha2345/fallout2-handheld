#include "mui.h"
#include "mui_icons.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <stdio.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "art.h"
#include "dev_autotest.h"
#include "exploration_ux.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "kb.h"
#include "mui_focus.h"
#include "quest_tracker.h"
#include "scripts.h"
#include "settings.h"
#include "svga.h"
#include "worldmap.h"

namespace fallout {

namespace {

    const MuiColor kFogUnknown = muiRgb(0x000000);
    constexpr unsigned char kFogKnownAlpha = 120;
    const MuiColor kLabelBackground = muiRgb(0x000000, 150);
    const MuiColor kDestination = muiRgb(0xFFB000);
    const MuiColor kEncounter = muiRgb(0xFF5A3C);
    const MuiColor kEncounterSpecial = muiRgb(0xFFB000);
    const MuiColor kFuel = muiRgb(0x3FA04E);

    // Texts in `game\ce.msg`.
    constexpr int kTextTowns = 315;
    constexpr int kTextHere = 316;
    constexpr int kTextDestination = 317;
    constexpr int kTextVisited = 318;
    constexpr int kTextEnter = 319;
    constexpr int kTextEnterWasteland = 320;
    constexpr int kTextGas = 321;

    // A finger's target around small marks, dp.
    constexpr float kTouchRadius = 26.0f;

    std::u32string gameText(const std::string& text)
    {
        return muiDecodeGameText(text.c_str());
    }

    void drawWorldmapStarIcon(float cx, float cy, float outerR, MuiColor color)
    {
        constexpr int kPoints = 5;
        float innerR = outerR * 0.42f;
        std::vector<SDL_FPoint> ring;
        ring.reserve(kPoints * 2);
        for (int i = 0; i < kPoints * 2; i++) {
            float angle = -static_cast<float>(M_PI) * 0.5f + static_cast<float>(i) * static_cast<float>(M_PI) / static_cast<float>(kPoints);
            float r = (i % 2 == 0) ? outerR : innerR;
            ring.push_back({ cx + std::cos(angle) * r, cy + std::sin(angle) * r });
        }
        for (int i = 0; i < kPoints; i++) {
            int tip = i * 2;
            int prevInner = (tip + kPoints * 2 - 1) % (kPoints * 2);
            int nextInner = (tip + 1) % (kPoints * 2);
            muiFillConvex({ { cx, cy }, ring[prevInner], ring[tip] }, color);
            muiFillConvex({ { cx, cy }, ring[tip], ring[nextInner] }, color);
        }
    }

    // The world map as the game's world: its terrain, explored parts, towns,
    // the party and where it goes over the whole screen (a finger moves it, two
    // fingers zoom); the game's date, the car's gas, the menu button (the game
    // menu, `muiWorldmapMenuRun`, which hides them as it hides the touch HUD)
    // and the towns' list float over it; "Enter" shows where the party can
    // enter.
    class WorldmapScreen : public MuiScreen {
    public:
        WorldmapScreen() { modal = true; }

        bool coversScreen() override { return true; }
        bool hidesHud() override { return true; }
        void build(MuiContext& ui) override;
        void back() override;

        MuiWorldmapAction pending;

    private:
        WorldmapMobileState state;
        MuiPanZoom view;
        bool viewReady = false;
        // The camera goes with the party ([enhancements]
        // `worldmap_follow_party`), until the map is moved by a finger.
        bool following = true;
        bool wasWalking = false;
        bool townsOpen = false;
        // -1 = off, 0..2 = adding HandheldPinType, 3 = remove pin
        int pinTool = -1;
        bool pinsMenuOpen = false;
        bool gamepadCursorValid = false;
        float gamepadCursorX = 0.0f;
        float gamepadCursorY = 0.0f;
        unsigned int lastGamepadMs = 0;

        std::vector<unsigned char> fogSource;
        std::vector<unsigned char> fogPixels;
        unsigned int fogVersion = 0;

        void setupView(const MuiRect& screen, MuiContext& ui);
        void keepInside(const MuiRect& screen);
        void toScreen(const MuiRect& screen, float x, float y, float* screenX, float* screenY) const;

        void drawMap(MuiContext& ui, const MuiRect& screen);
        void drawFog(const MuiRect& screen);
        void drawTowns(MuiContext& ui, const MuiRect& screen);
        void drawParty(MuiContext& ui, const MuiRect& screen);
        bool togglePinAtWorld(float worldX, float worldY, float hitRadiusWorld, int requestedTool);
        void handleWorldPointAction(MuiContext& ui, const MuiRect& screen, float worldX, float worldY);
        void handleMapTap(MuiContext& ui, const MuiRect& screen);
        void updateGamepadCursor(MuiContext& ui, const MuiRect& screen, const MuiRect& safe);

        void buildStatus(MuiContext& ui, const MuiRect& rect);
        MuiRect townsPanelRect(MuiContext& ui, const MuiRect& anchor) const;
        void buildTowns(MuiContext& ui, const MuiRect& panel);
        void buildEnter(MuiContext& ui, const MuiRect& safe);

    public:
        std::u32string areaName(int area) const;
        // Where the party is: the town's name, empty in the wasteland.
        std::u32string partyPlace() const;

    private:
        void ask(MuiWorldmapActionType type, float x = 0.0f, float y = 0.0f, int area = -1);
    };

    void WorldmapScreen::ask(MuiWorldmapActionType type, float x, float y, int area)
    {
        pending.type = type;
        pending.x = x;
        pending.y = y;
        pending.area = area;
    }

    void WorldmapScreen::back()
    {
        // The towns' list or pin menu closes; the world map itself is left by entering a place.
        if (pinsMenuOpen) {
            pinsMenuOpen = false;
            return;
        }
        if (pinTool != -1) {
            pinTool = -1;
            return;
        }
        townsOpen = false;
    }

    std::u32string WorldmapScreen::areaName(int area) const
    {
        for (const WorldmapMobileCity& city : state.cities) {
            if (city.area == area) {
                return gameText(city.name);
            }
        }
        return std::u32string();
    }

    // Where the party is: the title a mod gave the town (sfall shows it
    // over the party), else its name.
    std::u32string WorldmapScreen::partyPlace() const
    {
        for (const WorldmapMobileCity& city : state.cities) {
            if (city.area == state.currentArea && !city.title.empty()) {
                return gameText(city.title);
            }
        }
        return areaName(state.currentArea);
    }

    void WorldmapScreen::setupView(const MuiRect& screen, MuiContext& ui)
    {
        // The whole screen always shows the map: it's never smaller.
        float cover = std::max(screen.w / std::max(state.width, 1), screen.h / std::max(state.height, 1));
        view.minZoom = cover;
        view.maxZoom = std::max(cover, ui.dp(4.0f));

        if (!viewReady) {
            view.zoom = std::clamp(ui.dp(1.4f), view.minZoom, view.maxZoom);
            view.centerX = state.partyX;
            view.centerY = state.partyY;
            viewReady = true;
        }
        view.zoom = std::clamp(view.zoom, view.minZoom, view.maxZoom);
    }

    void WorldmapScreen::keepInside(const MuiRect& screen)
    {
        float halfWidth = screen.w / 2.0f / view.zoom;
        float halfHeight = screen.h / 2.0f / view.zoom;
        view.centerX = std::clamp(view.centerX, halfWidth, std::max(state.width - halfWidth, halfWidth));
        view.centerY = std::clamp(view.centerY, halfHeight, std::max(state.height - halfHeight, halfHeight));
    }

    void WorldmapScreen::toScreen(const MuiRect& screen, float x, float y, float* screenX, float* screenY) const
    {
        *screenX = screen.centerX() + (x - view.centerX) * view.zoom;
        *screenY = screen.centerY() + (y - view.centerY) * view.zoom;
    }

    void WorldmapScreen::drawMap(MuiContext& ui, const MuiRect& screen)
    {
        // Terrain: the game's art of the tiles in view.
        float left = view.centerX - screen.w / 2.0f / view.zoom;
        float top = view.centerY - screen.h / 2.0f / view.zoom;
        float right = view.centerX + screen.w / 2.0f / view.zoom;
        float bottom = view.centerY + screen.h / 2.0f / view.zoom;

        int rows = state.tilesPerRow > 0 ? static_cast<int>(state.tileFids.size()) / state.tilesPerRow : 0;
        int firstColumn = std::max(static_cast<int>(left / state.tileWidth), 0);
        int lastColumn = std::min(static_cast<int>(right / state.tileWidth), state.tilesPerRow - 1);
        int firstRow = std::max(static_cast<int>(top / state.tileHeight), 0);
        int lastRow = std::min(static_cast<int>(bottom / state.tileHeight), rows - 1);
        for (int row = firstRow; row <= lastRow; row++) {
            for (int column = firstColumn; column <= lastColumn; column++) {
                int width;
                int height;
                SDL_Texture* texture = muiPictureTexture(FrmId(state.tileFids[row * state.tilesPerRow + column]), &width, &height);
                if (texture == nullptr) {
                    continue;
                }

                // Whole pixels: no seams between tiles.
                float x1;
                float y1;
                float x2;
                float y2;
                toScreen(screen, static_cast<float>(column * state.tileWidth), static_cast<float>(row * state.tileHeight), &x1, &y1);
                toScreen(screen, static_cast<float>((column + 1) * state.tileWidth), static_cast<float>((row + 1) * state.tileHeight), &x2, &y2);
                MuiRect rect = { std::floor(x1), std::floor(y1), std::floor(x2) - std::floor(x1), std::floor(y2) - std::floor(y1) };
                muiDrawTexture(texture, rect);
            }
        }
    }

    void WorldmapScreen::drawFog(const MuiRect& screen)
    {
        // Explored parts: unknown ones black, known but not visited dimmed; a
        // texture of a pixel each, smoothly scaled (soft edges, no seams).
        size_t count = state.subtiles.size();
        if (count == 0) {
            return;
        }

        if (fogSource != state.subtiles) {
            fogSource = state.subtiles;
            fogPixels.resize(count * 4);
            for (size_t index = 0; index < count; index++) {
                unsigned char value = state.subtiles[index];
                fogPixels[index * 4] = 0;
                fogPixels[index * 4 + 1] = 0;
                fogPixels[index * 4 + 2] = 0;
                fogPixels[index * 4 + 3] = value == 0 ? 255 : (value == 1 ? kFogKnownAlpha : 0);
            }
            fogVersion++;
        }

        SDL_Texture* texture = muiRgbaTexture("worldmap.fog", fogPixels.data(), state.subtilesPerRow, state.subtileRows, fogVersion);
        if (texture == nullptr) {
            return;
        }
        SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);

        float x1;
        float y1;
        float x2;
        float y2;
        toScreen(screen, 0.0f, 0.0f, &x1, &y1);
        toScreen(screen, static_cast<float>(state.subtilesPerRow * state.subtileSize), static_cast<float>(state.subtileRows * state.subtileSize), &x2, &y2);
        muiDrawTexture(texture, { x1, y1, x2 - x1, y2 - y1 });
    }

    void WorldmapScreen::drawTowns(MuiContext& ui, const MuiRect& screen)
    {
        const MuiTheme& theme = muiTheme();
        for (const WorldmapMobileCity& city : state.cities) {
            float x;
            float y;
            toScreen(screen, city.x, city.y, &x, &y);
            float radius = std::max(city.radius * view.zoom, ui.dp(8.0f));
            if (x + radius < screen.x || x - radius > screen.right() || y + radius < screen.y || y - radius > screen.bottom() + ui.dp(30.0f)) {
                continue;
            }

            bool destination = city.area == state.destinationArea;
            bool current = city.area == state.currentArea;
            bool hasPinnedQuest = questTrackerCityHasPinnedQuest(city.area)
                || (!city.name.empty() && questTrackerCityNameHasPinnedQuest(city.name.c_str()));
            bool hasQuest = hasPinnedQuest || explorationUxQuestMarksCity(city.area, city.name);
            MuiColor color = destination ? kDestination : (hasQuest ? kSkinAmber : theme.accent);

            if (hasPinnedQuest) {
                float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ui.now) * 0.0055f);
                float diamondR = radius + ui.dp(6.0f + 3.0f * pulse);
                Uint8 pulseAlpha = static_cast<Uint8>(165 + 90 * pulse);
                muiDrawPolyline(
                    { { x, y - diamondR }, { x + diamondR, y }, { x, y + diamondR }, { x - diamondR, y } },
                    ui.dp(2.2f),
                    kSkinFocusGold.withAlpha(pulseAlpha),
                    true);
            } else if (hasQuest) {
                muiStrokeCircle(x, y, radius + ui.dp(3.5f), ui.dp(1.5f), kSkinFocusGold.withAlpha(180));
            }

            if (city.visited || current) {
                muiFillCircle(x, y, radius, color.withAlpha(current ? 40 : 22));
                muiStrokeCircle(x, y, radius, ui.dp(current ? 2.5f : 2.0f), color);
            } else {
                // Known, not visited yet: a dashed ring.
                constexpr int kDashes = 24;
                for (int dash = 0; dash < kDashes; dash += 2) {
                    float a1 = dash * 2.0f * static_cast<float>(M_PI) / kDashes;
                    float a2 = (dash + 1) * 2.0f * static_cast<float>(M_PI) / kDashes;
                    muiDrawLine(x + std::cos(a1) * radius, y + std::sin(a1) * radius, x + std::cos(a2) * radius, y + std::sin(a2) * radius, ui.dp(2.0f), color.withAlpha(210));
                }
            }

            // Amber-gold quest badge at top-right of city circle (★ for pinned, ! for active).
            if (hasQuest) {
                float badgeR = ui.dp(7.5f);
                float bx = x + radius * 0.72f;
                float by = y - radius * 0.72f;
                muiFillCircle(bx, by, badgeR + ui.dp(1.5f), muiRgb(0x161205, 230));
                muiFillCircle(bx, by, badgeR, kSkinAmber);
                muiStrokeCircle(bx, by, badgeR, ui.dp(1.2f), kSkinFocusGold);
                if (hasPinnedQuest) {
                    drawWorldmapStarIcon(bx, by, badgeR * 0.65f, muiRgb(0x161205));
                } else {
                    muiDrawTextAligned(U"!", { bx - badgeR, by - badgeR, badgeR * 2.0f, badgeR * 2.0f }, ui.dp(11.0f), muiRgb(0x161205), MuiAlign::Center, MuiAlign::Center);
                }
            }

            // Town names hidden by a mod: the place the party is at keeps
            // its title, as sfall shows it over the party.
            std::u32string name = !city.label.empty() ? gameText(city.label) : city.area == state.currentArea ? partyPlace()
                                                                                                              : std::u32string();
            if (!name.empty()) {
                float size = ui.dp(12.0f);
                float width = muiTextWidth(name, size) + ui.dp(10.0f);
                MuiRect label = { x - width / 2.0f, y + radius + ui.dp(3.0f), width, ui.dp(18.0f) };
                muiFillRoundRect(label, ui.dp(4.0f), kLabelBackground);
                muiDrawTextAligned(name, label, size, destination ? kDestination : theme.text, MuiAlign::Center, MuiAlign::Center);
            }
        }
    }

    void WorldmapScreen::drawParty(MuiContext& ui, const MuiRect& screen)
    {
        const MuiTheme& theme = muiTheme();
        float partyX;
        float partyY;
        toScreen(screen, state.partyX, state.partyY, &partyX, &partyY);

        // Where it goes: dots to the mark (a town's ring is its mark).
        if (state.walking) {
            float destinationX;
            float destinationY;
            toScreen(screen, state.destinationX, state.destinationY, &destinationX, &destinationY);
            float dx = destinationX - partyX;
            float dy = destinationY - partyY;
            float length = std::sqrt(dx * dx + dy * dy);
            float step = ui.dp(9.0f);
            for (float t = ui.dp(12.0f); t < length; t += step) {
                muiFillCircle(partyX + dx * t / length, partyY + dy * t / length, ui.dp(2.0f), kDestination);
            }

            if (state.destinationArea == -1) {
                float arm = ui.dp(7.0f);
                muiDrawLine(destinationX - arm, destinationY - arm, destinationX + arm, destinationY + arm, ui.dp(3.0f), kDestination);
                muiDrawLine(destinationX - arm, destinationY + arm, destinationX + arm, destinationY - arm, ui.dp(3.0f), kDestination);
            }
        }

        if (state.encounter) {
            // The game's encounter icon blinks: bright and dim.
            MuiColor color = state.encounterSpecial ? kEncounterSpecial : kEncounter;
            float radius = ui.dp(state.encounterBright ? 16.0f : 12.0f);
            muiFillCircle(partyX, partyY, radius, color.withAlpha(state.encounterBright ? 90 : 40));
            muiStrokeCircle(partyX, partyY, radius, ui.dp(3.0f), color);
            muiDrawTextAligned(U"!", { partyX - radius, partyY - radius, radius * 2.0f, radius * 2.0f }, ui.dp(16.0f), color, MuiAlign::Center, MuiAlign::Center);
            return;
        }

        muiFillCircle(partyX, partyY, ui.dp(11.0f), theme.accent.withAlpha(70));
        muiFillCircle(partyX, partyY, ui.dp(6.0f), theme.accent);
        muiStrokeCircle(partyX, partyY, ui.dp(6.0f), ui.dp(1.5f), muiRgb(0x000000));
    }

    bool WorldmapScreen::togglePinAtWorld(float worldX, float worldY, float hitRadiusWorld, int requestedTool)
    {
        if (worldX < 0.0f || worldY < 0.0f || worldX >= state.width || worldY >= state.height) {
            return false;
        }
        if (requestedTool == 3) {
            if (handheldPinsRemoveNearest(-1, 0, worldX, worldY, hitRadiusWorld)) {
                _gsound_red_butt_press(-1, 0);
            } else {
                soundPlayFile("iisxxxx1");
            }
            return true;
        }
        if (requestedTool == -1) {
            if (handheldPinsRemoveNearest(-1, 0, worldX, worldY, hitRadiusWorld)) {
                _gsound_red_butt_press(-1, 0);
                return true;
            }
            requestedTool = static_cast<int>(HandheldPinType::Quest);
        }
        HandheldMapPin pin;
        pin.mapId = -1;
        pin.elevation = 0;
        pin.x = worldX;
        pin.y = worldY;
        pin.type = static_cast<HandheldPinType>(std::clamp(requestedTool, 0, 2));
        handheldPinsAdd(pin);
        _gsound_red_butt_press(-1, 0);
        return true;
    }

    void WorldmapScreen::handleWorldPointAction(MuiContext& ui, const MuiRect& screen, float worldX, float worldY)
    {
        if (state.encounter) {
            return;
        }

        float tapX = 0.0f;
        float tapY = 0.0f;
        toScreen(screen, worldX, worldY, &tapX, &tapY);

        if (pinTool != -1) {
            if (togglePinAtWorld(worldX, worldY, ui.dp(kTouchRadius) / view.zoom, pinTool)) {
                pinTool = -1;
            }
            return;
        }

        // The party: enter where it stands (the game's tap on it).
        float partyX;
        float partyY;
        toScreen(screen, state.partyX, state.partyY, &partyX, &partyY);
        if (!state.walking && std::hypot(tapX - partyX, tapY - partyY) <= ui.dp(kTouchRadius)) {
            ask(MuiWorldmapActionType::Enter);
            return;
        }

        // A town: go to its center.
        for (const WorldmapMobileCity& city : state.cities) {
            float x;
            float y;
            toScreen(screen, city.x, city.y, &x, &y);
            float radius = std::max(city.radius * view.zoom, ui.dp(kTouchRadius));
            if (std::hypot(tapX - x, tapY - y) <= radius) {
                if (city.area == state.currentArea) {
                    return;
                }
                bool listed = std::find(state.destinations.begin(), state.destinations.end(), city.area) != state.destinations.end();
                if (listed) {
                    ask(MuiWorldmapActionType::TravelToArea, 0.0f, 0.0f, city.area);
                } else {
                    ask(MuiWorldmapActionType::TravelTo, city.x, city.y);
                }
                return;
            }
        }

        if (worldX >= 0.0f && worldY >= 0.0f && worldX < state.width && worldY < state.height) {
            ask(MuiWorldmapActionType::TravelTo, worldX, worldY);
        }
    }

    void WorldmapScreen::handleMapTap(MuiContext& ui, const MuiRect& screen)
    {
        float tapX = ui.pointerX();
        float tapY = ui.pointerY();
        float worldX = view.centerX + (tapX - screen.centerX()) / view.zoom;
        float worldY = view.centerY + (tapY - screen.centerY()) / view.zoom;
        handleWorldPointAction(ui, screen, worldX, worldY);
    }

    void WorldmapScreen::updateGamepadCursor(MuiContext& ui, const MuiRect& screen, const MuiRect& safe)
    {
        if (!gamepadIsActive()) {
            gamepadCursorValid = false;
            lastGamepadMs = ui.now;
            return;
        }

        float dtSec = (lastGamepadMs != 0 && ui.now >= lastGamepadMs)
            ? std::clamp(static_cast<float>(ui.now - lastGamepadMs) / 1000.0f, 0.0f, 0.05f)
            : 0.016f;
        lastGamepadMs = ui.now;

        if (!gamepadCursorValid) {
            gamepadCursorX = state.partyX;
            gamepadCursorY = state.partyY;
            gamepadCursorValid = true;
        }

        float zoomInOut = gamepadRightTrigger() - gamepadLeftTrigger();
        if (fabsf(zoomInOut) > 0.05f) {
            view.zoom = std::clamp(view.zoom * std::exp(zoomInOut * 1.4f * dtSec), view.minZoom, view.maxZoom);
            keepInside(screen);
        }

        if (townsOpen || pinsMenuOpen || state.encounter) {
            return;
        }

        float mx = 0.0f;
        float my = 0.0f;
        gamepadLeftStick(&mx, &my);
        if (std::hypot(mx, my) < 0.18f) {
            mx = (gamepadUiPressed(GamepadButton::DPadRight) ? 1.0f : 0.0f) - (gamepadUiPressed(GamepadButton::DPadLeft) ? 1.0f : 0.0f);
            my = (gamepadUiPressed(GamepadButton::DPadDown) ? 1.0f : 0.0f) - (gamepadUiPressed(GamepadButton::DPadUp) ? 1.0f : 0.0f);
            float dmag = std::hypot(mx, my);
            if (dmag > 1.0f) {
                mx /= dmag;
                my /= dmag;
            }
        }

        if (std::hypot(mx, my) >= 0.18f) {
            constexpr float kGamepadCursorSpeedDpPerSec = 240.0f;
            float cursorSpeedWorld = (ui.dp(kGamepadCursorSpeedDpPerSec) / std::max(view.zoom, 0.25f)) * dtSec;
            gamepadCursorX = std::clamp(gamepadCursorX + mx * cursorSpeedWorld, 0.0f, static_cast<float>(std::max(state.width - 1, 0)));
            gamepadCursorY = std::clamp(gamepadCursorY + my * cursorSpeedWorld, 0.0f, static_cast<float>(std::max(state.height - 1, 0)));
            following = false;

            float sx = 0.0f;
            float sy = 0.0f;
            toScreen(screen, gamepadCursorX, gamepadCursorY, &sx, &sy);
            float edgeMargin = ui.dp(64.0f);
            if (sx < safe.x + edgeMargin) {
                view.centerX -= (safe.x + edgeMargin - sx) / view.zoom;
            } else if (sx > safe.right() - edgeMargin) {
                view.centerX += (sx - (safe.right() - edgeMargin)) / view.zoom;
            }
            if (sy < safe.y + edgeMargin) {
                view.centerY -= (safe.y + edgeMargin - sy) / view.zoom;
            } else if (sy > safe.bottom() - edgeMargin) {
                view.centerY += (sy - (safe.bottom() - edgeMargin)) / view.zoom;
            }
            keepInside(screen);
        }

        if (ui.interactive()) {
            if (gamepadUiJustPressed(GamepadButton::A)) {
                handleWorldPointAction(ui, screen, gamepadCursorX, gamepadCursorY);
            } else if (gamepadUiJustPressed(GamepadButton::Y)) {
                togglePinAtWorld(gamepadCursorX, gamepadCursorY, ui.dp(kTouchRadius) / view.zoom, pinTool);
            } else if (gamepadUiJustPressed(GamepadButton::X) && !state.walking) {
                ask(MuiWorldmapActionType::Enter);
            } else if (gamepadUiJustPressed(GamepadButton::Start)) {
                ask(MuiWorldmapActionType::Menu);
            } else if (settings.handheld.worldmap_speed_ctrl && gamepadUiJustPressed(GamepadButton::RB)) {
                settings.handheld.worldmap_speed = (std::clamp(settings.handheld.worldmap_speed, 1, 3) % 3) + 1;
                settingsSave();
                _gsound_med_butt_press(-1, 0);
            }
        }
    }

    void WorldmapScreen::buildStatus(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();

        int month;
        int day;
        int year;
        gameTimeGetDate(&month, &day, &year);
        unsigned int minutes = gameTimeGetTime() / 600;
        char date[48];
        snprintf(date, sizeof(date), "%02d.%02d.%04d  %02u:%02u", day, month, year, minutes / 60 % 24, minutes % 60);
        std::u32string text = muiDecodeUtf8(date);

        float padding = ui.dp(10.0f);
        float size = ui.dp(13.0f);
        std::u32string gas = muiDecodeGameText(muiText(kTextGas, "Gas"));
        float width = std::max(muiTextWidth(text, size), state.inCar ? ui.dp(150.0f) : 0.0f) + padding * 2.0f;
        MuiRect chip = { rect.x, rect.y, width, rect.h };
        muiFillRoundRect(chip, ui.dp(theme.radius), theme.panel.withAlpha(235));
        muiStrokeRoundRect(chip, ui.dp(theme.radius), ui.dp(theme.borderWidth), theme.panelBorder);
        ui.mark("worldmap.status", chip);

        auto drawSpeedChip = [&]() {
            if (!settings.handheld.worldmap_speed_ctrl) {
                return;
            }
            int spd = std::clamp(settings.handheld.worldmap_speed, 1, 3);
            char spdBuf[64];
            snprintf(spdBuf, sizeof(spdBuf), muiText(1593, "Speed %dx"), spd);
            std::u32string spdText = muiDecodeGameText(spdBuf);
            float spdW = std::max(ui.dp(68.0f), muiTextWidth(spdText, size) + ui.dp(20.0f));
            MuiRect spdRect = { chip.right() + ui.dp(8.0f), rect.y, spdW, rect.h };
            bool spdPressed = false;
            if (ui.touchable("worldmap.speed", spdRect, &spdPressed)) {
                settings.handheld.worldmap_speed = (spd % 3) + 1;
                settingsSave();
                _gsound_med_butt_press(-1, 0);
            }
            bool boosted = spd > 1;
            muiFillRoundRect(spdRect, ui.dp(theme.radius), spdPressed ? theme.buttonPressed : (boosted ? muiRgb(0x362C0D, 240) : theme.panel.withAlpha(235)));
            muiStrokeRoundRect(spdRect, ui.dp(theme.radius), ui.dp(theme.borderWidth), boosted ? kSkinAmber : theme.panelBorder);
            muiDrawTextAligned(spdText, spdRect, size, boosted ? kSkinAmber : theme.text, MuiAlign::Center, MuiAlign::Center);
        };

        if (!state.inCar) {
            muiDrawTextAligned(text, chip.inset(padding, 0.0f), size, theme.text, MuiAlign::Start, MuiAlign::Center);
            drawSpeedChip();
            return;
        }

        // In the car: its gas under the date.
        MuiRect line = { chip.x + padding, chip.y + ui.dp(4.0f), chip.w - padding * 2.0f, chip.h / 2.0f - ui.dp(4.0f) };
        muiDrawTextAligned(text, line, size, theme.text, MuiAlign::Start, MuiAlign::Center);
        MuiRect gasLine = { line.x, line.bottom(), line.w, chip.bottom() - line.bottom() - ui.dp(4.0f) };
        float labelSize = ui.dp(10.0f);
        float labelWidth = muiTextWidth(gas, labelSize) + ui.dp(6.0f);
        muiDrawTextAligned(gas, gasLine, labelSize, theme.textDim, MuiAlign::Start, MuiAlign::Center);
        MuiRect bar = { gasLine.x + labelWidth, gasLine.centerY() - ui.dp(3.0f), gasLine.w - labelWidth, ui.dp(6.0f) };
        muiStrokeRoundRect(bar, ui.dp(3.0f), ui.dp(1.0f), theme.panelBorder);
        muiFillRoundRect({ bar.x, bar.y, bar.w * state.fuel, bar.h }, ui.dp(3.0f), state.fuel > 0.15f ? kFuel : kEncounter);
        drawSpeedChip();
    }

    // Sizes of the towns' list, dp.
    constexpr float kTownsInset = 8.0f;
    constexpr float kTownsHeaderHeight = 40.0f;
    constexpr float kTownsRowHeight = 44.0f;
    constexpr float kTownsGap = 5.0f;

    // In the button's place (its header the button's), as tall as its towns,
    // scrolling under its header when they don't fit.
    MuiRect WorldmapScreen::townsPanelRect(MuiContext& ui, const MuiRect& anchor) const
    {
        MuiRect safe = ui.safeRect();
        float width = std::min(ui.dp(300.0f), safe.w * 0.5f);
        float contentHeight = state.destinations.size() * ui.dp(kTownsRowHeight + kTownsGap);
        float top = anchor.y;
        float maxHeight = safe.bottom() - ui.dp(8.0f) - top;
        float height = std::min(ui.dp(kTownsHeaderHeight) + contentHeight + ui.dp(kTownsInset) * 2.0f, maxHeight);
        return { anchor.right() - width, top, width, height };
    }

    void WorldmapScreen::buildTowns(MuiContext& ui, const MuiRect& panel)
    {
        const MuiTheme& theme = muiTheme();
        float inset = ui.dp(kTownsInset);
        float headerHeight = ui.dp(kTownsHeaderHeight);
        float rowHeight = ui.dp(kTownsRowHeight);
        float gap = ui.dp(kTownsGap);
        float contentHeight = state.destinations.size() * (rowHeight + gap);

        muiFillRoundRect(panel, ui.dp(theme.radius), theme.panel.withAlpha(255));
        muiStrokeRoundRect(panel, ui.dp(theme.radius), ui.dp(theme.borderWidth), theme.accent);

        // A tap beside it only closes it (the party doesn't go there).
        if (ui.tappedOutside(panel)) {
            townsOpen = false;
        }

        MuiRect header = { panel.x + inset, panel.y + inset, panel.w - inset * 2.0f, headerHeight };
        muiDrawTextAligned(muiDecodeGameText(muiText(kTextTowns, "Towns")), { header.x + ui.dp(4.0f), header.y, header.w, header.h }, ui.dp(15.0f), theme.text, MuiAlign::Start, MuiAlign::Center);
        MuiRect close = { header.right() - headerHeight, header.y, headerHeight, headerHeight };
        bool closePressed = false;
        if (ui.touchable("worldmap.towns.close", close, &closePressed)) {
            _gsound_red_butt_press(-1, 0);
            townsOpen = false;
        }
        muiDrawIcon(MuiIcon::Cancel, close.centerX(), close.centerY(), ui.dp(18.0f), closePressed ? theme.accent : theme.text);

        MuiRect list = { panel.x + inset, header.bottom() + ui.dp(4.0f), panel.w - inset * 2.0f, panel.bottom() - header.bottom() - ui.dp(4.0f) - inset };
        float offset = ui.scroll("worldmap.towns.list", list, contentHeight);
        bool scrolling = ui.isScrolling("worldmap.towns.list");

        muiPushClip(list);
        float y = list.y - offset;
        for (int area : state.destinations) {
            MuiRect row = { list.x, y, list.w, rowHeight };
            y += rowHeight + gap;
            if (row.bottom() < list.y || row.y > list.bottom()) {
                continue;
            }

            bool here = area == state.currentArea;
            bool destination = area == state.destinationArea;
            bool visited = false;
            std::string cityRawName;
            for (const WorldmapMobileCity& city : state.cities) {
                if (city.area == area) {
                    visited = city.visited;
                    cityRawName = city.name;
                }
            }
            bool hasPinnedQuest = questTrackerCityHasPinnedQuest(area)
                || (!cityRawName.empty() && questTrackerCityNameHasPinnedQuest(cityRawName.c_str()));
            bool hasQuest = hasPinnedQuest || explorationUxQuestMarksCity(area, cityRawName);

            bool pressed = false;
            if (ui.touchable("worldmap.towns.list." + std::to_string(area), row, &pressed) && !scrolling && !here) {
                _gsound_red_butt_press(-1, 0);
                townsOpen = false;
                ask(MuiWorldmapActionType::TravelToArea, 0.0f, 0.0f, area);
            }

            MuiColor border = destination ? kDestination : (hasQuest ? kSkinAmber : theme.buttonBorder);
            muiFillRoundRect(row, ui.dp(theme.radius - 2.0f), pressed ? theme.buttonPressed : theme.button);
            muiStrokeRoundRect(row, ui.dp(theme.radius - 2.0f), ui.dp(1.0f), border);

            std::u32string tag;
            if (here) {
                tag = muiDecodeGameText(muiText(kTextHere, "you're here"));
            } else if (destination) {
                tag = muiDecodeGameText(muiText(kTextDestination, "destination"));
            } else if (visited) {
                tag = muiDecodeGameText(muiText(kTextVisited, "visited"));
            }

            MuiRect text = row.inset(ui.dp(10.0f), 0.0f);
            float questBadgeW = 0.0f;
            if (hasQuest) {
                float badgeR = ui.dp(8.0f);
                float bx = text.x + badgeR;
                float by = text.centerY();
                muiFillCircle(bx, by, badgeR, kSkinAmber);
                muiStrokeCircle(bx, by, badgeR, ui.dp(1.0f), kSkinFocusGold);
                if (hasPinnedQuest) {
                    drawWorldmapStarIcon(bx, by, badgeR * 0.65f, muiRgb(0x161205));
                } else {
                    muiDrawTextAligned(U"!", { bx - badgeR, by - badgeR, badgeR * 2.0f, badgeR * 2.0f }, ui.dp(11.0f), muiRgb(0x161205), MuiAlign::Center, MuiAlign::Center);
                }
                questBadgeW = badgeR * 2.0f + ui.dp(6.0f);
            }
            float tagSize = ui.dp(11.0f);
            float tagWidth = tag.empty() ? 0.0f : muiTextWidth(tag, tagSize) + ui.dp(8.0f);
            std::u32string name = areaName(area);
            MuiRect nameRect = { text.x + questBadgeW, text.y, std::max(10.0f, text.w - tagWidth - questBadgeW), text.h };
            muiDrawTextAligned(name, nameRect, muiFitTextSize(name, nameRect.w, ui.dp(14.0f), ui.dp(10.0f)), (destination || hasQuest) ? kSkinAmber : theme.text, MuiAlign::Start, MuiAlign::Center);
            if (!tag.empty()) {
                muiDrawTextAligned(tag, text, tagSize, destination ? kDestination : theme.textDim, MuiAlign::End, MuiAlign::Center);
            }
        }
        muiPopClip();
    }

    void WorldmapScreen::buildEnter(MuiContext& ui, const MuiRect& safe)
    {
        const MuiTheme& theme = muiTheme();
        if (state.walking || state.encounter) {
            return;
        }

        // Where it stands: a town, or the wasteland (its encounter map).
        std::u32string label;
        if (state.currentArea >= 0) {
            std::u32string format = muiDecodeGameText(muiText(kTextEnter, "Enter %s"));
            std::u32string name = partyPlace();
            size_t at = format.find(U"%s");
            label = at != std::u32string::npos ? format.substr(0, at) + name + format.substr(at + 2) : format + U" " + name;
        } else {
            label = muiDecodeGameText(muiText(kTextEnterWasteland, "Enter the wasteland"));
        }

        float height = ui.dp(48.0f);
        float width = std::clamp(muiTextWidth(label, ui.dp(theme.buttonTextSize)) + ui.dp(48.0f), ui.dp(200.0f), safe.w * 0.6f);
        MuiRect button = { safe.centerX() - width / 2.0f, safe.bottom() - height - ui.dp(12.0f), width, height };
        if (ui.button("worldmap.enter", button, label, MuiButtonStyle::Primary)) {
            ask(MuiWorldmapActionType::Enter);
        }
    }

    void WorldmapScreen::build(MuiContext& ui)
    {
        const MuiTheme& theme = muiTheme();
        wmMobileGetState(&state);

        MuiRect screen = ui.screenRect();
        muiFillRect(screen, kFogUnknown);
        if (state.width <= 0 || state.height <= 0) {
            return;
        }

        setupView(screen, ui);

        // A new destination: the camera goes with the party again.
        if (state.walking && !wasWalking) {
            following = true;
        }
        wasWalking = state.walking;
        if (following && settings.enhancements.worldmap_follow_party && state.walking) {
            view.centerX += (state.partyX - view.centerX) * 0.2f;
            view.centerY += (state.partyY - view.centerY) * 0.2f;
        }
        keepInside(screen);

        // Towns under the fog, as the game draws them.
        drawMap(ui, screen);
        drawTowns(ui, screen);
        drawFog(screen);
        // Draw custom worldmap pins from handheld_pins.ini.
        for (const HandheldMapPin& pin : handheldPinsGetAll()) {
            if (pin.mapId != -1) {
                continue;
            }
            float px = 0.0f;
            float py = 0.0f;
            toScreen(screen, pin.x, pin.y, &px, &py);
            if (px < screen.x - ui.dp(20.0f) || px > screen.right() + ui.dp(20.0f) || py < screen.y - ui.dp(20.0f) || py > screen.bottom() + ui.dp(20.0f)) {
                continue;
            }
            MuiColor pinCol = pin.type == HandheldPinType::Lock ? muiRgb(0xFF7043)
                : (pin.type == HandheldPinType::Stash ? muiRgb(0x4FC3F7) : kSkinAmber);
            std::u32string glyph = pin.type == HandheldPinType::Lock ? U"L"
                : (pin.type == HandheldPinType::Stash ? U"S" : U"!");
            float pr = ui.dp(8.5f);
            muiFillCircle(px, py, pr + ui.dp(1.5f), muiRgb(0x000000, 210));
            muiFillCircle(px, py, pr, pinCol);
            muiDrawTextAligned(glyph, { px - pr, py - pr, pr * 2.0f, pr * 2.0f }, ui.dp(11.0f), muiRgb(0x101210), MuiAlign::Center, MuiAlign::Center);
        }
        drawParty(ui, screen);

        // As the touch HUD over the map: the game menu (the game's options
        // mode, `muiWorldmapMenuRun`) hides what floats over the world.
        if ((GameMode::getCurrentGameMode() & GameMode::kOptions) != 0) {
            return;
        }

        // What floats over the map takes its touches first.
        MuiRect safe = ui.safeRect();
        float margin = ui.dp(12.0f);
        float size = ui.dp(48.0f);

        MuiRect menu = { safe.x + margin, safe.y + margin, size, size };
        bool menuPressed = false;
        if (ui.touchable("worldmap.menu", menu, &menuPressed)) {
            _gsound_red_butt_press(-1, 0);
            townsOpen = false;
            ask(MuiWorldmapActionType::Menu);
        }
        muiFillRoundRect(menu, ui.dp(theme.radius), menuPressed ? theme.buttonPressed : theme.panel.withAlpha(235));
        muiStrokeRoundRect(menu, ui.dp(theme.radius), ui.dp(theme.borderWidth), theme.panelBorder);
        muiDrawIcon(MuiIcon::Menu, menu.centerX(), menu.centerY(), ui.dp(24.0f), theme.accent);

        buildStatus(ui, { menu.right() + ui.dp(8.0f), menu.y, 0.0f, size });

        if (settings.handheld.worldmap_speed_ctrl && state.encounter) {
            std::u32string encBanner = muiDecodeGameText(muiText(state.encounterSpecial ? 1595 : 1594, state.encounterSpecial ? "* Special Encounter Detected" : "! Wasteland Encounter Detected"));
            float eFont = ui.dp(14.5f);
            float eW = std::min(safe.w - ui.dp(24.0f), std::max(ui.dp(220.0f), muiTextWidth(encBanner, eFont) + ui.dp(32.0f)));
            float eH = ui.dp(38.0f);
            MuiRect bannerRect = { safe.centerX() - eW * 0.5f, menu.bottom() + ui.dp(10.0f), eW, eH };
            MuiColor borderCol = state.encounterSpecial ? kEncounterSpecial : kEncounter;
            MuiColor bgCol = state.encounterSpecial ? muiRgb(0x2B2308, 244) : muiRgb(0x2E110C, 244);
            muiFillRoundRect(bannerRect, ui.dp(8.0f), bgCol);
            muiStrokeRoundRect(bannerRect, ui.dp(8.0f), ui.dp(2.0f), borderCol);
            muiDrawTextAligned(encBanner, bannerRect, muiFitTextSize(encBanner, bannerRect.w - ui.dp(16.0f), eFont, ui.dp(11.0f)), borderCol, MuiAlign::Center, MuiAlign::Center);
        }

        std::u32string townsLabel = muiDecodeGameText(muiText(kTextTowns, "Towns"));
        float townsWidth = muiTextWidth(townsLabel, ui.dp(15.0f)) + ui.dp(56.0f);
        MuiRect towns = { safe.right() - margin - townsWidth, safe.y + margin, townsWidth, size };

        std::u32string pinsLabel = muiDecodeGameText(muiText(1402, "Map Pins"));
        float pinsWidth = muiTextWidth(pinsLabel, ui.dp(13.5f)) + ui.dp(24.0f);
        MuiRect pinsBtn = { towns.x - ui.dp(8.0f) - pinsWidth, safe.y + margin, pinsWidth, size };
        bool pinsToggled = false;
        if (!townsOpen) {
            bool pinsPressed = false;
            if (ui.touchable("worldmap.pins", pinsBtn, &pinsPressed)) {
                _gsound_red_butt_press(-1, 0);
                pinsMenuOpen = !pinsMenuOpen;
                pinsToggled = true;
                if (pinsMenuOpen) {
                    townsOpen = false;
                } else {
                    pinTool = -1;
                }
            }
            bool pinActive = pinsMenuOpen || pinTool != -1;
            muiFillRoundRect(pinsBtn, ui.dp(theme.radius), pinsPressed ? theme.buttonPressed : (pinActive ? muiRgb(0x362C0D, 240) : theme.panel.withAlpha(235)));
            muiStrokeRoundRect(pinsBtn, ui.dp(theme.radius), ui.dp(theme.borderWidth), pinActive ? kSkinAmber : theme.panelBorder);
            muiDrawTextAligned(pinsLabel, pinsBtn, ui.dp(13.5f), pinActive ? kSkinAmber : theme.text, MuiAlign::Center, MuiAlign::Center);
        }

        // The open list takes the button's place.
        if (!townsOpen) {
            bool townsPressed = false;
            if (ui.touchable("worldmap.towns", towns, &townsPressed)) {
                _gsound_red_butt_press(-1, 0);
                townsOpen = true;
                pinsMenuOpen = false;
            }
            muiFillRoundRect(towns, ui.dp(theme.radius), townsPressed ? theme.buttonPressed : theme.panel.withAlpha(235));
            muiStrokeRoundRect(towns, ui.dp(theme.radius), ui.dp(theme.borderWidth), theme.panelBorder);
            muiDrawIcon(MuiIcon::Map, towns.x + ui.dp(22.0f), towns.centerY(), ui.dp(20.0f), theme.accent);
            muiDrawTextAligned(townsLabel, { towns.x + ui.dp(40.0f), towns.y, towns.w - ui.dp(46.0f), towns.h }, ui.dp(15.0f), theme.text, MuiAlign::Start, MuiAlign::Center);
        }

        // "Enter" stays under the open list/menu, which covers it where they meet
        // (a touch there belongs to the list/menu).
        if (townsOpen) {
            MuiRect panel = townsPanelRect(ui, towns);
            bool interactive = ui.isInteractive;
            if (panel.contains(ui.pointerX(), ui.pointerY())) {
                ui.isInteractive = false;
            }
            buildEnter(ui, safe);
            ui.isInteractive = interactive;
            buildTowns(ui, panel);
        } else if (pinsMenuOpen) {
            float mw = ui.dp(190.0f);
            float rowH = ui.dp(36.0f);
            float mGap = ui.dp(4.0f);
            float mh = ui.dp(12.0f) + 4 * rowH + 3 * mGap;
            MuiRect pinsMenuRect = { std::max(safe.x + margin, pinsBtn.right() - mw), pinsBtn.bottom() + ui.dp(6.0f), mw, mh };
            bool interactive = ui.isInteractive;
            if (pinsMenuRect.contains(ui.pointerX(), ui.pointerY())) {
                ui.isInteractive = false;
            }
            buildEnter(ui, safe);
            ui.isInteractive = interactive;

            ui.region(pinsMenuRect);
            muiFillRoundRect(pinsMenuRect, ui.dp(6.0f), theme.panel.withAlpha(250));
            muiStrokeRoundRect(pinsMenuRect, ui.dp(6.0f), ui.dp(1.2f), kSkinAmber);

            if (!pinsToggled && ui.tappedOutside(pinsMenuRect)) {
                pinsMenuOpen = false;
            }

            const struct {
                int id;
                const char* fallback;
                int tool;
            } items[4] = {
                { 1403, "Add Lock Pin", 0 },
                { 1404, "Add Stash Pin", 1 },
                { 1405, "Add Quest Pin", 2 },
                { 1406, "Remove Pin", 3 },
            };
            float iy = pinsMenuRect.y + ui.dp(6.0f);
            for (int i = 0; i < 4; i++) {
                MuiRect r = { pinsMenuRect.x + ui.dp(6.0f), iy, pinsMenuRect.w - ui.dp(12.0f), rowH };
                iy += rowH + mGap;
                bool activeTool = pinTool == items[i].tool;
                if (ui.button("worldmap.pin." + std::to_string(i), r, muiDecodeGameText(muiText(items[i].id, items[i].fallback)), activeTool ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                    _gsound_med_butt_press(-1, 0);
                    pinTool = items[i].tool;
                    pinsMenuOpen = false;
                }
            }
        } else {
            buildEnter(ui, safe);

            // The map: a finger moves it (the camera stops following), two
            // zoom it, a tap goes there.
            bool tapped = false;
            if (ui.panZoom("worldmap.map", screen, &view, &tapped)) {
                if (ui.pointerDown() && !tapped) {
                    following = false;
                }
                keepInside(screen);
            }
            if (tapped) {
                handleMapTap(ui, screen);
            }
        }

        updateGamepadCursor(ui, screen, safe);
        if (gamepadCursorValid && !townsOpen && !pinsMenuOpen && !state.encounter) {
            float cx = 0.0f;
            float cy = 0.0f;
            toScreen(screen, gamepadCursorX, gamepadCursorY, &cx, &cy);
            float r = ui.dp(12.0f);
            float gap = ui.dp(4.0f);
            float thick = ui.dp(2.0f);
            muiStrokeCircle(cx, cy, r, thick, kSkinFocusGold);
            muiDrawLine(cx - r - gap, cy, cx - gap, cy, thick, kSkinFocusGold);
            muiDrawLine(cx + gap, cy, cx + r + gap, cy, thick, kSkinFocusGold);
            muiDrawLine(cx, cy - r - gap, cx, cy - gap, thick, kSkinFocusGold);
            muiDrawLine(cx, cy + gap, cx, cy + r + gap, thick, kSkinFocusGold);

            std::u32string hint = muiDecodeGameText(muiText(1469, "[A] Travel")) + U"   " + muiDecodeGameText(muiText(1470, "[Y] Pin"));
            float hintSize = ui.dp(11.5f);
            float hw = muiTextWidth(hint, hintSize) + ui.dp(16.0f);
            float hh = muiLineHeight(hintSize) + ui.dp(6.0f);
            MuiRect hintPill = { safe.x + margin, safe.bottom() - hh - ui.dp(10.0f), hw, hh };
            muiFillRoundRect(hintPill, ui.dp(4.0f), kSkinCrtBg.withAlpha(220));
            muiStrokeRoundRect(hintPill, ui.dp(4.0f), ui.dp(1.0f), kSkinAmber);
            muiDrawTextAligned(hint, hintPill, hintSize, kSkinCrtGreenBright, MuiAlign::Center, MuiAlign::Center);
        }
    }

    WorldmapScreen* gWorldmapScreen = nullptr;

    // The town's picture from the game with its entrances; the town's name at
    // the top left, Back at the right edge.
    class TownMapScreen : public MuiScreen {
    public:
        explicit TownMapScreen(const MuiTownMapView& view)
            : view(view)
        {
            modal = true;
        }

        bool coversScreen() override { return true; }
        bool hidesHud() override { return true; }
        void build(MuiContext& ui) override;
        void back() override { finished = true; }

        int result = -1;

    private:
        MuiTownMapView view;
    };

    void TownMapScreen::build(MuiContext& ui)
    {
        const MuiTheme& theme = muiTheme();
        muiFillRect(ui.screenRect(), kFogUnknown);

        MuiRect content;
        MuiRect rail;
        muiDialogLayout(ui, &content, &rail);
        if (muiGameScreenTabs(ui, rail, "townmap", MuiGameScreenTab::None, false) == MuiGameScreenTab::Back) {
            back();
        }

        int width;
        int height;
        SDL_Texture* texture = muiPictureTexture(FrmId(view.pictureFid), &width, &height);
        MuiRect picture = content;
        float scale = 1.0f;
        if (texture != nullptr && width > 0 && height > 0) {
            picture = muiFitRect(content, static_cast<float>(width), static_cast<float>(height));
            scale = picture.w / width;
            muiDrawTexture(texture, picture);
        }

        // The town's name, framed, over the picture's top left.
        std::u32string name = gameText(view.name);
        float nameSize = ui.dp(16.0f);
        MuiRect title = { content.x, content.y, muiTextWidth(name, nameSize) + ui.dp(28.0f), ui.dp(44.0f) };
        muiFillRoundRect(title, ui.dp(theme.radius), theme.panel.withAlpha(235));
        muiStrokeRoundRect(title, ui.dp(theme.radius), ui.dp(theme.borderWidth), theme.accent);
        muiDrawTextAligned(name, title, nameSize, theme.text, MuiAlign::Center, MuiAlign::Center);

        // Entrances: a mark with its name under it; both enter.
        for (const MuiTownMapEntrance& entrance : view.entrances) {
            float x = picture.x + entrance.x * scale;
            float y = picture.y + entrance.y * scale;
            std::u32string label = gameText(entrance.name);
            float labelSize = ui.dp(13.0f);
            float labelWidth = muiTextWidth(label, labelSize) + ui.dp(16.0f);
            float markRadius = ui.dp(9.0f);
            MuiRect labelRect = { x - labelWidth / 2.0f, y + markRadius + ui.dp(4.0f), labelWidth, ui.dp(28.0f) };
            if (labelRect.bottom() > content.bottom()) {
                labelRect.y = y - markRadius - ui.dp(4.0f) - labelRect.h;
            }
            labelRect.x = std::clamp(labelRect.x, content.x, std::max(content.x, content.right() - labelRect.w));
            labelRect.y = std::clamp(labelRect.y, content.y, std::max(content.y, content.bottom() - labelRect.h));
            float targetLeft = std::max(content.x, std::min(labelRect.x, x - ui.dp(kTouchRadius)));
            float targetTop = std::max(content.y, std::min(labelRect.y, y - ui.dp(kTouchRadius)));
            float targetRight = std::min(content.right(), std::max(labelRect.right(), x + ui.dp(kTouchRadius)));
            float targetBottom = std::min(content.bottom(), std::max(labelRect.bottom(), y + ui.dp(kTouchRadius)));
            MuiRect target = { targetLeft, targetTop, std::max(0.0f, targetRight - targetLeft), std::max(0.0f, targetBottom - targetTop) };

            bool pressed = false;
            if (ui.touchable("townmap.entrance." + std::to_string(entrance.index), target, &pressed)) {
                _gsound_red_butt_press(-1, 0);
                result = entrance.index;
                finished = true;
            }

            muiFillCircle(x, y, markRadius, pressed ? theme.accent : theme.panel);
            muiStrokeCircle(x, y, markRadius, ui.dp(2.5f), theme.accent);
            if (!label.empty()) {
                muiFillRoundRect(labelRect, ui.dp(6.0f), pressed ? theme.buttonPressed : theme.panel.withAlpha(235));
                muiStrokeRoundRect(labelRect, ui.dp(6.0f), ui.dp(1.0f), theme.buttonBorder);
                muiDrawTextAligned(label, labelRect, labelSize, theme.text, MuiAlign::Center, MuiAlign::Center);
            }
        }
    }

} // namespace

void muiWorldmapShow()
{
    if (gWorldmapScreen == nullptr) {
        gWorldmapScreen = new WorldmapScreen();
        muiPush(gWorldmapScreen);
    }
}

void muiWorldmapHide()
{
    if (gWorldmapScreen != nullptr) {
        muiRemove(gWorldmapScreen);
        delete gWorldmapScreen;
        gWorldmapScreen = nullptr;
    }
}

void muiWorldmapBack()
{
    if (gWorldmapScreen != nullptr) {
        gWorldmapScreen->back();
    }
}

MuiWorldmapAction muiWorldmapTakeAction()
{
    MuiWorldmapAction action;
    if (gWorldmapScreen != nullptr) {
        action = gWorldmapScreen->pending;
        gWorldmapScreen->pending = MuiWorldmapAction();
    }
    return action;
}

void muiWorldmapMenuRun()
{
    // The game's options, as `showOptions`: its game mode is on meanwhile.
    ScopedGameMode gm(GameMode::kOptions);

    std::u32string place = gWorldmapScreen != nullptr ? gWorldmapScreen->partyPlace() : std::u32string();
    muiGameMenuRun(false, &place);
}

int muiTownMapRun(const MuiTownMapView& view)
{
    TownMapScreen screen(view);
    muiPush(&screen);

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE) {
            screen.back();
        } else if (keyCode >= KEY_1 && keyCode <= KEY_9) {
            // The game's number keys: its entrances shown.
            for (const MuiTownMapEntrance& entrance : view.entrances) {
                if (entrance.index == keyCode - KEY_1) {
                    screen.result = entrance.index;
                    screen.finished = true;
                }
            }
        }

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            screen.finished = true;
        }

        devAutotestTick();
        renderPresent();
        sharedFpsLimiter.throttle();
    }

    muiRemove(&screen);
    return screen.result;
}

} // namespace fallout
