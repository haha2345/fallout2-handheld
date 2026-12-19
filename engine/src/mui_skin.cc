#include "mui_skin.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "game_sound.h"
#include "settings.h"

namespace fallout {

namespace {

    constexpr MuiThemePalette kClassicModernPalette = {
        muiRgb(0x060A07), // screenBg
        muiRgb(0x0B120D, 240), // crtBg
        muiRgb(0x040805), // crtShadow
        muiRgb(0x0B120D, 240), // panelBg
        muiRgb(0x3C6E45), // bezelOuter
        muiRgb(0x1E4026), // bezelInner
        muiRgb(0x12301A), // divider
        muiRgb(0x5CFF5C), // phosphorPrimary
        muiRgb(0xCFFFD0), // phosphorBright
        muiRgb(0x74A874), // phosphorDim
        muiRgb(0x000000, 0), // scanlineTint
        muiRgb(0x3F9A4C), // selectedFill
        muiRgb(0x041006), // selectedFg
        muiRgb(0xFFE040), // focusBracket
        muiRgb(0xFFE040, 32), // focusWash
        muiRgb(0xFF8E72), // dangerBorder
        muiRgb(0x1B100E), // dangerFill
        muiRgb(0x47211D), // dangerPressedFill
        muiRgb(0xFF8E72), // dangerFg
        muiRgb(0xFFB000), // warningAccent
        muiRgb(0xBDF5B5), // textPrimary
        muiRgb(0x74A874), // textMuted
        muiRgb(0x18291A), // ledOff
    };

    constexpr MuiThemePalette kIndustrialWastelandPalette = {
        muiRgb(0x060A07), // screenBg
        muiRgb(0x060E07), // crtBg
        muiRgb(0x020502), // crtShadow
        muiRgb(0x383A35), // panelBg
        muiRgb(0x6C7066), // bezelOuter
        muiRgb(0x161714), // bezelInner
        muiRgb(0x161714), // divider
        muiRgb(0x3CF800), // phosphorPrimary
        muiRgb(0x8AFF70), // phosphorBright
        muiRgb(0x246B1B), // phosphorDim
        muiRgb(0x000000, 42), // scanlineTint
        muiRgb(0x5B4C20), // selectedFill
        muiRgb(0xEFE000), // selectedFg
        muiRgb(0xFFE040), // focusBracket
        muiRgb(0xFFE040, 32), // focusWash
        muiRgb(0xFF3B2F), // dangerBorder
        muiRgb(0x3B1815), // dangerFill
        muiRgb(0x471814), // dangerPressedFill
        muiRgb(0xFFB4AC), // dangerFg
        muiRgb(0xEFE000), // warningAccent
        muiRgb(0xDCE3CE), // textPrimary
        muiRgb(0x74A874), // textMuted
        muiRgb(0x18291A), // ledOff
    };

    constexpr MuiThemePalette kPipBoyRetroGreenPalette = {
        muiRgb(0x020803), // screenBg
        muiRgb(0x030C04), // crtBg
        muiRgb(0x010402), // crtShadow
        muiRgb(0x051407, 250), // panelBg
        muiRgb(0x1E6B2E), // bezelOuter
        muiRgb(0x11401B), // bezelInner
        muiRgb(0x11401B), // divider
        muiRgb(0x28F05A), // phosphorPrimary
        muiRgb(0x9EFFB4), // phosphorBright
        muiRgb(0x1C6E31), // phosphorDim
        muiRgb(0x000000, 56), // scanlineTint
        muiRgb(0x28F05A), // selectedFill (inverted phosphor pill)
        muiRgb(0x020803), // selectedFg
        muiRgb(0xFFB642), // focusBracket (high-contrast CRT Amber)
        muiRgb(0xFFB642, 30), // focusWash
        muiRgb(0xFF5247), // dangerBorder (CRT Hazard Coral)
        muiRgb(0x280908), // dangerFill
        muiRgb(0x45110F), // dangerPressedFill
        muiRgb(0xFFB8B2), // dangerFg
        muiRgb(0xFFB642), // warningAccent
        muiRgb(0x9EFFB4), // textPrimary
        muiRgb(0x3B9E52), // textMuted
        muiRgb(0x0C2912), // ledOff
    };

    constexpr MuiColor kSteelMidLight = muiRgb(0x4A4D46);
    constexpr MuiColor kSteelMidDark = muiRgb(0x282A25);
    constexpr MuiColor kSteelRivetBody = muiRgb(0x5B6056);
    constexpr MuiColor kSteelRivetSpec = muiRgb(0x8D9286);
    constexpr MuiColor kBrassPlateBg = muiRgb(0x1C1E19);

    std::vector<SDL_FPoint> chamferedOctagon(const MuiRect& rect, float chamfer)
    {
        float x = rect.x;
        float y = rect.y;
        float r = rect.right();
        float b = rect.bottom();
        return {
            { x + chamfer, y },
            { r - chamfer, y },
            { r, y + chamfer },
            { r, b - chamfer },
            { r - chamfer, b },
            { x + chamfer, b },
            { x, b - chamfer },
            { x, y + chamfer },
        };
    }

    void drawRivet(float cx, float cy, float radius)
    {
        muiFillCircle(cx, cy, radius * 1.15f, kSkinSteelDark);
        muiFillCircle(cx, cy, radius, kSteelRivetBody);
        muiFillCircle(cx - radius * 0.25f, cy - radius * 0.25f, radius * 0.35f, kSteelRivetSpec);
        float slotOffset = radius * 0.65f;
        muiDrawLine(cx - slotOffset, cy - slotOffset * 0.65f, cx + slotOffset, cy + slotOffset * 0.65f, std::max(1.0f, radius * 0.32f), kSkinSteelDark);
    }

    void drawHazardStripes(const MuiRect& strip, float dpScale)
    {
        if (strip.w <= 0.0f || strip.h <= 0.0f) {
            return;
        }

        muiPushClip(strip);
        muiFillRect(strip, kSkinSteelDark);

        float stripeWidth = std::max(6.0f, 8.0f * dpScale);
        float step = stripeWidth * 2.0f;
        float skew = strip.h * 0.85f;
        for (float x = strip.x - skew - step; x < strip.right() + skew; x += step) {
            std::vector<SDL_FPoint> quad = {
                { x + skew, strip.y },
                { x + skew + stripeWidth, strip.y },
                { x + stripeWidth, strip.bottom() },
                { x, strip.bottom() },
            };
            muiFillConvex(quad, kSkinHazardYellow);
        }

        // Subtle vertical shading over the painted hazard band for wear.
        muiFillGradient(strip, muiRgb(0xFFFFFF, 22), muiRgb(0xFFFFFF, 10), muiRgb(0x000000, 50), muiRgb(0x000000, 50));
        muiPopClip();
    }

    void drawLedBead(float cx, float cy, float radius, bool lit, bool red)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        muiFillCircle(cx, cy, radius * 1.25f, pal.bezelInner);
        if (lit) {
            MuiColor glow = red ? pal.dangerBorder : pal.phosphorPrimary;
            MuiColor core = red ? pal.dangerFg : pal.phosphorBright;
            muiFillCircle(cx, cy, radius * 1.6f, glow.withAlpha(55));
            muiFillCircle(cx, cy, radius, glow);
            muiFillCircle(cx - radius * 0.28f, cy - radius * 0.28f, radius * 0.36f, core);
        } else {
            MuiColor dim = red ? muiRgb(0x3D1411) : pal.ledOff;
            muiFillCircle(cx, cy, radius, dim);
            muiFillCircle(cx - radius * 0.25f, cy - radius * 0.25f, radius * 0.22f, muiRgb(0xFFFFFF, 28));
        }
    }

    int sevenSegmentMask(char ch)
    {
        switch (ch) {
        case '0': return 0x3F;
        case '1': return 0x06;
        case '2': return 0x5B;
        case '3': return 0x4F;
        case '4': return 0x66;
        case '5': return 0x6D;
        case '6': return 0x7D;
        case '7': return 0x07;
        case '8': return 0x7F;
        case '9': return 0x6F;
        case '-': return 0x40;
        default: return 0x00;
        }
    }

    void drawSevenSegmentDigit(const MuiRect& cell, float thickness, int mask, MuiColor litColor, MuiColor offColor, bool drawGhost)
    {
        float x0 = cell.x + thickness * 0.6f;
        float x1 = cell.right() - thickness * 0.6f;
        float y0 = cell.y + thickness * 0.6f;
        float yMid = cell.centerY();
        float y1 = cell.bottom() - thickness * 0.6f;
        if (x1 <= x0 || y1 <= y0) {
            return;
        }

        float gap = thickness * 0.35f;
        struct Segment {
            float x1;
            float y1;
            float x2;
            float y2;
        };
        const Segment segs[7] = {
            { x0 + gap, y0, x1 - gap, y0 }, // A (top)
            { x1, y0 + gap, x1, yMid - gap }, // B (top-right)
            { x1, yMid + gap, x1, y1 - gap }, // C (bottom-right)
            { x0 + gap, y1, x1 - gap, y1 }, // D (bottom)
            { x0, yMid + gap, x0, y1 - gap }, // E (bottom-left)
            { x0, y0 + gap, x0, yMid - gap }, // F (top-left)
            { x0 + gap, yMid, x1 - gap, yMid }, // G (middle)
        };

        if (drawGhost) {
            for (int bit = 0; bit < 7; bit++) {
                if ((mask & (1 << bit)) == 0) {
                    const Segment& seg = segs[bit];
                    muiDrawLine(seg.x1, seg.y1, seg.x2, seg.y2, thickness, offColor);
                }
            }
        }

        MuiColor glowColor = litColor.withAlpha(65);
        for (int bit = 0; bit < 7; bit++) {
            if ((mask & (1 << bit)) != 0) {
                const Segment& seg = segs[bit];
                muiDrawLine(seg.x1, seg.y1, seg.x2, seg.y2, thickness * 1.75f, glowColor);
                muiDrawLine(seg.x1, seg.y1, seg.x2, seg.y2, thickness, litColor);
            }
        }
    }

} // namespace

HandheldTheme muiCurrentTheme()
{
    return static_cast<HandheldTheme>(std::clamp(settings.handheld.handheld_theme, 0, 2));
}

bool muiSkinIsRetroTheme()
{
    return muiCurrentTheme() != HandheldTheme::ClassicModern;
}

const MuiThemePalette& muiSkinPaletteFor(HandheldTheme theme)
{
    switch (theme) {
    case HandheldTheme::ClassicModern:
        return kClassicModernPalette;
    case HandheldTheme::PipBoyRetroGreen:
        return kPipBoyRetroGreenPalette;
    case HandheldTheme::IndustrialWasteland:
    default:
        return kIndustrialWastelandPalette;
    }
}

const MuiThemePalette& muiSkinPalette()
{
    return muiSkinPaletteFor(muiCurrentTheme());
}

void muiSkinDrawSurfacePanel(const MuiRect& rect, float dpScale, MuiSurfaceVariant variant, bool withHeader, const std::u32string& title)
{
    if (rect.w <= 1.0f || rect.h <= 1.0f) {
        return;
    }

    HandheldTheme themeMode = muiCurrentTheme();
    if (themeMode == HandheldTheme::ClassicModern) {
        const MuiTheme& theme = muiTheme();
        float s = std::max(dpScale, 0.5f);
        float radius = theme.radius * s;
        MuiColor bg = (variant == MuiSurfaceVariant::RecessedCrt) ? kClassicModernPalette.crtBg : theme.panel;
        muiFillRoundRect(rect, radius, bg);
        muiStrokeRoundRect(rect, radius, std::max(1.0f, theme.borderWidth * s), theme.panelBorder);
        if (withHeader && !title.empty()) {
            float headerH = std::min(24.0f * s, rect.h * 0.25f);
            MuiRect header = { rect.x + 10.0f * s, rect.y + 4.0f * s, rect.w - 20.0f * s, headerH };
            float fit = muiFitTextSize(title, header.w, std::clamp(13.0f * s, 9.0f * s, 15.0f * s), 8.5f * s);
            muiDrawTextAligned(title, header, fit, theme.accent, MuiAlign::Start, MuiAlign::Center);
        }
        return;
    }

    if (variant == MuiSurfaceVariant::RecessedCrt) {
        muiSkinDrawCrtPanel(rect, dpScale, true);
    } else {
        muiSkinDrawMetalPanel(rect, dpScale, variant == MuiSurfaceVariant::Window, withHeader, title);
    }
}

void muiSkinDrawMetalPanel(const MuiRect& rect, float dpScale, bool withRivets, bool withHazardHeader, const std::u32string& title)
{
    if (rect.w <= 1.0f || rect.h <= 1.0f) {
        return;
    }

    float s = std::max(dpScale, 0.5f);
    float chamfer = std::clamp(4.5f * s, 2.5f, std::min(rect.w, rect.h) * 0.22f);
    float bevel = std::clamp(1.6f * s, 1.0f, 3.5f);

    if (muiCurrentTheme() == HandheldTheme::PipBoyRetroGreen) {
        const MuiThemePalette& pal = kPipBoyRetroGreenPalette;
        std::vector<SDL_FPoint> outer = chamferedOctagon(rect, chamfer);
        muiFillConvex(outer, pal.panelBg);

        MuiRect innerFill = rect.inset(bevel);
        if (innerFill.w > 2.0f && innerFill.h > 2.0f) {
            muiFillGradient(innerFill, muiRgb(0x09210D, 165), muiRgb(0x051407, 90), muiRgb(0x020803, 175), muiRgb(0x041006, 120));
        }

        muiDrawPolyline(outer, bevel, pal.bezelOuter, true);

        MuiRect seamRect = rect.inset(bevel * 1.9f);
        if (seamRect.w > chamfer * 2.0f && seamRect.h > chamfer * 2.0f) {
            std::vector<SDL_FPoint> seam = chamferedOctagon(seamRect, std::max(chamfer - bevel, 1.5f));
            muiDrawPolyline(seam, std::max(1.0f, 1.0f * s), pal.bezelInner, true);
        }

        if (withHazardHeader && rect.h >= 24.0f * s && rect.w >= 40.0f * s) {
            float headerH = !title.empty() ? std::min(22.0f * s, rect.h * 0.35f) : std::min(8.0f * s, rect.h * 0.2f);
            float padX = chamfer + 2.0f * s;
            MuiRect header = { rect.x + padX, rect.y + bevel + 1.5f * s, rect.w - padX * 2.0f, headerH };
            if (header.w > 12.0f && header.h > 4.0f) {
                muiFillRect(header, muiRgb(0x0A240E, 230));
                muiDrawLine(header.x, header.bottom(), header.right(), header.bottom(), std::max(1.0f, 1.4f * s), pal.phosphorPrimary);
                if (!title.empty()) {
                    float textSize = std::clamp(headerH * 0.62f, 9.0f * s, 14.0f * s);
                    float maxPlateW = std::max(header.w - 16.0f * s, 20.0f);
                    float fitSize = muiFitTextSize(title, maxPlateW - 14.0f * s, textSize, 8.0f * s);
                    muiDrawTextAligned(title, header, fitSize, pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
                }
            }
        }
        return;
    }

    std::vector<SDL_FPoint> outer = chamferedOctagon(rect, chamfer);
    muiFillConvex(outer, kSkinSteelBg);

    // Subtle metallic sheen gradient inside the steel body.
    MuiRect innerFill = rect.inset(bevel);
    if (innerFill.w > 2.0f && innerFill.h > 2.0f) {
        muiFillGradient(innerFill, kSteelMidLight.withAlpha(90), kSkinSteelBg.withAlpha(40), kSteelMidDark.withAlpha(110), kSkinSteelBg.withAlpha(40));
    }

    // 3D chamfer bevels: light on top/left/top-left, dark on bottom/right/bottom-right.
    // Outer indices: 0(TL-x), 1(TR-x), 2(TR-y), 3(BR-y), 4(BR-x), 5(BL-x), 6(BL-y), 7(TL-y)
    muiDrawLine(outer[7].x, outer[7].y, outer[0].x, outer[0].y, bevel, kSkinSteelLight);
    muiDrawLine(outer[0].x, outer[0].y, outer[1].x, outer[1].y, bevel, kSkinSteelLight);
    muiDrawLine(outer[6].x, outer[6].y, outer[7].x, outer[7].y, bevel, kSkinSteelLight);

    muiDrawLine(outer[1].x, outer[1].y, outer[2].x, outer[2].y, bevel, kSteelMidLight);
    muiDrawLine(outer[5].x, outer[5].y, outer[6].x, outer[6].y, bevel, kSteelMidDark);

    muiDrawLine(outer[2].x, outer[2].y, outer[3].x, outer[3].y, bevel, kSkinSteelDark);
    muiDrawLine(outer[3].x, outer[3].y, outer[4].x, outer[4].y, bevel, kSkinSteelDark);
    muiDrawLine(outer[4].x, outer[4].y, outer[5].x, outer[5].y, bevel, kSkinSteelDark);

    // Inner recessed seam.
    MuiRect seamRect = rect.inset(bevel * 1.8f);
    if (seamRect.w > chamfer * 2.0f && seamRect.h > chamfer * 2.0f) {
        std::vector<SDL_FPoint> seam = chamferedOctagon(seamRect, std::max(chamfer - bevel, 1.5f));
        muiDrawPolyline(seam, std::max(1.0f, 1.0f * s), kSkinSteelDark.withAlpha(165), true);
    }

    if (withHazardHeader && rect.h >= 24.0f * s && rect.w >= 40.0f * s) {
        float headerH = !title.empty() ? std::min(22.0f * s, rect.h * 0.35f) : std::min(9.0f * s, rect.h * 0.2f);
        float padX = chamfer + 2.0f * s;
        MuiRect header = { rect.x + padX, rect.y + bevel + 1.5f * s, rect.w - padX * 2.0f, headerH };
        if (header.w > 12.0f && header.h > 4.0f) {
            drawHazardStripes(header, s);
            muiFillRect({ header.x, header.bottom(), header.w, std::max(1.0f, 1.2f * s) }, kSkinSteelDark);

            if (!title.empty()) {
                float textSize = std::clamp(headerH * 0.62f, 9.0f * s, 14.0f * s);
                float maxPlateW = std::max(header.w - 16.0f * s, 20.0f);
                float fitSize = muiFitTextSize(title, maxPlateW - 14.0f * s, textSize, 8.0f * s);
                float plateW = std::clamp(muiTextWidth(title, fitSize) + 16.0f * s, 32.0f * s, maxPlateW);
                MuiRect plate = { header.centerX() - plateW * 0.5f, header.y + 1.0f * s, plateW, header.h - 2.0f * s };
                muiFillRect(plate, kBrassPlateBg);
                muiStrokeRoundRect(plate, 1.5f * s, std::max(1.0f, 1.2f * s), kSkinBronze);
                muiDrawTextAligned(title, plate, fitSize, kSkinAmber, MuiAlign::Center, MuiAlign::Center);
            }
        }
    }

    if (withRivets && rect.w >= 26.0f * s && rect.h >= 26.0f * s) {
        float rivetRadius = std::clamp(2.2f * s, 1.5f, 3.6f);
        float offset = chamfer + rivetRadius + 1.5f * s;
        if (rect.w > offset * 2.6f && rect.h > offset * 2.6f) {
            drawRivet(rect.x + offset, rect.y + offset, rivetRadius);
            drawRivet(rect.right() - offset, rect.y + offset, rivetRadius);
            drawRivet(rect.x + offset, rect.bottom() - offset, rivetRadius);
            drawRivet(rect.right() - offset, rect.bottom() - offset, rivetRadius);
        }
    }
}

void muiSkinDrawCrtPanel(const MuiRect& rect, float dpScale, bool scanlines)
{
    if (rect.w <= 2.0f || rect.h <= 2.0f) {
        return;
    }

    const bool pipboy = (muiCurrentTheme() == HandheldTheme::PipBoyRetroGreen);
    const MuiThemePalette& pal = muiSkinPalette();
    float s = std::max(dpScale, 0.5f);
    float bevel = std::clamp(1.5f * s, 1.0f, 3.0f);
    float radius = std::clamp(2.5f * s, 1.5f, 4.0f);

    // Outer recessed bezel.
    muiFillRoundRect(rect, radius, pal.crtShadow);
    if (pipboy) {
        muiStrokeRoundRect(rect, radius, std::max(1.0f, 1.1f * s), pal.bezelOuter);
    } else {
        muiDrawLine(rect.x + radius, rect.bottom(), rect.right() - radius, rect.bottom(), bevel, kSkinSteelLight.withAlpha(135));
        muiDrawLine(rect.right(), rect.y + radius, rect.right(), rect.bottom() - radius, bevel, kSkinSteelLight.withAlpha(110));
    }

    MuiRect screen = rect.inset(bevel);
    if (screen.w <= 1.0f || screen.h <= 1.0f) {
        return;
    }

    // Phosphor dark green base + subtle center-top glow.
    muiFillRect(screen, pal.crtBg);
    if (pipboy) {
        muiFillGradient(screen, muiRgb(0x08210B, 145), muiRgb(0x051507, 110), muiRgb(0x010502, 160), muiRgb(0x030B04, 130));
    } else {
        muiFillGradient(screen, muiRgb(0x0D200E, 140), muiRgb(0x09160A, 110), muiRgb(0x030804, 150), muiRgb(0x050D06, 130));
    }

    // Deep inner shadow frame and subtle phosphor rim.
    float shadowEdge = std::clamp(2.5f * s, 1.5f, 4.0f);
    muiFillRect({ screen.x, screen.y, screen.w, shadowEdge }, pal.crtShadow.withAlpha(215));
    muiFillRect({ screen.x, screen.y, shadowEdge, screen.h }, pal.crtShadow.withAlpha(215));
    muiStrokeRoundRect(screen, std::max(radius - 0.5f, 1.0f), std::max(1.0f, 1.0f * s), pipboy ? pal.bezelInner : muiRgb(0x1C4B20, 145));

    if (scanlines && screen.h >= 8.0f && pal.scanlineTint.a > 0) {
        muiPushClip(screen);
        float step = std::max(3.0f, std::round(3.0f * s));
        float lineH = std::max(1.0f, std::round(1.0f * s));
        muiDrawScanlines(screen, step, lineH, pal.scanlineTint);
        muiPopClip();
    }
}

void muiSkinDrawRedButton(const MuiRect& rect, float dpScale, const std::u32string& label, float textSize, bool pressed, bool primaryBig, bool focused)
{
    if (rect.w <= 1.0f || rect.h <= 1.0f) {
        return;
    }

    const bool pipboy = (muiCurrentTheme() == HandheldTheme::PipBoyRetroGreen);
    const MuiThemePalette& pal = muiSkinPalette();
    float s = std::max(dpScale, 0.5f);
    float sink = pressed ? 1.0f * s : 0.0f;

    if (pipboy) {
        // In Pip-Boy CRT mode, primary action keys use high-contrast P1 phosphor
        // so red/coral remains strictly reserved for destructive Danger controls.
        if (primaryBig) {
            muiFillRoundRect(rect, 3.0f * s, pal.crtShadow);
            MuiRect cap = {
                rect.x + 1.5f * s,
                rect.y + 1.5f * s + sink,
                std::max(rect.w - 3.0f * s, 1.0f),
                std::max(rect.h - 3.0f * s - sink * 0.5f, 1.0f),
            };
            MuiColor topCol = pressed ? muiRgb(0x168A34) : pal.phosphorPrimary;
            MuiColor botCol = pressed ? muiRgb(0x0D5921) : muiRgb(0x18B844);
            muiFillGradient(cap, topCol, topCol, botCol, botCol);
            muiStrokeRoundRect(cap, 2.0f * s, std::max(1.0f, 1.2f * s), pal.phosphorBright);
            if (!label.empty()) {
                float fit = muiFitTextSize(label, std::max(cap.w - 10.0f * s, 8.0f), textSize > 0.0f ? textSize : 14.0f * s, 9.0f * s);
                muiDrawTextAligned(label, cap, fit, pal.selectedFg, MuiAlign::Center, MuiAlign::Center);
            }
        } else if (rect.w > rect.h * 1.45f && !label.empty()) {
            MuiRect body = { rect.x, rect.y + sink, rect.w, std::max(rect.h - sink * 0.5f, 1.0f) };
            muiSkinDrawMetalPanel(body, s, false, false);
            float domeR = std::clamp(body.h * 0.25f, 3.5f * s, 7.5f * s);
            float domeX = body.x + domeR + 6.0f * s;
            float domeY = body.centerY();
            drawLedBead(domeX, domeY, domeR, true, false);
            MuiRect textRect = { domeX + domeR + 4.0f * s, body.y, std::max(body.right() - (domeX + domeR + 8.0f * s), 8.0f), body.h };
            float fit = muiFitTextSize(label, textRect.w, textSize > 0.0f ? textSize : 13.0f * s, 8.5f * s);
            muiDrawTextAligned(label, textRect, fit, pressed ? pal.warningAccent : pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
        } else {
            float radius = std::min(rect.w, rect.h) * 0.5f;
            float cx = rect.centerX();
            float cy = rect.centerY() + sink;
            muiFillCircle(cx, cy, radius, pal.crtShadow);
            muiFillCircle(cx, cy, std::max(radius - 1.5f * s, 1.0f), pal.bezelOuter);
            float domeR = std::max(radius - 3.0f * s, 2.0f);
            muiFillCircle(cx, cy, domeR, pressed ? muiRgb(0x168A34) : pal.phosphorPrimary);
            if (!label.empty()) {
                float fit = muiFitTextSize(label, domeR * 1.7f, textSize > 0.0f ? textSize : 11.0f * s, 8.0f * s);
                muiDrawTextAligned(label, { rect.x, rect.y + sink, rect.w, rect.h }, fit, pal.selectedFg, MuiAlign::Center, MuiAlign::Center);
            }
        }
        if (focused) {
            muiSkinDrawFocusBrackets(rect, s, SDL_GetTicks());
        }
        return;
    }

    if (primaryBig) {
        // BIGREDUP/DN: chunky industrial red rectangular push-button.
        muiFillRoundRect(rect, 3.0f * s, kSkinSteelDark);
        MuiRect cap = {
            rect.x + 1.5f * s,
            rect.y + 1.5f * s + sink,
            std::max(rect.w - 3.0f * s, 1.0f),
            std::max(rect.h - 3.0f * s - sink * 0.5f, 1.0f),
        };
        MuiColor topCol = pressed ? muiRgb(0x9A2018) : muiRgb(0xDB382C);
        MuiColor botCol = pressed ? muiRgb(0x69130D) : muiRgb(0x961D15);
        muiFillGradient(cap, topCol, topCol, botCol, botCol);

        float bevel = std::max(1.2f, 1.4f * s);
        muiDrawLine(cap.x, cap.y, cap.right(), cap.y, bevel, pressed ? muiRgb(0x52100A) : muiRgb(0xFF7B6B));
        muiDrawLine(cap.x, cap.y, cap.x, cap.bottom(), bevel, pressed ? muiRgb(0x52100A) : muiRgb(0xFF6757));
        muiDrawLine(cap.x, cap.bottom(), cap.right(), cap.bottom(), bevel, muiRgb(0x4A0D09));
        muiDrawLine(cap.right(), cap.y, cap.right(), cap.bottom(), bevel, muiRgb(0x4A0D09));

        if (!label.empty()) {
            float fit = muiFitTextSize(label, std::max(cap.w - 10.0f * s, 8.0f), textSize > 0.0f ? textSize : 14.0f * s, 9.0f * s);
            MuiColor textColor = pressed ? muiRgb(0xFFE0C8) : muiRgb(0xFFF6E8);
            muiDrawTextShadowed(label, cap.x + std::max((cap.w - muiTextWidth(label, fit)) * 0.5f, 2.0f), cap.centerY() - muiLineHeight(fit) * 0.5f, fit, textColor, muiRgb(0x280604, 220));
        }
    } else if (rect.w > rect.h * 1.45f && !label.empty()) {
        // Steel button plate with a classic LILREDUP/DN red dome bead on the left.
        MuiRect body = { rect.x, rect.y + sink, rect.w, std::max(rect.h - sink * 0.5f, 1.0f) };
        muiSkinDrawMetalPanel(body, s, false, false);
        float domeR = std::clamp(body.h * 0.25f, 3.5f * s, 7.5f * s);
        float domeX = body.x + domeR + 6.0f * s;
        float domeY = body.centerY();
        drawLedBead(domeX, domeY, domeR, true, true);

        MuiRect textRect = { domeX + domeR + 4.0f * s, body.y, std::max(body.right() - (domeX + domeR + 8.0f * s), 8.0f), body.h };
        float fit = muiFitTextSize(label, textRect.w, textSize > 0.0f ? textSize : 13.0f * s, 8.5f * s);
        MuiColor textColor = pressed ? kSkinAmber : muiRgb(0xE8ECD8);
        muiDrawTextAligned(label, textRect, fit, textColor, MuiAlign::Center, MuiAlign::Center);
    } else {
        // Pure round LILREDUP/DN dome button.
        float radius = std::min(rect.w, rect.h) * 0.5f;
        float cx = rect.centerX();
        float cy = rect.centerY() + sink;
        muiFillCircle(cx, cy, radius, kSkinSteelDark);
        muiFillCircle(cx, cy, std::max(radius - 1.5f * s, 1.0f), kSkinSteelLight);
        float domeR = std::max(radius - 3.0f * s, 2.0f);
        MuiColor domeColor = pressed ? muiRgb(0xB8241C) : kSkinLedRed;
        muiFillCircle(cx, cy, domeR, domeColor);
        if (!pressed) {
            // Subtle upper-left specular glint kept clear of centered -/+ glyphs.
            muiFillCircle(cx - domeR * 0.36f, cy - domeR * 0.36f, domeR * 0.18f, muiRgb(0xFFB8B0, 128));
        }

        if (!label.empty()) {
            float fit = muiFitTextSize(label, domeR * 1.7f, textSize > 0.0f ? textSize : 11.0f * s, 8.0f * s);
            MuiRect glyphRect = { rect.x, rect.y + sink, rect.w, rect.h };
            muiDrawTextAligned(label, { glyphRect.x + s * 0.6f, glyphRect.y + s * 0.8f, glyphRect.w, glyphRect.h }, fit, muiRgb(0x3A0906, 190), MuiAlign::Center, MuiAlign::Center);
            muiDrawTextAligned(label, glyphRect, fit, muiRgb(0xFFF6EC), MuiAlign::Center, MuiAlign::Center);
        }
    }

    if (focused) {
        muiSkinDrawFocusBrackets(rect, s, SDL_GetTicks());
    }
}

void muiSkinDrawIndustrialButton(const MuiRect& rect, float dpScale, const std::u32string& label, float textSize, MuiButtonStyle style, bool pressed, bool focused)
{
    if (rect.w <= 1.0f || rect.h <= 1.0f) {
        return;
    }

    const bool pipboy = (muiCurrentTheme() == HandheldTheme::PipBoyRetroGreen);
    const MuiThemePalette& pal = muiSkinPalette();
    float s = std::max(dpScale, 0.5f);
    float sink = pressed ? 1.0f * s : 0.0f;
    MuiRect box = { rect.x, rect.y + sink, rect.w, std::max(rect.h - sink * 0.5f, 1.0f) };

    MuiColor topFill = pressed ? kSteelMidDark : muiRgb(0x454941);
    MuiColor botFill = pressed ? kSkinSteelDark : muiRgb(0x2D302A);
    MuiColor hiBevel = pressed ? kSkinSteelDark : kSkinSteelLight;
    MuiColor loBevel = pressed ? kSteelMidLight : kSkinSteelDark;
    MuiColor textColor = muiRgb(0xDCE3CE);
    bool ledLit = pressed;
    bool ledRed = false;

    if (pipboy) {
        topFill = pressed ? muiRgb(0x103818) : muiRgb(0x08220D);
        botFill = pressed ? muiRgb(0x071C0B) : muiRgb(0x041207);
        hiBevel = pressed ? pal.phosphorPrimary : pal.bezelOuter;
        loBevel = pal.bezelInner;
        textColor = pal.phosphorBright;
        switch (style) {
        case MuiButtonStyle::Primary:
            // Inverted P1 phosphor pill (>11:1 contrast).
            topFill = pressed ? muiRgb(0x18AD3D) : pal.selectedFill;
            botFill = pressed ? muiRgb(0x127D2C) : muiRgb(0x1CC949);
            hiBevel = pal.phosphorBright;
            loBevel = pal.bezelOuter;
            textColor = pal.selectedFg;
            ledLit = true;
            ledRed = false;
            break;
        case MuiButtonStyle::AccentBorder:
            topFill = pressed ? muiRgb(0x13421D) : muiRgb(0x0C2E14);
            botFill = pressed ? muiRgb(0x09240E) : muiRgb(0x06190A);
            hiBevel = pal.phosphorPrimary;
            loBevel = pal.bezelOuter;
            textColor = pal.phosphorBright;
            ledLit = true;
            ledRed = false;
            break;
        case MuiButtonStyle::Danger:
            topFill = pressed ? pal.dangerPressedFill : pal.dangerFill;
            botFill = pressed ? muiRgb(0x240706) : muiRgb(0x170404);
            hiBevel = pal.dangerBorder;
            loBevel = muiRgb(0x661915);
            textColor = pal.dangerFg;
            ledLit = true;
            ledRed = true;
            break;
        case MuiButtonStyle::Normal:
        default:
            break;
        }
    } else {
        switch (style) {
        case MuiButtonStyle::Primary:
            topFill = pressed ? muiRgb(0x4A3D17) : muiRgb(0x5B4C20);
            botFill = pressed ? muiRgb(0x2D240B) : muiRgb(0x3B3011);
            hiBevel = pressed ? muiRgb(0x241D09) : kSkinBronze;
            loBevel = kSkinSteelDark;
            textColor = kSkinAmber;
            ledLit = true;
            ledRed = true;
            break;
        case MuiButtonStyle::AccentBorder:
            topFill = pressed ? muiRgb(0x163218) : muiRgb(0x253B24);
            botFill = pressed ? muiRgb(0x0B1B0C) : muiRgb(0x162616);
            hiBevel = kSkinCrtGreen;
            loBevel = kSkinCrtGreenDim;
            textColor = kSkinCrtGreenBright;
            ledLit = true;
            ledRed = false;
            break;
        case MuiButtonStyle::Danger:
            topFill = pressed ? muiRgb(0x471814) : muiRgb(0x3B1815);
            botFill = pressed ? muiRgb(0x290B09) : muiRgb(0x240D0B);
            hiBevel = kSkinDangerRed;
            loBevel = muiRgb(0x4A110D);
            textColor = muiRgb(0xFFB4AC);
            ledLit = true;
            ledRed = true;
            break;
        case MuiButtonStyle::Normal:
        default:
            break;
        }
    }

    float chamfer = std::clamp(3.0f * s, 1.5f, std::min(box.w, box.h) * 0.18f);
    std::vector<SDL_FPoint> poly = chamferedOctagon(box, chamfer);
    muiFillConvex(poly, topFill);
    MuiRect grad = box.inset(1.5f * s);
    if (grad.w > 2.0f && grad.h > 2.0f) {
        muiFillGradient(grad, topFill, topFill, botFill, botFill);
    }

    float bevel = std::clamp(1.4f * s, 1.0f, 2.5f);
    if (pipboy) {
        muiDrawPolyline(poly, bevel, hiBevel, true);
    } else {
        muiDrawLine(poly[7].x, poly[7].y, poly[0].x, poly[0].y, bevel, hiBevel);
        muiDrawLine(poly[0].x, poly[0].y, poly[1].x, poly[1].y, bevel, hiBevel);
        muiDrawLine(poly[6].x, poly[6].y, poly[7].x, poly[7].y, bevel, hiBevel);
        muiDrawLine(poly[2].x, poly[2].y, poly[3].x, poly[3].y, bevel, loBevel);
        muiDrawLine(poly[3].x, poly[3].y, poly[4].x, poly[4].y, bevel, loBevel);
        muiDrawLine(poly[4].x, poly[4].y, poly[5].x, poly[5].y, bevel, loBevel);
    }

    if (!label.empty()) {
        float ledSpace = 0.0f;
        if (box.w > box.h * 1.8f && box.w >= 72.0f * s) {
            float ledR = std::clamp(box.h * 0.11f, 2.2f * s, 4.0f * s);
            drawLedBead(box.x + 8.0f * s + ledR, box.centerY(), ledR, ledLit, ledRed);
            ledSpace = ledR * 2.0f + 8.0f * s;
        }
        MuiRect textRect = { box.x + ledSpace + 4.0f * s, box.y, std::max(box.w - ledSpace - 8.0f * s, 8.0f), box.h };
        float fit = muiFitTextSize(label, textRect.w, textSize > 0.0f ? textSize : 14.0f * s, 8.5f * s);
        muiDrawTextAligned(label, textRect, fit, textColor, MuiAlign::Center, MuiAlign::Center);
    }

    if (focused) {
        muiSkinDrawFocusBrackets(rect, s, SDL_GetTicks());
    }
}

void muiSkinDrawToggleSwitch(const MuiRect& rect, float dpScale, bool on, bool pressed)
{
    if (rect.w <= 2.0f || rect.h <= 2.0f) {
        return;
    }

    const bool pipboy = (muiCurrentTheme() == HandheldTheme::PipBoyRetroGreen);
    const MuiThemePalette& pal = muiSkinPalette();
    float s = std::max(dpScale, 0.5f);
    float radius = std::clamp(3.0f * s, 1.5f, rect.h * 0.35f);

    if (pipboy) {
        muiFillRoundRect(rect, radius, pal.crtBg);
        muiStrokeRoundRect(rect, radius, std::max(1.0f, 1.2f * s), on ? pal.phosphorPrimary : pal.bezelOuter);

        MuiRect track = rect.inset(2.5f * s);
        if (track.w <= 4.0f || track.h <= 4.0f) {
            return;
        }
        muiFillRoundRect(track, std::max(radius - 1.5f * s, 1.0f), pal.crtShadow);

        float ledR = std::clamp(track.h * 0.18f, 2.0f * s, 4.0f * s);
        drawLedBead(on ? track.x + track.w * 0.22f : track.right() - track.w * 0.22f, track.centerY(), ledR, on, false);

        float leverW = std::max(track.w * 0.46f, track.h * 0.8f);
        float leverX = on ? track.right() - leverW : track.x;
        MuiRect lever = { leverX, track.y + (pressed ? 0.5f * s : 0.0f), leverW, track.h };
        MuiColor leverFill = on ? (pressed ? muiRgb(0x19B842) : pal.phosphorPrimary) : (pressed ? muiRgb(0x143D1D) : muiRgb(0x0E2B14));
        MuiColor leverRim = on ? pal.phosphorBright : pal.phosphorDim;
        MuiColor ridgeCol = on ? pal.selectedFg : pal.crtShadow;
        muiFillRoundRect(lever, std::max(radius - 1.5f * s, 1.0f), leverFill);
        muiStrokeRoundRect(lever, std::max(radius - 1.5f * s, 1.0f), std::max(1.0f, 1.0f * s), leverRim);

        float ridgeX = lever.centerX();
        float ridgeSpan = lever.h * 0.28f;
        for (int offset = -1; offset <= 1; offset++) {
            float rx = ridgeX + offset * std::max(2.0f, 2.5f * s);
            muiDrawLine(rx, lever.centerY() - ridgeSpan, rx, lever.centerY() + ridgeSpan, std::max(1.0f, 1.0f * s), ridgeCol);
        }
        return;
    }

    // Recessed steel housing.
    muiFillRoundRect(rect, radius, kSkinSteelDark);
    muiStrokeRoundRect(rect, radius, std::max(1.0f, 1.2f * s), kSkinSteelLight);

    MuiRect track = rect.inset(2.5f * s);
    if (track.w <= 4.0f || track.h <= 4.0f) {
        return;
    }

    muiFillRoundRect(track, std::max(radius - 1.5f * s, 1.0f), kSkinCrtShadow);

    // Status LED on the active side.
    float ledR = std::clamp(track.h * 0.18f, 2.0f * s, 4.0f * s);
    drawLedBead(on ? track.x + track.w * 0.22f : track.right() - track.w * 0.22f, track.centerY(), ledR, on, !on);

    // Mechanical metal toggle block.
    float leverW = std::max(track.w * 0.46f, track.h * 0.8f);
    float leverX = on ? track.right() - leverW : track.x;
    MuiRect lever = { leverX, track.y + (pressed ? 0.5f * s : 0.0f), leverW, track.h };
    muiFillRoundRect(lever, std::max(radius - 1.5f * s, 1.0f), pressed ? kSteelMidDark : kSkinSteelBg);
    muiStrokeRoundRect(lever, std::max(radius - 1.5f * s, 1.0f), std::max(1.0f, 1.0f * s), on ? kSkinBronze : kSkinSteelLight);

    // Grip ridges on the metallic lever.
    float ridgeX = lever.centerX();
    float ridgeSpan = lever.h * 0.28f;
    for (int offset = -1; offset <= 1; offset++) {
        float rx = ridgeX + offset * std::max(2.0f, 2.5f * s);
        muiDrawLine(rx, lever.centerY() - ridgeSpan, rx, lever.centerY() + ridgeSpan, std::max(1.0f, 1.0f * s), kSkinSteelDark);
    }
}

void muiSkinDrawLedNumber(const MuiRect& rect, float dpScale, const std::string& text, bool red)
{
    if (rect.w <= 2.0f || rect.h <= 2.0f) {
        return;
    }

    const MuiThemePalette& pal = muiSkinPalette();
    float s = std::max(dpScale, 0.5f);
    muiFillRect(rect, pal.crtShadow);
    muiStrokeRoundRect(rect, 1.5f * s, std::max(1.0f, 1.0f * s), pal.bezelInner);

    if (text.empty()) {
        return;
    }

    MuiRect inner = rect.inset(std::clamp(2.5f * s, 1.5f, rect.w * 0.15f), std::clamp(2.0f * s, 1.0f, rect.h * 0.18f));
    if (inner.w <= 2.0f || inner.h <= 2.0f) {
        return;
    }

    MuiColor litColor = red ? pal.dangerBorder : pal.phosphorPrimary;
    MuiColor offColor = red ? muiRgb(0x2D110F) : pal.ledOff;

    float digitH = inner.h;
    float digitW = std::min(digitH * 0.56f, inner.w / std::max(static_cast<float>(text.size()), 1.0f) * 0.78f);
    float charGap = std::max(1.5f, digitW * 0.24f);
    float thickness = std::clamp(digitH * 0.11f, 1.2f, 3.2f * s);

    float totalW = 0.0f;
    for (size_t i = 0; i < text.size(); i++) {
        if (i > 0) {
            totalW += charGap;
        }
        char ch = text[i];
        totalW += (ch == '.' || ch == ':') ? digitW * 0.35f : digitW;
    }

    float cursorX = inner.x + std::max((inner.w - totalW) * 0.5f, 0.0f);
    for (size_t i = 0; i < text.size(); i++) {
        char ch = text[i];
        float w = (ch == '.' || ch == ':') ? digitW * 0.35f : digitW;
        MuiRect cell = { cursorX, inner.y, w, digitH };

        if (ch >= '0' && ch <= '9') {
            drawSevenSegmentDigit(cell, thickness, sevenSegmentMask(ch), litColor, offColor, true);
        } else if (ch == '-') {
            drawSevenSegmentDigit(cell, thickness, 0x40, litColor, offColor, false);
        } else if (ch == '+') {
            drawSevenSegmentDigit(cell, thickness, 0x40, litColor, offColor, false);
            muiDrawLine(cell.centerX(), cell.y + cell.h * 0.22f, cell.centerX(), cell.bottom() - cell.h * 0.22f, thickness, litColor);
        } else if (ch == '/') {
            muiDrawLine(cell.x + w * 0.15f, cell.bottom() - thickness, cell.right() - w * 0.15f, cell.y + thickness, thickness, litColor);
        } else if (ch == ':') {
            muiFillCircle(cell.centerX(), cell.y + cell.h * 0.33f, thickness * 0.65f, litColor);
            muiFillCircle(cell.centerX(), cell.y + cell.h * 0.67f, thickness * 0.65f, litColor);
        } else if (ch == '.') {
            muiFillCircle(cell.centerX(), cell.bottom() - thickness, thickness * 0.65f, litColor);
        }

        cursorX += w + charGap;
    }
}

void muiSkinDrawFocusBrackets(const MuiRect& rect, float dpScale, unsigned int nowMs)
{
    if (rect.w <= 1.0f || rect.h <= 1.0f) {
        return;
    }

    const MuiThemePalette& pal = muiSkinPalette();
    float s = std::max(dpScale, 0.5f);
    float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(nowMs) * 0.0055f);

    Uint8 bgAlpha = static_cast<Uint8>(24 + pulse * 20);
    muiFillRect(rect, pal.focusBracket.withAlpha(bgAlpha));

    float expand = (0.5f + pulse * 1.2f) * s;
    MuiRect box = rect.inset(-expand);
    float arm = std::clamp(std::min(box.w, box.h) * 0.26f, 5.0f * s, 14.0f * s);
    float thickness = std::clamp(2.2f * s, 1.5f, 4.0f);
    MuiColor bracketColor = pal.focusBracket.withAlpha(static_cast<Uint8>(215 + pulse * 40));

    // Top-Left
    muiDrawLine(box.x, box.y + arm, box.x, box.y, thickness, bracketColor);
    muiDrawLine(box.x, box.y, box.x + arm, box.y, thickness, bracketColor);
    // Top-Right
    muiDrawLine(box.right() - arm, box.y, box.right(), box.y, thickness, bracketColor);
    muiDrawLine(box.right(), box.y, box.right(), box.y + arm, thickness, bracketColor);
    // Bottom-Right
    muiDrawLine(box.right(), box.bottom() - arm, box.right(), box.bottom(), thickness, bracketColor);
    muiDrawLine(box.right(), box.bottom(), box.right() - arm, box.bottom(), thickness, bracketColor);
    // Bottom-Left
    muiDrawLine(box.x + arm, box.bottom(), box.x, box.bottom(), thickness, bracketColor);
    muiDrawLine(box.x, box.bottom(), box.x, box.bottom() - arm, thickness, bracketColor);
}

void muiSkinPlayButtonSound(bool bigRed)
{
    if (bigRed) {
        _gsound_red_butt_press(-1, 0);
    } else {
        _gsound_med_butt_press(-1, 0);
    }
}

} // namespace fallout
