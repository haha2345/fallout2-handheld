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

    // Switch SDL2 controller driver maps face buttons by Xbox position: Nintendo physical
    // A (right) arrives as SDL B (base B) and physical B (bottom) as SDL A (base A).
    // With abxySwap=true (Switch default), physical Nintendo letters map to logical letters.
    CHECK(gamepadRemapFaceButton(GamepadButton::B, true) == GamepadButton::A); // physical A -> confirm
    CHECK(gamepadRemapFaceButton(GamepadButton::A, true) == GamepadButton::B); // physical B -> back
    CHECK(gamepadMapUiButton(GamepadButton::B, true) == GamepadButton::A);
    CHECK(gamepadMapUiButton(GamepadButton::A, true) == GamepadButton::B);
    CHECK(gamepadRemapFaceButton(GamepadButton::Y, true) == GamepadButton::X); // physical X -> logical X
    CHECK(gamepadRemapFaceButton(GamepadButton::X, true) == GamepadButton::Y); // physical Y -> logical Y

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

    // Scope isolation of custom gamepad_remap (C7):
    // Swap A (0) <-> RB (9) in gamepad_remap.
    GamepadRemapTable swapARb {};
    CHECK(gamepadParseRemapSpec("9,1,2,3,4,5,6,7,8,0,10,11,12,13", &swapARb));
    CHECK(gamepadSerializeRemapTable(swapARb) == "9,1,2,3,4,5,6,7,8,0,10,11,12,13");

    // Gameplay mapping reflects A <-> RB swap.
    CHECK(gamepadResolveGameplayActionSource(GamepadButton::A, swapARb) == GamepadButton::RB);
    CHECK(gamepadResolveGameplayActionSource(GamepadButton::RB, swapARb) == GamepadButton::A);
    CHECK(gamepadMapGameplayButton(GamepadButton::A, false, swapARb) == GamepadButton::RB);
    CHECK(gamepadMapGameplayButton(GamepadButton::RB, false, swapARb) == GamepadButton::A);
    CHECK(gamepadMapGameplayButton(GamepadButton::LB, false, swapARb) == GamepadButton::LB);

    // UI mapping ignores custom gamepad_remap and preserves standard Confirm/Tab semantics.
    CHECK(gamepadResolveUiActionSource(GamepadButton::A) == GamepadButton::A);
    CHECK(gamepadResolveUiActionSource(GamepadButton::RB) == GamepadButton::RB);
    CHECK(gamepadMapUiButton(GamepadButton::A, false) == GamepadButton::A);
    CHECK(gamepadMapUiButton(GamepadButton::B, false) == GamepadButton::B);
    CHECK(gamepadMapUiButton(GamepadButton::LB, false) == GamepadButton::LB);
    CHECK(gamepadMapUiButton(GamepadButton::RB, false) == GamepadButton::RB);

    // With Nintendo ABXY swap enabled, UI still applies abxy_swap only (A<->B) and ignores A<->RB.
    CHECK(gamepadMapUiButton(GamepadButton::A, true) == GamepadButton::B);
    CHECK(gamepadMapUiButton(GamepadButton::B, true) == GamepadButton::A);
    CHECK(gamepadMapUiButton(GamepadButton::RB, true) == GamepadButton::RB);
    CHECK(gamepadMapGameplayButton(GamepadButton::A, true, swapARb) == GamepadButton::B);
    CHECK(gamepadMapGameplayButton(GamepadButton::B, true, swapARb) == GamepadButton::RB);
    CHECK(gamepadMapGameplayButton(GamepadButton::RB, true, swapARb) == GamepadButton::A);

    // Invalid / corrupt remap specs fall back safely to identity.
    GamepadRemapTable invalidTable {};
    CHECK(!gamepadParseRemapSpec("9,9,2,3,4,5,6,7,8,0,10,11,12,13", &invalidTable));
    CHECK(gamepadSerializeRemapTable(invalidTable).empty());
    CHECK(gamepadMapGameplayButton(GamepadButton::A, false, invalidTable) == GamepadButton::A);

    printf("gamepad_math_test: ok\n");
    return EXIT_SUCCESS;
}
