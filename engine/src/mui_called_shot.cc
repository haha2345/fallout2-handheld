#include "mui.h"
#include "mui_icons.h"
#include "mui_screens.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>

#include "art.h"
#include "combat.h"
#include "dev_autotest.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "hud_layout.h"
#include "input.h"
#include "item.h"
#include "kb.h"
#include "mui_draw.h"
#include "mui_focus.h"
#include "mui_skin.h"
#include "object.h"
#include "svga.h"
#include "touch_hud.h"

namespace fallout {

namespace {

    // Critical tendency tag message IDs (ce.msg 1353..1358) mapped by HitLocation.
    std::u32string critTendencyTag(HitLocation loc)
    {
        switch (loc) {
        case HIT_LOCATION_EYES:
            return muiDecodeGameText(muiText(1353, "High Crit / Blind"));
        case HIT_LOCATION_HEAD:
            return muiDecodeGameText(muiText(1354, "High Damage / Stun"));
        case HIT_LOCATION_LEFT_ARM:
        case HIT_LOCATION_RIGHT_ARM:
            return muiDecodeGameText(muiText(1355, "May Disarm"));
        case HIT_LOCATION_TORSO:
            return muiDecodeGameText(muiText(1356, "Steady Hit"));
        case HIT_LOCATION_LEFT_LEG:
        case HIT_LOCATION_RIGHT_LEG:
            return muiDecodeGameText(muiText(1357, "Knockdown / Slow"));
        case HIT_LOCATION_GROIN:
            return muiDecodeGameText(muiText(1358, "Instant Knockdown"));
        default:
            return std::u32string();
        }
    }

    // Normalized anatomical node anchor inside the center Pip-Boy CRT box.
    SDL_FPoint anatomicalAnchor(HitLocation loc, const MuiRect& box)
    {
        float nx = 0.50f;
        float ny = 0.42f;
        switch (loc) {
        case HIT_LOCATION_HEAD:
            nx = 0.50f;
            ny = 0.16f;
            break;
        case HIT_LOCATION_EYES:
            nx = 0.50f;
            ny = 0.12f;
            break;
        case HIT_LOCATION_TORSO:
            nx = 0.50f;
            ny = 0.39f;
            break;
        case HIT_LOCATION_GROIN:
            nx = 0.50f;
            ny = 0.56f;
            break;
        case HIT_LOCATION_RIGHT_ARM:
            nx = 0.25f;
            ny = 0.38f;
            break;
        case HIT_LOCATION_LEFT_ARM:
            nx = 0.75f;
            ny = 0.38f;
            break;
        case HIT_LOCATION_RIGHT_LEG:
            nx = 0.38f;
            ny = 0.77f;
            break;
        case HIT_LOCATION_LEFT_LEG:
            nx = 0.62f;
            ny = 0.77f;
            break;
        default:
            break;
        }
        return { box.x + box.w * nx, box.y + box.h * ny };
    }

    // Draws a Pip-Boy phosphor green-line anatomical wireframe inside [box].
    void drawPipboyWireframe(const MuiRect& box, float dp)
    {
        auto pt = [&box](float nx, float ny) -> SDL_FPoint {
            return { box.x + box.w * nx, box.y + box.h * ny };
        };

        MuiColor wire = kSkinCrtGreen.withAlpha(190);
        MuiColor glow = kSkinCrtGreen.withAlpha(55);
        float thick = std::max(1.2f, 1.4f * dp);
        float glowThick = thick * 2.4f;

        auto strokePoly = [&](const std::vector<SDL_FPoint>& pts, bool closed) {
            muiDrawPolyline(pts, glowThick, glow, closed);
            muiDrawPolyline(pts, thick, wire, closed);
        };

        // Subtle tactical CRT grid ticks.
        MuiColor gridCol = kSkinCrtGreenDim.withAlpha(90);
        muiDrawLine(box.x + box.w * 0.12f, box.centerY(), box.right() - box.w * 0.12f, box.centerY(), std::max(1.0f, 0.8f * dp), gridCol);
        muiDrawLine(box.centerX(), box.y + box.h * 0.06f, box.centerX(), box.bottom() - box.h * 0.08f, std::max(1.0f, 0.8f * dp), gridCol);

        // Head & visor line.
        SDL_FPoint headCenter = pt(0.50f, 0.15f);
        float headR = std::min(box.w, box.h) * 0.085f;
        muiStrokeCircle(headCenter.x, headCenter.y, headR, glowThick, glow);
        muiStrokeCircle(headCenter.x, headCenter.y, headR, thick, wire);
        muiDrawLine(headCenter.x - headR * 0.55f, headCenter.y - headR * 0.2f, headCenter.x + headR * 0.55f, headCenter.y - headR * 0.2f, thick, kSkinCrtGreenBright.withAlpha(200));

        // Neck -> Torso hexagon.
        strokePoly({
                       pt(0.46f, 0.23f),
                       pt(0.54f, 0.23f),
                       pt(0.66f, 0.29f),
                       pt(0.61f, 0.52f),
                       pt(0.50f, 0.58f),
                       pt(0.39f, 0.52f),
                       pt(0.34f, 0.29f),
                   },
            true);

        // Right arm (viewer left).
        strokePoly({ pt(0.34f, 0.29f), pt(0.24f, 0.37f), pt(0.20f, 0.53f) }, false);
        // Left arm (viewer right).
        strokePoly({ pt(0.66f, 0.29f), pt(0.76f, 0.37f), pt(0.80f, 0.53f) }, false);
        // Right leg (viewer left).
        strokePoly({ pt(0.42f, 0.54f), pt(0.38f, 0.72f), pt(0.35f, 0.89f) }, false);
        // Left leg (viewer right).
        strokePoly({ pt(0.58f, 0.54f), pt(0.62f, 0.72f), pt(0.65f, 0.89f) }, false);
    }

    // Interface 6: Pip-Boy green-line anatomical target + 8 industrial nameplate cards.
    class CalledShotScreen : public MuiScreen {
    public:
        Object* critter = nullptr;
        HitMode hitMode = HIT_MODE_RIGHT_WEAPON_PRIMARY;
        CalledShotTarget targets[kCalledShotTargetCount];
        int chosen = -1;
        bool cancelled = false;
        int lastActiveIndex = 0;

        CalledShotScreen()
        {
            modal = true;
        }

        void build(MuiContext& ui) override;
        void back() override { cancelled = true; }

    private:
        MuiRect freeArea(MuiContext& ui);
        MuiRect buildTargetCard(MuiContext& ui, int index, const MuiRect& rect, bool rightColumn, bool* outActive);
    };

    CalledShotScreen gCalledShotScreen;

    MuiRect CalledShotScreen::freeArea(MuiContext& ui)
    {
        MuiRect safe = ui.safeRect().inset(ui.dp(8.0f));
        float gap = ui.dp(10.0f);
        float left = safe.x;
        float top = safe.y;
        float right = safe.right();

        MuiRect rect;
        for (HudElementId id : { HudElementId::Skills, HudElementId::Highlight, HudElementId::Sneak, HudElementId::Log, HudElementId::RadialSystem, HudElementId::RadialTactical }) {
            if (touchHudGetElementRect(id, &rect) && rect.w > 0.0f) {
                left = std::max(left, rect.right() + gap);
            }
        }

        for (HudElementId id : { HudElementId::Menu, HudElementId::QuickSave, HudElementId::StatusCapsule, HudElementId::Inventory, HudElementId::Map }) {
            if (touchHudGetElementRect(id, &rect) && rect.w > 0.0f) {
                top = std::max(top, rect.bottom() + gap);
            }
        }

        for (HudElementId id : { HudElementId::EndTurn, HudElementId::EndCombat, HudElementId::Status, HudElementId::Modes, HudElementId::HandLeft }) {
            if (touchHudGetElementRect(id, &rect) && rect.w > 0.0f) {
                right = std::min(right, rect.x - gap);
            }
        }

        if (right - left < ui.dp(420.0f)) {
            return safe;
        }

        return { left, top, right - left, safe.bottom() - top };
    }

    MuiRect CalledShotScreen::buildTargetCard(MuiContext& ui, int index, const MuiRect& rect, bool rightColumn, bool* outActive)
    {
        const CalledShotTarget& target = targets[index];
        const float dp = ui.pixelsPerDp;
        const std::string widgetId = "calledshot." + std::to_string(index);

        bool pressed = false;
        if (ui.touchable(widgetId, rect, &pressed)) {
            muiSkinPlayButtonSound(true);
            chosen = index;
        }

        bool focused = muiFocusIsFocused(widgetId);
        if (outActive != nullptr) {
            *outActive = pressed || focused;
        }

        // Industrial cold-rolled steel nameplate card.
        muiSkinDrawMetalPanel(rect, dp, false, false);
        if (pressed || focused) {
            muiFillRect(rect.inset(ui.dp(2.0f)), kSkinFocusGold.withAlpha(pressed ? 42 : 24));
            muiStrokeRoundRect(rect.inset(ui.dp(1.0f)), ui.dp(2.0f), ui.dp(1.4f), pressed ? kSkinAmber : kSkinFocusGold);
        }

        // Outer side: recessed 7-segment LED hit-chance readout + '%' unit.
        float pad = ui.dp(7.0f);
        float ledBoxW = std::clamp(rect.w * 0.34f, ui.dp(46.0f), ui.dp(68.0f));
        float ledBoxH = std::max(rect.h - pad * 2.0f, ui.dp(24.0f));
        MuiRect ledBox = rightColumn
            ? MuiRect { rect.right() - pad - ledBoxW, rect.y + pad, ledBoxW, ledBoxH }
            : MuiRect { rect.x + pad, rect.y + pad, ledBoxW, ledBoxH };

        bool lowChance = target.chance < 30;
        std::string chanceDigits = target.chance >= 0 ? std::to_string(target.chance) : "--";
        float pctW = ui.dp(11.0f);
        MuiRect digitsRect = { ledBox.x, ledBox.y, std::max(ledBox.w - pctW, ui.dp(24.0f)), ledBox.h };
        muiSkinDrawLedNumber(digitsRect, dp, chanceDigits, lowChance);

        MuiRect pctRect = { digitsRect.right(), ledBox.y, pctW, ledBox.h };
        muiFillRect(pctRect, kSkinCrtShadow);
        muiDrawTextAligned(U"%", pctRect, ui.dp(10.5f), lowChance ? kSkinLedRed : kSkinCrtGreen, MuiAlign::Center, MuiAlign::Center);

        // Inner side: body part title + critical tendency tag (1353..1358).
        MuiRect textArea = rightColumn
            ? MuiRect { rect.x + pad, rect.y + ui.dp(4.0f), std::max(ledBox.x - rect.x - pad * 1.8f, ui.dp(40.0f)), rect.h - ui.dp(8.0f) }
            : MuiRect { ledBox.right() + pad * 0.8f, rect.y + ui.dp(4.0f), std::max(rect.right() - ledBox.right() - pad * 1.8f, ui.dp(40.0f)), rect.h - ui.dp(8.0f) };

        float topH = textArea.h * 0.56f;
        MuiRect nameRect = { textArea.x, textArea.y, textArea.w, topH };
        MuiRect tagRect = { textArea.x, nameRect.bottom(), textArea.w, textArea.h - topH };

        MuiAlign align = rightColumn ? MuiAlign::Start : MuiAlign::End;
        std::u32string partName = target.name != nullptr ? muiDecodeGameText(target.name) : std::u32string();
        float nameSize = muiFitTextSize(partName, nameRect.w, ui.dp(14.5f), ui.dp(10.0f));
        MuiColor nameColor = (focused || pressed) ? kSkinAmber : muiRgb(0xEEF2DF);
        muiDrawTextAligned(partName, nameRect, nameSize, nameColor, align, MuiAlign::Center);

        std::u32string critTag = critTendencyTag(target.location);
        float tagSize = muiFitTextSize(critTag, tagRect.w, ui.dp(10.5f), ui.dp(8.0f));
        MuiColor tagColor = lowChance ? muiRgb(0xE0897D) : kSkinCrtGreenBright.withAlpha(220);
        muiDrawTextAligned(critTag, tagRect, tagSize, tagColor, align, MuiAlign::Center);

        if (focused) {
            muiSkinDrawFocusBrackets(rect, dp, ui.now);
        }

        return rect;
    }

    void CalledShotScreen::build(MuiContext& ui)
    {
        if (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Back)) {
            cancelled = true;
            return;
        }

        const float dp = ui.pixelsPerDp;
        MuiRect area = freeArea(ui);

        float width = std::min(area.w, ui.dp(620.0f));
        float height = std::min(area.h, ui.dp(344.0f));
        MuiRect panel = { area.centerX() - width * 0.5f, area.centerY() - height * 0.5f, width, height };

        if (ui.tappedOutside(panel)) {
            cancelled = true;
            return;
        }

        std::u32string targetName = critter != nullptr ? muiDecodeGameText(objectGetName(critter)) : std::u32string();
        muiSkinDrawMetalPanel(panel, dp, true, true, targetName);
        ui.region(panel);

        // Top-right red dome Cancel button ("calledshot.cancel").
        float closeSize = ui.dp(24.0f);
        MuiRect closeRect = { panel.right() - closeSize - ui.dp(10.0f), panel.y + ui.dp(5.0f), closeSize, closeSize };
        bool closePressed = false;
        if (ui.touchable("calledshot.cancel", closeRect, &closePressed)) {
            muiSkinPlayButtonSound(false);
            cancelled = true;
            return;
        }
        muiSkinDrawRedButton(closeRect, dp, U"X", ui.dp(10.5f), closePressed, false, muiFocusIsFocused("calledshot.cancel"));

        // Body layout: Left 4 industrial cards | Center CRT green wireframe | Right 4 industrial cards.
        float headerH = ui.dp(32.0f);
        MuiRect body = {
            panel.x + ui.dp(10.0f),
            panel.y + headerH + ui.dp(6.0f),
            panel.w - ui.dp(20.0f),
            panel.bottom() - panel.y - headerH - ui.dp(16.0f),
        };

        float colGap = ui.dp(10.0f);
        float crtWidth = std::clamp(body.w * 0.29f, ui.dp(120.0f), body.h * 185.0f / 235.0f);
        float columnWidth = (body.w - crtWidth - colGap * 2.0f) * 0.5f;

        MuiRect leftCol = { body.x, body.y, columnWidth, body.h };
        MuiRect crtPanel = { leftCol.right() + colGap, body.y, crtWidth, body.h };
        MuiRect rightCol = { crtPanel.right() + colGap, body.y, columnWidth, body.h };

        // Draw center recessed CRT panel with Pip-Boy green wireframe + critter art.
        muiSkinDrawCrtPanel(crtPanel, dp, true);
        MuiRect crtInner = crtPanel.inset(ui.dp(5.0f));
        float footerH = ui.dp(20.0f);
        MuiRect artBox = { crtInner.x, crtInner.y, crtInner.w, std::max(crtInner.h - footerH, ui.dp(40.0f)) };

        int artW = 0;
        int artH = 0;
        if (critter != nullptr) {
            const FrmId frmId(critter, ANIM_CALLED_SHOT_PIC, WeaponAnimation::None, ROTATION_NE);
            SDL_Texture* texture = muiArtTexture(frmId, 0, &artW, &artH);
            if (texture != nullptr && artW > 0 && artH > 0) {
                muiDrawTexture(texture, muiFitRect(artBox, static_cast<float>(artW), static_cast<float>(artH)), kSkinCrtGreen.withAlpha(160));
            }
        }
        drawPipboyWireframe(artBox, dp);

        // Build the 8 cards (4 left, 4 right) and track which location is focused/active.
        float rowGap = ui.dp(6.0f);
        float rowHeight = std::min((body.h - rowGap * 3.0f) / 4.0f, ui.dp(64.0f));
        float topY = body.y + (body.h - rowHeight * 4.0f - rowGap * 3.0f) * 0.5f;

        std::array<MuiRect, kCalledShotTargetCount> cardRects;
        int activeIndex = -1;
        for (int row = 0; row < 4; row++) {
            float y = topY + static_cast<float>(row) * (rowHeight + rowGap);
            bool activeLeft = false;
            bool activeRight = false;
            cardRects[row] = buildTargetCard(ui, row, { leftCol.x, y, leftCol.w, rowHeight }, false, &activeLeft);
            cardRects[row + 4] = buildTargetCard(ui, row + 4, { rightCol.x, y, rightCol.w, rowHeight }, true, &activeRight);
            if (activeLeft) {
                activeIndex = row;
            } else if (activeRight) {
                activeIndex = row + 4;
            }
        }

        if (activeIndex != -1) {
            lastActiveIndex = activeIndex;
        } else {
            activeIndex = std::clamp(lastActiveIndex, 0, kCalledShotTargetCount - 1);
        }

        // Draw target lock-on reticle on the anatomical node + leader line to active card.
        SDL_FPoint node = anatomicalAnchor(targets[activeIndex].location, artBox);
        bool onRight = activeIndex >= 4;
        SDL_FPoint edgeAnchor = {
            onRight ? cardRects[activeIndex].x : cardRects[activeIndex].right(),
            cardRects[activeIndex].centerY(),
        };
        muiDrawLine(node.x, node.y, edgeAnchor.x, edgeAnchor.y, std::max(1.2f, 1.3f * dp), kSkinFocusGold.withAlpha(185));

        float retR = ui.dp(10.0f);
        muiStrokeCircle(node.x, node.y, retR, std::max(1.5f, 1.6f * dp), kSkinFocusGold);
        muiFillCircle(node.x, node.y, ui.dp(2.5f), kSkinCrtGreenBright);
        muiDrawLine(node.x - retR - ui.dp(4.0f), node.y, node.x - retR * 0.45f, node.y, std::max(1.2f, 1.4f * dp), kSkinFocusGold);
        muiDrawLine(node.x + retR * 0.45f, node.y, node.x + retR + ui.dp(4.0f), node.y, std::max(1.2f, 1.4f * dp), kSkinFocusGold);
        muiDrawLine(node.x, node.y - retR - ui.dp(4.0f), node.x, node.y - retR * 0.45f, std::max(1.2f, 1.4f * dp), kSkinFocusGold);
        muiDrawLine(node.x, node.y + retR * 0.45f, node.x, node.y + retR + ui.dp(4.0f), std::max(1.2f, 1.4f * dp), kSkinFocusGold);

        // Bottom CRT AP Cost readout (1363).
        if (gDude != nullptr) {
            int apCost = weaponGetActionPointCost(gDude, hitMode, true);
            char apBuf[48];
            std::snprintf(apBuf, sizeof(apBuf), muiText(1363, "AP Cost: %d"), apCost);
            std::u32string apText = muiDecodeGameText(apBuf);
            MuiRect footer = { crtInner.x, crtInner.bottom() - footerH, crtInner.w, footerH };
            muiFillRect(footer, kSkinCrtShadow.withAlpha(180));
            muiDrawTextAligned(apText, footer, muiFitTextSize(apText, footer.w - ui.dp(6.0f), ui.dp(11.5f), ui.dp(8.5f)), kSkinCrtGreenBright, MuiAlign::Center, MuiAlign::Center);
        }
    }

} // namespace

int muiSelectCalledShot(Object* critter, int hitMode, HitLocation* location)
{
    CalledShotScreen& screen = gCalledShotScreen;
    screen.critter = critter;
    screen.hitMode = static_cast<HitMode>(hitMode);
    screen.chosen = -1;
    screen.cancelled = false;
    screen.lastActiveIndex = 0;
    calledShotGetTargets(critter, static_cast<HitMode>(hitMode), screen.targets);
    muiPush(&screen);

    while (screen.chosen == -1 && !screen.cancelled) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE) {
            screen.back();
        }

        devAutotestTick();

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            screen.cancelled = true;
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    muiRemove(&screen);

    if (screen.chosen == -1) {
        return -1;
    }

    *location = screen.targets[screen.chosen].location;
    return 0;
}

} // namespace fallout
