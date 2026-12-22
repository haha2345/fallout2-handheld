#include "gamepad_math.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fallout {

namespace {

    bool isValidButtonIndex(int idx)
    {
        return idx >= 0 && idx < kGamepadButtonCount;
    }

} // namespace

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

void gamepadRemapSetIdentity(GamepadRemapTable* table)
{
    if (table == nullptr) {
        return;
    }
    for (int i = 0; i < kGamepadButtonCount; i++) {
        table->physForAction[static_cast<size_t>(i)] = i;
        table->actionForPhys[static_cast<size_t>(i)] = i;
    }
}

bool gamepadParseRemapSpec(const char* spec, GamepadRemapTable* table)
{
    if (table == nullptr) {
        return false;
    }
    gamepadRemapSetIdentity(table);
    if (spec == nullptr || *spec == '\0') {
        return false;
    }

    std::array<int, kGamepadButtonCount> parsed {};
    std::array<bool, kGamepadButtonCount> used {};
    int count = 0;
    const char* p = spec;
    while (*p != '\0' && count < kGamepadButtonCount) {
        while (*p == ' ' || *p == ',') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        char* endPtr = nullptr;
        long val = std::strtol(p, &endPtr, 10);
        if (endPtr == p || val < 0 || val >= kGamepadButtonCount || used[static_cast<size_t>(val)]) {
            return false;
        }
        parsed[static_cast<size_t>(count)] = static_cast<int>(val);
        used[static_cast<size_t>(val)] = true;
        ++count;
        p = endPtr;
    }
    while (*p == ' ' || *p == ',') {
        ++p;
    }
    if (*p != '\0' || count != kGamepadButtonCount) {
        return false;
    }

    table->physForAction = parsed;
    for (int action = 0; action < kGamepadButtonCount; action++) {
        table->actionForPhys[static_cast<size_t>(table->physForAction[static_cast<size_t>(action)])] = action;
    }
    return true;
}

std::string gamepadSerializeRemapTable(const GamepadRemapTable& table)
{
    bool isIdentity = true;
    for (int i = 0; i < kGamepadButtonCount; i++) {
        if (table.physForAction[static_cast<size_t>(i)] != i) {
            isIdentity = false;
            break;
        }
    }
    if (isIdentity) {
        return std::string();
    }
    std::string out;
    for (int i = 0; i < kGamepadButtonCount; i++) {
        if (i > 0) {
            out.push_back(',');
        }
        out += std::to_string(table.physForAction[static_cast<size_t>(i)]);
    }
    return out;
}

GamepadButton gamepadResolveGameplayActionSource(GamepadButton logicalAction, const GamepadRemapTable& table)
{
    int idx = static_cast<int>(logicalAction);
    if (!isValidButtonIndex(idx)) {
        return GamepadButton::Count;
    }
    int phys = table.physForAction[static_cast<size_t>(idx)];
    if (!isValidButtonIndex(phys)) {
        return GamepadButton::Count;
    }
    return static_cast<GamepadButton>(phys);
}

GamepadButton gamepadResolveUiActionSource(GamepadButton logicalAction)
{
    int idx = static_cast<int>(logicalAction);
    if (!isValidButtonIndex(idx)) {
        return GamepadButton::Count;
    }
    return logicalAction;
}

GamepadButton gamepadMapGameplayButton(GamepadButton rawPhysicalBtn, bool abxySwap, const GamepadRemapTable& table)
{
    GamepadButton faceMapped = gamepadRemapFaceButton(rawPhysicalBtn, abxySwap);
    int idx = static_cast<int>(faceMapped);
    if (!isValidButtonIndex(idx)) {
        return GamepadButton::Count;
    }
    int action = table.actionForPhys[static_cast<size_t>(idx)];
    if (!isValidButtonIndex(action)) {
        return GamepadButton::Count;
    }
    return static_cast<GamepadButton>(action);
}

GamepadButton gamepadMapUiButton(GamepadButton rawPhysicalBtn, bool abxySwap)
{
    int idx = static_cast<int>(rawPhysicalBtn);
    if (!isValidButtonIndex(idx)) {
        return GamepadButton::Count;
    }
    return gamepadRemapFaceButton(rawPhysicalBtn, abxySwap);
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

CameraFollowStep computeExplorationCameraFollow(int mode,
    float dudeScreenX,
    float dudeScreenY,
    float viewW,
    float viewH,
    float dtSec,
    bool manualOverrideActive)
{
    CameraFollowStep out;
    if (mode <= 0 || manualOverrideActive || viewW <= 1.0f || viewH <= 1.0f || dtSec <= 0.0f) {
        return out;
    }

    const float cx = viewW * 0.5f;
    const float cy = viewH * 0.48f;
    float errX = 0.0f;
    float errY = 0.0f;

    if (mode == 1) {
        // Central 30% safe zone (half-extent = 15% of viewport).
        const float dzX = viewW * 0.15f;
        const float dzY = viewH * 0.15f;
        if (dudeScreenX < cx - dzX) {
            errX = (cx - dzX) - dudeScreenX;
        } else if (dudeScreenX > cx + dzX) {
            errX = (cx + dzX) - dudeScreenX;
        }
        if (dudeScreenY < cy - dzY) {
            errY = (cy - dzY) - dudeScreenY;
        } else if (dudeScreenY > cy + dzY) {
            errY = (cy + dzY) - dudeScreenY;
        }
    } else {
        errX = cx - dudeScreenX;
        errY = cy - dudeScreenY;
        if (std::fabs(errX) < 1.0f) {
            errX = 0.0f;
        }
        if (std::fabs(errY) < 1.0f) {
            errY = 0.0f;
        }
    }

    if (errX == 0.0f && errY == 0.0f) {
        return out;
    }

    const float clampedDt = std::clamp(dtSec, 0.0f, 0.1f);
    const float alpha = 1.0f - std::exp(-8.5f * clampedDt);
    out.panDx = errX * alpha;
    out.panDy = errY * alpha;
    return out;
}

} // namespace fallout
