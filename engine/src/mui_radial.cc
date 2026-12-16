#include "mui_radial.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <SDL.h>

#include "mui_draw.h"
#include "mui_skin.h"

namespace fallout {

namespace {

    constexpr float kPi = 3.14159265f;
    constexpr float kTwoPi = 6.28318530f;
    constexpr int kMaxUnpagedRadialItems = 10;
    constexpr int kRadialPageCapacity = 9;
    constexpr int kRadialNextPageItemId = -999999;

    struct RadialState {
        bool open = false;
        std::u32string title;
        float reqCenterX = 0.0f;
        float reqCenterY = 0.0f;
        std::vector<MuiRadialItem> allItems;
        std::vector<MuiRadialItem> items;
        int page = 0;
        std::function<void(int)> onSelect;

        int selectedIndex = -1;
        bool stickActive = false;
        bool holdFlickActive = false;
        unsigned int openTime = 0;

        bool wasPointerDown = false;
        bool pointerStartInside = false;
        bool pointerMovedOnWheel = false;
    };

    RadialState gRadial;

    void rebuildRadialPage()
    {
        gRadial.items.clear();
        gRadial.selectedIndex = -1;

        int total = static_cast<int>(gRadial.allItems.size());
        if (total <= kMaxUnpagedRadialItems) {
            gRadial.items = gRadial.allItems;
            gRadial.page = 0;
            return;
        }

        int pageCount = (total + kRadialPageCapacity - 1) / kRadialPageCapacity;
        if (gRadial.page < 0 || gRadial.page >= pageCount) {
            gRadial.page = 0;
        }

        int start = gRadial.page * kRadialPageCapacity;
        int end = std::min(total, start + kRadialPageCapacity);
        for (int i = start; i < end; i++) {
            gRadial.items.push_back(gRadial.allItems[static_cast<size_t>(i)]);
        }

        std::u32string pageDetail = muiDecodeUtf8((std::to_string(gRadial.page + 1) + "/" + std::to_string(pageCount)).c_str());
        gRadial.items.push_back({ kRadialNextPageItemId, MuiIcon::Play, muiDecodeGameText(muiText(1615, "More")), pageDetail, true, false });
    }

    int angleToSector(float dx, float dy, int count)
    {
        if (count <= 0) {
            return -1;
        }
        if (count == 1) {
            return 0;
        }

        float angle = std::atan2(dy, dx);
        float sectorSpan = kTwoPi / static_cast<float>(count);
        // Sector 0 is at -pi/2 (12 o'clock), going clockwise.
        float rel = angle - (-kPi * 0.5f) + sectorSpan * 0.5f;
        while (rel < 0.0f) {
            rel += kTwoPi;
        }
        while (rel >= kTwoPi) {
            rel -= kTwoPi;
        }
        return std::clamp(static_cast<int>(rel / sectorSpan), 0, count - 1);
    }

    void drawWedgeHighlight(float cx, float cy, float innerR, float outerR, float startAngle, float endAngle, MuiColor fillColor, MuiColor arcColor, float arcThickness)
    {
        constexpr int kSteps = 12;
        std::vector<SDL_FPoint> outerPts;
        std::vector<SDL_FPoint> innerPts;
        outerPts.reserve(kSteps + 1);
        innerPts.reserve(kSteps + 1);

        for (int i = 0; i <= kSteps; i++) {
            float t = static_cast<float>(i) / static_cast<float>(kSteps);
            float a = startAngle + (endAngle - startAngle) * t;
            float ca = std::cos(a);
            float sa = std::sin(a);
            outerPts.push_back({ cx + ca * outerR, cy + sa * outerR });
            innerPts.push_back({ cx + ca * innerR, cy + sa * innerR });
        }

        // Convex approximation per sub-quad along the wedge.
        for (int i = 0; i < kSteps; i++) {
            std::vector<SDL_FPoint> quad = {
                innerPts[i],
                outerPts[i],
                outerPts[i + 1],
                innerPts[i + 1],
            };
            muiFillConvex(quad, fillColor);
        }

        muiDrawPolyline(outerPts, arcThickness, arcColor, false);
    }

    void triggerItem(int index)
    {
        if (index < 0 || index >= static_cast<int>(gRadial.items.size())) {
            return;
        }
        if (!gRadial.items[index].enabled) {
            return;
        }

        int itemId = gRadial.items[index].id;
        if (itemId == kRadialNextPageItemId) {
            int total = static_cast<int>(gRadial.allItems.size());
            int pageCount = std::max(1, (total + kRadialPageCapacity - 1) / kRadialPageCapacity);
            gRadial.page = (gRadial.page + 1) % pageCount;
            rebuildRadialPage();
            gRadial.openTime = SDL_GetTicks();
            muiSkinPlayButtonSound(false);
            return;
        }
        auto callback = std::move(gRadial.onSelect);
        muiRadialClose();
        muiSkinPlayButtonSound(false);
        if (callback) {
            callback(itemId);
        }
    }

} // namespace

void muiRadialOpen(const std::string& title, float centerX, float centerY, const std::vector<MuiRadialItem>& items, std::function<void(int itemId)> onSelect)
{
    if (items.empty()) {
        muiRadialClose();
        return;
    }

    gRadial = RadialState();
    gRadial.open = true;
    gRadial.title = muiDecodeGameText(title.c_str());
    gRadial.reqCenterX = centerX;
    gRadial.reqCenterY = centerY;
    gRadial.allItems = items;
    gRadial.page = 0;
    rebuildRadialPage();
    gRadial.onSelect = std::move(onSelect);
    gRadial.openTime = SDL_GetTicks();
    muiSkinPlayButtonSound(false);
}

void muiRadialClose()
{
    gRadial = RadialState();
}

bool muiRadialIsOpen()
{
    return gRadial.open;
}

void muiRadialSetStick(float axisX, float axisY)
{
    if (!gRadial.open || gRadial.items.empty()) {
        return;
    }

    float mag = std::hypot(axisX, axisY);
    if (mag >= 0.35f) {
        gRadial.selectedIndex = angleToSector(axisX, axisY, static_cast<int>(gRadial.items.size()));
        gRadial.stickActive = true;
    } else if (mag < 0.20f && gRadial.stickActive) {
        gRadial.selectedIndex = -1;
        gRadial.stickActive = false;
    }
}

void muiRadialSetHoldFlickActive(bool active)
{
    if (gRadial.open) {
        gRadial.holdFlickActive = active;
    }
}

bool muiRadialConfirmSelected()
{
    if (!gRadial.open) {
        return false;
    }

    int idx = gRadial.selectedIndex;
    if (idx >= 0 && idx < static_cast<int>(gRadial.items.size()) && gRadial.items[idx].enabled) {
        triggerItem(idx);
        return true;
    }

    muiRadialClose();
    return false;
}

void muiRadialRender(MuiContext& ui)
{
    if (!gRadial.open || gRadial.items.empty()) {
        return;
    }

    MuiRect screen = ui.screenRect();
    MuiRect safe = ui.safeRect();
    ui.region(screen);

    // Subtle dark backdrop so the steel wheel pops against the wasteland.
    muiFillRect(screen, muiRgb(0x000000, 118));

    float dpScale = std::max(ui.pixelsPerDp, 0.5f);
    int count = static_cast<int>(gRadial.items.size());

    float maxRadius = std::max(ui.dp(32.0f), std::min(safe.w, safe.h) * 0.43f);
    float minOuter = std::min(ui.dp(96.0f), maxRadius);
    float outerRadius = std::clamp(ui.dp(144.0f), minOuter, maxRadius);
    float maxHub = std::max(ui.dp(16.0f), std::min(ui.dp(50.0f), outerRadius * 0.45f));
    float minHub = std::min(ui.dp(36.0f), maxHub);
    float hubRadius = std::clamp(outerRadius * 0.35f, minHub, maxHub);
    float ringRadius = (hubRadius + outerRadius) * 0.525f;

    float maxNode = std::max(ui.dp(10.0f), std::min(ui.dp(27.0f), (outerRadius - hubRadius) * 0.48f));
    float minNode = std::min(ui.dp(18.0f), maxNode);
    float nodeRadius = std::clamp(outerRadius * 0.20f, minNode, maxNode);
    if (count > 1) {
        float chord = 2.0f * ringRadius * std::sin(kPi / static_cast<float>(count));
        nodeRadius = std::min(nodeRadius, chord * 0.43f);
    }

    float cx = gRadial.reqCenterX > 0.0f ? gRadial.reqCenterX : safe.centerX();
    float cy = gRadial.reqCenterY > 0.0f ? gRadial.reqCenterY : safe.centerY();
    float edgePad = outerRadius + ui.dp(8.0f);
    if (safe.w > edgePad * 2.0f) {
        cx = std::clamp(cx, safe.x + edgePad, safe.right() - edgePad);
    } else {
        cx = safe.centerX();
    }
    if (safe.h > edgePad * 2.0f) {
        cy = std::clamp(cy, safe.y + edgePad, safe.bottom() - edgePad);
    } else {
        cy = safe.centerY();
    }

    // Handle touch / pointer input.
    if (ui.interactive()) {
        bool down = ui.pointerDown();
        float px = ui.pointerX();
        float py = ui.pointerY();
        float dx = px - cx;
        float dy = py - cy;
        float dist = std::hypot(dx, dy);
        float innerHit = hubRadius * 0.85f;
        float outerHit = outerRadius + ui.dp(24.0f);

        if (down) {
            if (!gRadial.wasPointerDown) {
                gRadial.pointerStartInside = dist <= outerHit;
                gRadial.pointerMovedOnWheel = false;
            }
            if (dist >= innerHit && dist <= outerHit) {
                gRadial.selectedIndex = angleToSector(dx, dy, count);
                gRadial.stickActive = false;
                gRadial.pointerMovedOnWheel = true;
            } else if (dist < innerHit && gRadial.pointerMovedOnWheel) {
                gRadial.selectedIndex = -1;
            }
        } else if (gRadial.wasPointerDown) {
            if (dist >= innerHit && dist <= outerHit) {
                int hitIdx = angleToSector(dx, dy, count);
                if (hitIdx >= 0 && hitIdx < count && gRadial.items[hitIdx].enabled) {
                    gRadial.wasPointerDown = false;
                    triggerItem(hitIdx);
                    return;
                }
            } else if (!gRadial.pointerStartInside) {
                muiRadialClose();
                return;
            } else if (dist < innerHit && (gRadial.pointerMovedOnWheel || SDL_GetTicks() - gRadial.openTime > 180)) {
                muiRadialClose();
                return;
            }
        }
        gRadial.wasPointerDown = down;
    }

    const HandheldTheme themeKind = muiCurrentTheme();
    const MuiThemePalette& pal = muiSkinPalette();
    const bool pipBoy = (themeKind == HandheldTheme::PipBoyRetroGreen);
    const bool industrial = (themeKind == HandheldTheme::IndustrialWasteland);

    if (pipBoy) {
        // Pip-Boy 2000 P1 phosphor sonar / oscilloscope CRT wheel.
        const MuiColor sonarBg = muiRgb(0x041006, 244);
        const MuiColor sonarGrid = muiRgb(0x185926, 200);
        muiFillCircle(cx, cy, outerRadius + ui.dp(3.0f), pal.crtShadow);
        muiFillCircle(cx, cy, outerRadius, sonarBg);
        muiStrokeCircle(cx, cy, outerRadius, ui.dp(2.0f), pal.phosphorPrimary);
        muiStrokeCircle(cx, cy, outerRadius - ui.dp(4.0f), ui.dp(1.0f), sonarGrid);
        muiStrokeCircle(cx, cy, (ringRadius + outerRadius) * 0.5f, ui.dp(0.9f), sonarGrid.withAlpha(130));
        muiStrokeCircle(cx, cy, ringRadius, ui.dp(1.1f), sonarGrid);
        muiStrokeCircle(cx, cy, (hubRadius + ringRadius) * 0.5f, ui.dp(0.9f), sonarGrid.withAlpha(140));
    } else if (industrial) {
        // Outer heavy cold-rolled steel bearing housing.
        muiFillCircle(cx, cy, outerRadius + ui.dp(3.5f), pal.crtShadow);
        muiFillCircle(cx, cy, outerRadius, pal.panelBg.withAlpha(242));
        muiStrokeCircle(cx, cy, outerRadius, ui.dp(2.0f), pal.bezelOuter);
        muiStrokeCircle(cx, cy, outerRadius - ui.dp(4.5f), ui.dp(1.2f), pal.bezelInner);

        // Inner bearing raceway ring.
        muiStrokeCircle(cx, cy, ringRadius, ui.dp(1.2f), pal.divider.withAlpha(150));

        // Outer housing rivets (8 around perimeter).
        float rivetOrbit = outerRadius - ui.dp(7.5f);
        float rivetR = std::max(1.5f, ui.dp(2.0f));
        for (int i = 0; i < 8; i++) {
            float a = kTwoPi * static_cast<float>(i) / 8.0f + kPi / 8.0f;
            float rx = cx + std::cos(a) * rivetOrbit;
            float ry = cy + std::sin(a) * rivetOrbit;
            muiFillCircle(rx, ry, rivetR * 1.1f, pal.crtShadow);
            muiFillCircle(rx, ry, rivetR, muiRgb(0x5E6359));
            muiFillCircle(rx - rivetR * 0.25f, ry - rivetR * 0.25f, rivetR * 0.35f, muiRgb(0x8E9488));
        }
    } else {
        // Classic Modern sleek glass-matte wheel.
        muiFillCircle(cx, cy, outerRadius + ui.dp(2.5f), pal.crtShadow);
        muiFillCircle(cx, cy, outerRadius, pal.panelBg.withAlpha(242));
        muiStrokeCircle(cx, cy, outerRadius, ui.dp(1.6f), pal.bezelOuter);
        muiStrokeCircle(cx, cy, ringRadius, ui.dp(1.0f), pal.divider.withAlpha(150));
    }

    float sectorSpan = kTwoPi / static_cast<float>(count);
    // Sector radial divider lines.
    if (count > 1) {
        MuiColor spokeCol = pipBoy ? muiRgb(0x185926, 210) : pal.divider.withAlpha(190);
        for (int i = 0; i < count; i++) {
            float divAngle = -kPi * 0.5f + (static_cast<float>(i) - 0.5f) * sectorSpan;
            float ca = std::cos(divAngle);
            float sa = std::sin(divAngle);
            muiDrawLine(cx + ca * (hubRadius + ui.dp(2.0f)), cy + sa * (hubRadius + ui.dp(2.0f)),
                cx + ca * (outerRadius - ui.dp(5.5f)), cy + sa * (outerRadius - ui.dp(5.5f)),
                ui.dp(1.1f), spokeCol);
        }
    }

    // Highlighted wedge glow.
    if (gRadial.selectedIndex >= 0 && gRadial.selectedIndex < count) {
        float centerAngle = -kPi * 0.5f + static_cast<float>(gRadial.selectedIndex) * sectorSpan;
        bool enabled = gRadial.items[gRadial.selectedIndex].enabled;
        MuiColor wedgeFill = enabled ? pal.focusBracket.withAlpha(pipBoy ? 54 : 46) : pal.dangerBorder.withAlpha(34);
        MuiColor arcCol = enabled ? pal.focusBracket : pal.dangerBorder;
        drawWedgeHighlight(cx, cy, hubRadius + ui.dp(2.5f), outerRadius - ui.dp(5.0f),
            centerAngle - sectorSpan * 0.48f, centerAngle + sectorSpan * 0.48f,
            wedgeFill, arcCol, ui.dp(2.4f));
    }

    // Draw each sector pod.
    float minLabelSize = ui.dp(10.0f);
    float labelSize = std::max(minLabelSize, std::clamp(nodeRadius * 0.42f, minLabelSize, ui.dp(11.5f)));
    float detailSize = std::clamp(nodeRadius * 0.33f, ui.dp(7.5f), ui.dp(9.5f));
    for (int i = 0; i < count; i++) {
        const MuiRadialItem& item = gRadial.items[i];
        float angle = -kPi * 0.5f + static_cast<float>(i) * sectorSpan;
        float nx = cx + std::cos(angle) * ringRadius;
        float ny = cy + std::sin(angle) * ringRadius;
        bool selected = (i == gRadial.selectedIndex);

        MuiRect podBounds = { nx - nodeRadius, ny - nodeRadius, nodeRadius * 2.0f, nodeRadius * 2.0f };
        ui.mark("radial.item." + std::to_string(item.id), podBounds);

        MuiColor podFill = pipBoy ? muiRgb(0x071C0B, 242) : (industrial ? muiRgb(0x282B25, 240) : pal.panelBg.withAlpha(240));
        MuiColor podBorder = pipBoy ? pal.phosphorDim : pal.bezelOuter;
        MuiColor iconColor = pipBoy ? pal.phosphorPrimary : pal.textPrimary;
        MuiColor textColor = pipBoy ? pal.phosphorPrimary : pal.textPrimary;
        float borderThick = ui.dp(1.3f);

        if (!item.enabled) {
            podFill = pal.crtShadow.withAlpha(215);
            podBorder = pal.divider;
            iconColor = pal.textMuted;
            textColor = pal.textMuted;
        } else if (selected) {
            podFill = pipBoy ? muiRgb(0x261B07, 248) : (industrial ? muiRgb(0x403515, 248) : pal.selectedFill);
            podBorder = pal.focusBracket;
            iconColor = pal.focusBracket;
            textColor = pal.warningAccent;
            borderThick = ui.dp(2.3f);
        } else if (item.active) {
            podFill = pipBoy ? muiRgb(0x0D3816, 246) : pal.selectedFill;
            podBorder = pal.phosphorPrimary;
            iconColor = pal.phosphorBright;
            textColor = pal.phosphorBright;
            borderThick = ui.dp(1.8f);
        }

        muiFillCircle(nx, ny, nodeRadius + ui.dp(1.5f), pal.crtShadow);
        muiFillCircle(nx, ny, nodeRadius, podFill);
        muiStrokeCircle(nx, ny, nodeRadius, borderThick, podBorder);

        float iconSize = std::clamp(nodeRadius * 0.78f, ui.dp(14.0f), ui.dp(21.0f));
        float iconY = item.label.empty() ? ny : ny - nodeRadius * 0.18f;
        muiDrawIcon(item.icon, nx, iconY, iconSize, iconColor);

        if (!item.label.empty()) {
            MuiRect lblRect = { nx - nodeRadius * 0.96f, ny + nodeRadius * 0.16f, nodeRadius * 1.92f, nodeRadius * 0.62f };
            std::u32string sectorLabel = item.label;
            if (muiTextWidth(sectorLabel, minLabelSize) > lblRect.w && sectorLabel.size() > 4) {
                sectorLabel = sectorLabel.substr(0, 4);
            }
            float fit = muiFitTextSize(sectorLabel, lblRect.w, labelSize, minLabelSize);
            muiDrawTextAligned(sectorLabel, lblRect, fit, textColor, MuiAlign::Center, MuiAlign::Center);
        }

        // Active status LED indicator dot on top-right rim of the pod.
        if (item.active) {
            float dotX = nx + nodeRadius * 0.68f;
            float dotY = ny - nodeRadius * 0.68f;
            float dotR = std::max(2.0f, ui.dp(3.0f));
            muiFillCircle(dotX, dotY, dotR * 1.3f, pal.crtShadow);
            muiFillCircle(dotX, dotY, dotR, pal.phosphorPrimary);
        }

        // Compact detail pill at top rim (e.g. "2x", "ON", "5AP") when present.
        if (!item.detail.empty()) {
            float dw = std::min(muiTextWidth(item.detail, detailSize) + ui.dp(6.0f), nodeRadius * 1.6f);
            float dh = muiLineHeight(detailSize) + ui.dp(1.5f);
            MuiRect badge = { nx - dw * 0.5f, ny - nodeRadius - dh * 0.35f, dw, dh };
            muiFillRoundRect(badge, ui.dp(3.0f), pal.crtBg);
            muiStrokeRoundRect(badge, ui.dp(3.0f), ui.dp(1.0f), selected ? pal.focusBracket : (item.active ? pal.phosphorPrimary : pal.divider));
            float fitD = muiFitTextSize(item.detail, dw - ui.dp(3.0f), detailSize, ui.dp(6.5f));
            muiDrawTextAligned(item.detail, badge, fitD, selected ? pal.warningAccent : (item.active ? pal.phosphorBright : pal.textMuted), MuiAlign::Center, MuiAlign::Center);
        }
    }

    // Center hub: themed collar + recessed CRT display.
    muiFillCircle(cx, cy, hubRadius + ui.dp(3.0f), pal.crtShadow);
    muiFillCircle(cx, cy, hubRadius, pipBoy ? muiRgb(0x0A2410) : pal.panelBg);
    muiStrokeCircle(cx, cy, hubRadius, ui.dp(1.8f), pipBoy ? pal.phosphorPrimary : pal.bezelOuter);

    float crtR = std::max(hubRadius - ui.dp(4.5f), ui.dp(14.0f));
    muiFillCircle(cx, cy, crtR, pipBoy ? muiRgb(0x041006) : pal.crtBg);
    muiStrokeCircle(cx, cy, crtR, ui.dp(1.5f), pipBoy ? muiRgb(0x185926) : pal.crtShadow);

    if (pipBoy) {
        MuiColor reticleCol = (gRadial.selectedIndex >= 0 && gRadial.selectedIndex < count) ? pal.focusBracket : muiRgb(0x185926, 200);
        float tickLen = ui.dp(4.5f);
        muiDrawLine(cx - crtR + ui.dp(2.0f), cy, cx - crtR + ui.dp(2.0f) + tickLen, cy, ui.dp(1.2f), reticleCol);
        muiDrawLine(cx + crtR - ui.dp(2.0f) - tickLen, cy, cx + crtR - ui.dp(2.0f), cy, ui.dp(1.2f), reticleCol);
        muiDrawLine(cx, cy - crtR + ui.dp(2.0f), cx, cy - crtR + ui.dp(2.0f) + tickLen, ui.dp(1.2f), reticleCol);
        muiDrawLine(cx, cy + crtR - ui.dp(2.0f) - tickLen, cx, cy + crtR - ui.dp(2.0f), ui.dp(1.2f), reticleCol);
    }

    float innerW = crtR * 1.68f;
    if (gRadial.selectedIndex >= 0 && gRadial.selectedIndex < count) {
        const MuiRadialItem& sel = gRadial.items[gRadial.selectedIndex];
        float titleSize = muiFitTextSize(gRadial.title, innerW * 0.85f, ui.dp(9.5f), ui.dp(8.0f));
        float mainSize = ui.dp(13.0f);
        float subSize = muiFitTextSize(sel.detail, innerW * 0.9f, ui.dp(11.0f), ui.dp(9.0f));

        std::vector<std::u32string> nameLines = muiWrapText(sel.label, innerW, mainSize);
        if (nameLines.empty()) {
            nameLines.push_back(sel.label);
        } else if (nameLines.size() > 2) {
            std::u32string tail = nameLines[1];
            for (size_t li = 2; li < nameLines.size(); li++) {
                tail += nameLines[li];
            }
            nameLines.resize(2);
            nameLines[1] = tail;
        }
        float lineH = muiLineHeight(mainSize);
        float blockH = lineH * static_cast<float>(nameLines.size());
        float nameTopY = cy - blockH * 0.5f - (sel.detail.empty() ? 0.0f : ui.dp(3.0f));

        if (!gRadial.title.empty()) {
            muiDrawTextAligned(gRadial.title, { cx - innerW * 0.5f, cy - crtR * 0.72f, innerW, muiLineHeight(titleSize) }, titleSize, pal.textMuted, MuiAlign::Center, MuiAlign::Center);
        }
        MuiColor mainColor = sel.enabled ? (sel.active ? pal.phosphorBright : pal.warningAccent) : pal.dangerBorder;
        for (size_t li = 0; li < nameLines.size(); li++) {
            float fitLine = muiFitTextSize(nameLines[li], innerW, mainSize, ui.dp(10.5f));
            muiDrawTextAligned(nameLines[li], { cx - innerW * 0.5f, nameTopY + static_cast<float>(li) * lineH, innerW, lineH }, fitLine, mainColor, MuiAlign::Center, MuiAlign::Center);
        }
        if (!sel.detail.empty()) {
            float detailY = std::max(nameTopY + blockH + ui.dp(1.0f), cy + crtR * 0.34f);
            muiDrawTextAligned(sel.detail, { cx - innerW * 0.5f, detailY, innerW, muiLineHeight(subSize) }, subSize, sel.enabled ? pal.phosphorPrimary : pal.dangerBorder, MuiAlign::Center, MuiAlign::Center);
        }
    } else {
        muiStrokeCircle(cx, cy, crtR * 0.45f, ui.dp(1.0f), pal.phosphorDim.withAlpha(110));
        if (!gRadial.title.empty()) {
            float titleSize = muiFitTextSize(gRadial.title, innerW, ui.dp(13.0f), ui.dp(10.0f));
            float titleY = gRadial.holdFlickActive ? (cy - muiLineHeight(titleSize) * 0.85f) : (cy - muiLineHeight(titleSize) * 0.5f);
            muiDrawTextAligned(gRadial.title, { cx - innerW * 0.5f, titleY, innerW, muiLineHeight(titleSize) }, titleSize, pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
        }
    }

    if (gRadial.holdFlickActive) {
        std::u32string hintText = gRadial.selectedIndex >= 0
            ? muiDecodeGameText(muiText(1669, "Release to Confirm"))
            : muiDecodeGameText(muiText(1670, "Center to Cancel"));
        float hintSize = ui.dp(9.5f);
        float hintW = std::min(outerRadius * 1.3f, muiTextWidth(hintText, hintSize) + ui.dp(14.0f));
        float hintH = muiLineHeight(hintSize) + ui.dp(4.0f);
        MuiRect hintPill = { cx - hintW * 0.5f, cy + hubRadius - hintH * 0.35f, hintW, hintH };
        muiFillRoundRect(hintPill, ui.dp(4.0f), pal.crtBg.withAlpha(235));
        muiStrokeRoundRect(hintPill, ui.dp(4.0f), ui.dp(1.0f), gRadial.selectedIndex >= 0 ? pal.focusBracket : pal.divider);
        muiDrawTextAligned(hintText, hintPill, hintSize, gRadial.selectedIndex >= 0 ? pal.warningAccent : pal.textMuted, MuiAlign::Center, MuiAlign::Center);
    }
    (void)dpScale;
}

} // namespace fallout
