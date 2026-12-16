// How game screens show on screens of any proportions (src/mui_screen_plan.cc):
// phones keep the phone's layouts on the whole screen, tablets get windows of
// the tablet's, a foldable's inner screen (a little narrow for one) too, a
// little smaller, a phone at a small UI size windows; a square screen
// without room for a window the tablet's on the whole screen; areas a little
// short of a layout draw it smaller; screens fitting none take the least
// shrinking; the player's settings decide their part.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "mui_screen_plan.h"

using namespace fallout;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition);     \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (false)

namespace {

bool is(const MuiScreenPlan& plan, bool windowed, bool tablet, float scale)
{
    bool ok = plan.windowed == windowed && plan.tablet == tablet && fabsf(plan.scale - scale) < 0.005f;
    if (!ok) {
        fprintf(stderr, "  plan: windowed %d, tablet %d, compact %d, scale %.3f\n", plan.windowed ? 1 : 0, plan.tablet ? 1 : 0, plan.compact ? 1 : 0, plan.scale);
    }
    return ok;
}

bool isPlan(const MuiScreenPlan& plan, bool windowed, bool tablet, bool compact, float scale)
{
    bool ok = plan.windowed == windowed && plan.tablet == tablet && plan.compact == compact && fabsf(plan.scale - scale) < 0.005f;
    if (!ok) {
        fprintf(stderr, "  plan: windowed %d, tablet %d, compact %d, scale %.3f\n", plan.windowed ? 1 : 0, plan.tablet ? 1 : 0, plan.compact ? 1 : 0, plan.scale);
    }
    return ok;
}

MuiScreenPlan autoPlan(float width, float height)
{
    return muiScreenPlan(width, height, kMuiWindowsAuto, kMuiLayoutAuto);
}

} // namespace

int main()
{
    // Phones and 5.5" 1080p handhelds: 20:9, 16:9, a foldable's outer screen.
    CHECK(is(autoPlan(800.0f, 360.0f), false, false, 1.0f));
    CHECK(is(autoPlan(640.0f, 360.0f), false, false, 1.0f));
    CHECK(is(autoPlan(960.0f, 411.0f), false, false, 1.0f));
    CHECK(is(autoPlan(730.0f, 410.0f), false, false, 1.0f));
    CHECK(is(autoPlan(768.0f, 432.0f), false, false, 1.0f));
    CHECK(is(autoPlan(698.0f, 392.0f), false, false, 1.0f));

    // Tablets 7"-11", 4:3 and 16:10; a phone at 60% (a screen of that many
    // dp).
    CHECK(is(autoPlan(960.0f, 600.0f), true, true, 1.0f));
    CHECK(is(autoPlan(1024.0f, 768.0f), true, true, 1.0f));
    CHECK(is(autoPlan(1280.0f, 800.0f), true, true, 1.0f));
    CHECK(is(autoPlan(1333.0f, 600.0f), true, true, 1.0f));

    // A foldable's inner screen: with its camera's cutout a little narrow
    // for the window - it a little smaller (643 of 680); without the
    // cutout, at its size.
    CHECK(is(autoPlan(783.0f, 750.0f), true, true, 643.0f / 680.0f));
    CHECK(is(autoPlan(832.0f, 750.0f), true, true, 1.0f));

    // Square, no room for a window: the tablet's on the whole screen (a
    // little smaller, 648 of 680 with 6dp compact screen margins).
    CHECK(is(autoPlan(720.0f, 720.0f), false, true, 648.0f / 680.0f));

    // A long strip: the phone's a little smaller (288 of 300).
    CHECK(is(autoPlan(1600.0f, 300.0f), false, false, 288.0f / 300.0f));

    // Fitting none at 90%: clamped to kLeastScale (0.85f).
    CHECK(is(autoPlan(500.0f, 800.0f), false, false, 0.85f));
    CHECK(is(autoPlan(200.0f, 200.0f), false, false, 0.85f));

    // Settings: windows never - a tablet's whole screen in the tablet's;
    // always - a phone's window in the phone's, a little smaller.
    CHECK(is(muiScreenPlan(1280.0f, 800.0f, kMuiWindowsNever, kMuiLayoutAuto), false, true, 1.0f));
    CHECK(is(muiScreenPlan(800.0f, 360.0f, kMuiWindowsAlways, kMuiLayoutAuto), true, false, 284.0f / 300.0f));

    // Layouts chosen: the phone's in a tablet's window, the tablet's on a
    // phone (clamped to kLeastScale = 0.85f).
    CHECK(is(muiScreenPlan(1280.0f, 800.0f, kMuiWindowsAuto, kMuiLayoutPhone), true, false, 1.0f));
    CHECK(is(muiScreenPlan(800.0f, 360.0f, kMuiWindowsAuto, kMuiLayoutTablet), false, true, 0.85f));

    // v1.3.0 Multi-Aspect Matrix (4:3, 3:2, 16:10, 16:9):
    // 4:3 (1.333): 640x480@1.0, 640x480@1.5, 960x720@2.0, 1440x1080@2.0, 2048x1536@2.0.
    CHECK(isPlan(autoPlan(640.0f, 480.0f), false, false, true, 1.0f));
    CHECK(isPlan(autoPlan(426.7f, 320.0f), false, false, true, 1.0f));
    CHECK(isPlan(autoPlan(480.0f, 360.0f), false, false, true, 1.0f));
    CHECK(isPlan(autoPlan(720.0f, 540.0f), false, true, false, 648.0f / 680.0f));
    CHECK(isPlan(autoPlan(1024.0f, 768.0f), true, true, false, 1.0f));

    // 3:2 (1.500): 720x480@1.5 / 960x640@2.0, 1440x960@2.0, 1440x960@2.5.
    CHECK(isPlan(autoPlan(480.0f, 320.0f), false, false, true, 1.0f));
    CHECK(isPlan(autoPlan(720.0f, 480.0f), false, false, false, 1.0f));
    CHECK(isPlan(autoPlan(576.0f, 384.0f), false, false, true, 1.0f));

    // 16:10 (1.600): 1280x800@1.5, 2560x1600@2.0.
    CHECK(isPlan(autoPlan(853.3f, 533.3f), true, true, false, 1.0f));
    CHECK(isPlan(autoPlan(1280.0f, 800.0f), true, true, false, 1.0f));

    // 16:9 (1.778): 854x480@1.0, 1280x720@1.5, 1920x1080@2.5 & @2.625 (zero regression).
    CHECK(isPlan(autoPlan(854.0f, 480.0f), false, false, false, 1.0f));
    CHECK(isPlan(autoPlan(853.3f, 480.0f), false, false, false, 1.0f));
    CHECK(isPlan(autoPlan(768.0f, 432.0f), false, false, false, 1.0f));
    CHECK(isPlan(autoPlan(731.4f, 411.4f), false, false, false, 1.0f));

    // 3.5" 640x480@1.5 with UI Scale Presets (85% compact vs 115% large) and forced Phone layout.
    CHECK(isPlan(autoPlan(502.0f, 376.5f), false, false, true, 1.0f));
    CHECK(isPlan(autoPlan(371.0f, 278.3f), false, false, true, 0.85f));
    CHECK(isPlan(muiScreenPlan(480.0f, 360.0f, kMuiWindowsAuto, kMuiLayoutPhone), false, false, true, 0.85f));
    CHECK(isPlan(muiScreenPlan(1280.0f, 800.0f, kMuiWindowsNever, kMuiLayoutAuto), false, true, false, 1.0f));

    printf("mui_screen_plan_test: ok\n");
    return 0;
}
