#include "mui_screen_plan.h"

#include <math.h>

#include <algorithm>

namespace fallout {

using namespace screen_plan;

namespace {

    struct Area {
        float width;
        float height;
    };

    struct Layout {
        float minWidth;
        float minHeight;
        float shape;
    };

    constexpr Layout kPhone = { kPhoneMinWidthDp, kPhoneMinHeightDp, kPhoneShape };
    constexpr Layout kTablet = { kTabletMinWidthDp, kTabletMinHeightDp, kTabletShape };
    constexpr Layout kCompact = { kCompactMinWidthDp, kCompactMinHeightDp, kCompactShape };

    // A window's content area: the largest window, else the screen less its
    // margins and the tab column beside it.
    Area windowContent(float safeWidth, float safeHeight)
    {
        float width = std::min(kWindowWidthDp, safeWidth - kWindowMarginDp * 2.0f - kWindowTabsGapDp - kTabColumnWidthDp);
        float height = std::min(kWindowHeightDp, safeHeight - kWindowMarginDp * 2.0f);
        return { width - kWindowPaddingDp * 2.0f, height - kWindowPaddingDp * 2.0f };
    }

    // The whole screen's content area (`muiDialogLayout`).
    Area screenContent(float safeWidth, float safeHeight)
    {
        return {
            safeWidth - kScreenMarginDp * 2.0f - kScreenTabsGapDp - kTabColumnWidthDp,
            safeHeight - kScreenMarginDp * 2.0f,
        };
    }

    // How much smaller [layout] has to be to fit [area] (1: it fits as it
    // is).
    float fitScale(const Layout& layout, const Area& area)
    {
        return std::max(std::min({ 1.0f, area.width / layout.minWidth, area.height / layout.minHeight }), 0.0f);
    }

    // How far [area]'s shape is from [layout]'s (either way alike).
    float shapeDistance(const Layout& layout, const Area& area)
    {
        if (area.width <= 0.0f || area.height <= 0.0f) {
            return 0.0f;
        }
        return fabsf(logf(area.width / area.height / layout.shape));
    }

    bool isCompactHandheld(float safeWidth, float safeHeight)
    {
        if (safeWidth <= 0.0f || safeHeight <= 0.0f) {
            return true;
        }
        if (safeHeight < 520.0f) {
            return true;
        }
        float shortSide = std::min(safeWidth, safeHeight);
        float longSide = std::max(safeWidth, safeHeight);
        float aspect = longSide / shortSide;
        // 16:9 / widescreen handhelds with a compact short side stay full-screen.
        return aspect >= 1.65f && shortSide < 560.0f;
    }

    // The layouts for [area] (rule 2) and the frame's scale.
    void chooseLayout(MuiScreenPlan* plan, const Area& area, int layout, bool compactHandheld, bool isLandscape)
    {
        float phoneScale = fitScale(kPhone, area);
        float tabletScale = fitScale(kTablet, area);
        float compactScale = fitScale(kCompact, area);
        bool compactLandscape = !plan->windowed && isLandscape && layout == kMuiLayoutAuto
            && area.width > 0.0f && area.height > 0.0f && area.width < kCompactMaxContentWidthDp;

        if (layout == kMuiLayoutPhone) {
            plan->tablet = false;
        } else if (layout == kMuiLayoutTablet) {
            plan->tablet = true;
        } else {
            bool phoneFits = phoneScale >= kFitScale;
            bool tabletFits = tabletScale >= kFitScale;
            if (compactLandscape && compactScale >= kFitScale) {
                plan->tablet = false;
            } else if (compactHandheld && !plan->windowed && phoneFits) {
                // Keep 5.5" 16:9 handhelds in side-by-side landscape layout.
                plan->tablet = false;
            } else if (phoneFits && tabletFits) {
                plan->tablet = shapeDistance(kTablet, area) < shapeDistance(kPhone, area);
            } else if (phoneFits || tabletFits) {
                plan->tablet = tabletFits;
            } else {
                plan->tablet = tabletScale > (compactLandscape ? compactScale : phoneScale);
            }
        }
        float chosenScale = plan->tablet ? tabletScale : (compactLandscape ? compactScale : phoneScale);
        plan->scale = std::max(chosenScale, kLeastScale);
        plan->compact = !plan->windowed && !plan->tablet && isLandscape
            && (area.width / plan->scale) < kCompactMaxContentWidthDp;
    }

} // namespace

MuiScreenPlan muiScreenPlan(float safeWidth, float safeHeight, int windows, int layout)
{
    MuiScreenPlan plan;
    bool compactHandheld = isCompactHandheld(safeWidth, safeHeight);
    bool isLandscape = safeWidth > safeHeight;

    // Rule 1: room for a window of the tablet layouts (at least 90% of
    // their size), unless locked full-screen on compact 5.5" handhelds.
    Area window = windowContent(safeWidth, safeHeight);
    float windowScale = fitScale(kTablet, window);
    switch (windows) {
    case kMuiWindowsNever:
        plan.windowed = false;
        break;
    case kMuiWindowsAlways:
        plan.windowed = true;
        break;
    default:
        plan.windowed = !compactHandheld && windowScale >= kFitScale;
        break;
    }

    if (plan.windowed && windows != kMuiWindowsAlways && layout == kMuiLayoutAuto) {
        // The window is there for them.
        plan.tablet = true;
        plan.compact = false;
        plan.scale = windowScale;
        return plan;
    }

    // Rule 2 (or the player's choices) in the frame's area.
    chooseLayout(&plan, plan.windowed ? window : screenContent(safeWidth, safeHeight), layout, compactHandheld, isLandscape);
    return plan;
}

} // namespace fallout
