#ifndef FALLOUT_GAMEPAD_MATH_H_
#define FALLOUT_GAMEPAD_MATH_H_

#include <cstdint>

namespace fallout {

enum class GamepadButton {
    A,
    B,
    X,
    Y,
    DPadUp,
    DPadDown,
    DPadLeft,
    DPadRight,
    LB,
    RB,
    L3,
    R3,
    Start,
    Select,
    Count,
};

constexpr float kGamepadStickDeadzone = 0.18f;
constexpr float kGamepadStickMax = 0.96f;
constexpr float kGamepadTriggerDeadzone = 0.08f;

// Swaps A<->B and X<->Y when [abxySwap] is enabled (Nintendo vs Xbox layout).
GamepadButton gamepadRemapFaceButton(GamepadButton btn, bool abxySwap);

// Normalizes a signed 16-bit SDL axis value to [-1.0f, 1.0f].
float gamepadNormalizeAxis(int16_t raw);

// Applies radial deadzone and mild response curve to an analog stick pair.
void gamepadFilterStick(int16_t rawX, int16_t rawY, float* outX, float* outY);

// Applies deadzone to a signed 16-bit SDL trigger axis, clamping to [0.0f, 1.0f].
float gamepadFilterTrigger(int16_t rawVal);

} // namespace fallout

#endif /* FALLOUT_GAMEPAD_MATH_H_ */
