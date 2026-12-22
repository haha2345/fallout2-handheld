#ifndef FALLOUT_GAMEPAD_MATH_H_
#define FALLOUT_GAMEPAD_MATH_H_

#include <array>
#include <cstdint>
#include <string>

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

constexpr int kGamepadButtonCount = static_cast<int>(GamepadButton::Count);

struct GamepadRemapTable {
    std::array<int, kGamepadButtonCount> physForAction {};
    std::array<int, kGamepadButtonCount> actionForPhys {};
};

constexpr float kGamepadStickDeadzone = 0.18f;
constexpr float kGamepadStickMax = 0.96f;
constexpr float kGamepadTriggerDeadzone = 0.08f;

// Swaps A<->B and X<->Y when [abxySwap] is enabled (Nintendo vs Xbox layout).
GamepadButton gamepadRemapFaceButton(GamepadButton btn, bool abxySwap);

// Initializes [table] to the identity 1:1 mapping.
void gamepadRemapSetIdentity(GamepadRemapTable* table);

// Parses a comma/space-separated permutation string (`gamepad_remap`) into [table].
// Invalid or empty specs fall back to identity. Returns true if a valid non-empty
// custom permutation was parsed.
bool gamepadParseRemapSpec(const char* spec, GamepadRemapTable* table);

// Serializes [table] to a comma-separated string, or empty string if identity.
std::string gamepadSerializeRemapTable(const GamepadRemapTable& table);

// Resolves which `abxy_swap`-normalized physical button drives [logicalAction] in
// gameplay (applies custom `gamepad_remap` [table]) vs UI (always identity).
GamepadButton gamepadResolveGameplayActionSource(GamepadButton logicalAction, const GamepadRemapTable& table);
GamepadButton gamepadResolveUiActionSource(GamepadButton logicalAction);

// Maps a raw hardware button through [abxySwap] and [table] for gameplay, vs
// [abxySwap] only for UI navigation.
GamepadButton gamepadMapGameplayButton(GamepadButton rawPhysicalBtn, bool abxySwap, const GamepadRemapTable& table);
GamepadButton gamepadMapUiButton(GamepadButton rawPhysicalBtn, bool abxySwap);

// Normalizes a signed 16-bit SDL axis value to [-1.0f, 1.0f].
float gamepadNormalizeAxis(int16_t raw);

// Applies radial deadzone and mild response curve to an analog stick pair.
void gamepadFilterStick(int16_t rawX, int16_t rawY, float* outX, float* outY);

// Applies deadzone to a signed 16-bit SDL trigger axis, clamping to [0.0f, 1.0f].
float gamepadFilterTrigger(int16_t rawVal);

struct CameraFollowStep {
    float panDx = 0.0f;
    float panDy = 0.0f;
};

// Pure-logic smooth exploration camera follow step matching worldViewPanBy(dx, dy)
// sign convention (positive panDx shifts world objects right on screen).
// mode: 0 = Off, 1 = Smooth Deadzone (30% center safe box), 2 = Center Lock.
CameraFollowStep computeExplorationCameraFollow(int mode,
    float dudeScreenX,
    float dudeScreenY,
    float viewW,
    float viewH,
    float dtSec,
    bool manualOverrideActive);

} // namespace fallout

#endif /* FALLOUT_GAMEPAD_MATH_H_ */
