#ifndef FALLOUT_GAMEPAD_INPUT_H_
#define FALLOUT_GAMEPAD_INPUT_H_

#include <string>

#include <SDL.h>

#include "gamepad_math.h"

namespace fallout {

enum class GamepadHintButton {
    A,
    B,
    X,
    Y,
    LB,
    RB,
    LT,
    RT,
    LeftStick,
    RightStick,
    DPad,
    Start,
    Select,
};

void gamepadInit();
void gamepadExit();
bool gamepadHandleSdlEvent(const SDL_Event* event);
void gamepadUpdateFrame(unsigned int nowMs);
void gamepadResetState();
void gamepadSuppressHeldButtons();
void gamepadNotifyTouchEvent();

bool gamepadIsConnected();
bool gamepadIsActive();

bool gamepadPressed(GamepadButton btn);
bool gamepadJustPressed(GamepadButton btn);
bool gamepadJustReleased(GamepadButton btn);
bool gamepadRepeatPressed(GamepadButton btn);
unsigned int gamepadHeldMs(GamepadButton btn);

// UI-only queries: apply `abxy_swap` (Xbox/Switch face layout) only and ignore
// custom gameplay `gamepad_remap` so modal/menu navigation stays consistent.
bool gamepadUiPressed(GamepadButton btn);
bool gamepadUiJustPressed(GamepadButton btn);
bool gamepadUiJustReleased(GamepadButton btn);
bool gamepadUiRepeatPressed(GamepadButton btn);
unsigned int gamepadUiHeldMs(GamepadButton btn);

void gamepadLeftStick(float* outX, float* outY);
void gamepadRightStick(float* outX, float* outY);
float gamepadLeftTrigger();
float gamepadRightTrigger();

void gamepadRumble(float lowFreq, float highFreq, unsigned int durationMs);
std::u32string gamepadHintLabel(GamepadHintButton btn);

// Custom keymap & live button test support:
std::u32string gamepadPhysicalLabel(GamepadButton physicalBtn);
GamepadButton gamepadGetBoundPhysical(GamepadButton logicalAction);
void gamepadBindActionToPhysical(GamepadButton logicalAction, GamepadButton physicalBtn);
void gamepadResetBindings();
bool gamepadHasCustomBindings();
bool gamepadRawPhysicalPressed(GamepadButton physicalBtn);
// Unswapped hardware button position state (ignores `abxy_swap`) for controller schematics.
bool gamepadHardwareButtonPressed(GamepadButton hardwarePos);
void gamepadSetListeningForRebind(bool listening);
bool gamepadIsListeningForRebind();
GamepadButton gamepadPollRebindCapturedButton();

} // namespace fallout

#endif /* FALLOUT_GAMEPAD_INPUT_H_ */
