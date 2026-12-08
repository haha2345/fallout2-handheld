#include "gamepad_math.h"

#include <cmath>
#include <stdio.h>
#include <stdlib.h>

namespace {

using namespace fallout;

#define CHECK(expr)                                                               \
    do {                                                                          \
        if (!(expr)) {                                                            \
            fprintf(stderr, "gamepad_math_test:%d: FAILED: %s\n", __LINE__, #expr); \
            return EXIT_FAILURE;                                                  \
        }                                                                         \
    } while (0)

bool near(float a, float b)
{
    return std::fabs(a - b) < 1e-4f;
}

} // namespace

int main()
{
    // Face button ABXY <-> BAYX remapping.
    CHECK(gamepadRemapFaceButton(GamepadButton::A, false) == GamepadButton::A);
    CHECK(gamepadRemapFaceButton(GamepadButton::B, false) == GamepadButton::B);
    CHECK(gamepadRemapFaceButton(GamepadButton::A, true) == GamepadButton::B);
    CHECK(gamepadRemapFaceButton(GamepadButton::B, true) == GamepadButton::A);
    CHECK(gamepadRemapFaceButton(GamepadButton::X, true) == GamepadButton::Y);
    CHECK(gamepadRemapFaceButton(GamepadButton::Y, true) == GamepadButton::X);
    CHECK(gamepadRemapFaceButton(GamepadButton::LB, true) == GamepadButton::LB);
    CHECK(gamepadRemapFaceButton(GamepadButton::Start, true) == GamepadButton::Start);

    // Axis normalization bounds.
    CHECK(near(gamepadNormalizeAxis(0), 0.0f));
    CHECK(near(gamepadNormalizeAxis(32767), 1.0f));
    CHECK(near(gamepadNormalizeAxis(-32768), -1.0f));

    // Radial deadzone zeroes small noise, preserves full throw.
    float x = 1.0f;
    float y = 1.0f;
    gamepadFilterStick(3000, -2500, &x, &y);
    CHECK(x == 0.0f && y == 0.0f);

    gamepadFilterStick(32767, 0, &x, &y);
    CHECK(near(x, 1.0f) && near(y, 0.0f));

    gamepadFilterStick(0, -32768, &x, &y);
    CHECK(near(x, 0.0f) && near(y, -1.0f));

    gamepadFilterStick(16384, 0, &x, &y);
    CHECK(x > 0.25f && x < 0.60f && near(y, 0.0f));

    // Trigger deadzone & full range.
    CHECK(gamepadFilterTrigger(-500) == 0.0f);
    CHECK(gamepadFilterTrigger(1000) == 0.0f);
    CHECK(near(gamepadFilterTrigger(32767), 1.0f));
    CHECK(gamepadFilterTrigger(16384) > 0.4f && gamepadFilterTrigger(16384) < 0.55f);

    printf("gamepad_math_test: ok\n");
    return EXIT_SUCCESS;
}
