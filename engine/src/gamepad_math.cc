#include "gamepad_math.h"

#include <algorithm>
#include <cmath>

namespace fallout {

GamepadButton gamepadRemapFaceButton(GamepadButton btn, bool abxySwap)
{
    if (!abxySwap) {
        return btn;
    }
    switch (btn) {
    case GamepadButton::A:
        return GamepadButton::B;
    case GamepadButton::B:
        return GamepadButton::A;
    case GamepadButton::X:
        return GamepadButton::Y;
    case GamepadButton::Y:
        return GamepadButton::X;
    default:
        return btn;
    }
}

float gamepadNormalizeAxis(int16_t raw)
{
    return raw < 0 ? static_cast<float>(raw) / 32768.0f : static_cast<float>(raw) / 32767.0f;
}

void gamepadFilterStick(int16_t rawX, int16_t rawY, float* outX, float* outY)
{
    if (outX == nullptr || outY == nullptr) {
        return;
    }
    float x = gamepadNormalizeAxis(rawX);
    float y = gamepadNormalizeAxis(rawY);
    float mag = std::hypot(x, y);
    if (mag <= kGamepadStickDeadzone || mag <= 1e-6f) {
        *outX = 0.0f;
        *outY = 0.0f;
        return;
    }

    float rescaled = std::clamp((mag - kGamepadStickDeadzone) / (kGamepadStickMax - kGamepadStickDeadzone), 0.0f, 1.0f);
    // Mild response curve for finer low-speed control while preserving full throw.
    float curved = rescaled * (0.75f + 0.25f * rescaled);
    float invMag = 1.0f / mag;
    *outX = x * invMag * curved;
    *outY = y * invMag * curved;
}

float gamepadFilterTrigger(int16_t rawVal)
{
    float norm = std::clamp(static_cast<float>(rawVal) / 32767.0f, 0.0f, 1.0f);
    if (norm <= kGamepadTriggerDeadzone) {
        return 0.0f;
    }
    return std::clamp((norm - kGamepadTriggerDeadzone) / (1.0f - kGamepadTriggerDeadzone), 0.0f, 1.0f);
}

} // namespace fallout
