#include "gamepad_input.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "settings.h"
#include "touch.h"

namespace fallout {

namespace {

    constexpr int kButtonCount = static_cast<int>(GamepadButton::Count);
    constexpr float kActivateStickThreshold = 0.22f;
    constexpr float kActivateTriggerThreshold = 0.20f;
    constexpr unsigned int kRepeatInitialDelayMs = 380;
    constexpr unsigned int kRepeatIntervalMs = 110;

    bool gInitialized = false;
    bool gSubsystemOwned = false;
    std::vector<SDL_GameController*> gControllers;
    SDL_GameController* gLastActiveController = nullptr;

    bool gGamepadActive = false;

    std::array<bool, SDL_CONTROLLER_BUTTON_MAX> gSdlButtonDown {};
    std::array<Sint16, SDL_CONTROLLER_AXIS_MAX> gRawAxes {};
    std::array<bool, kButtonCount> gKeyButtonDown {};
    bool gAcBackButtonDown = false;
    bool gKeyLtDown = false;
    bool gKeyRtDown = false;

    std::array<bool, kButtonCount> gLatchedPress {};
    std::array<bool, kButtonCount> gCurrentDown {};
    std::array<bool, kButtonCount> gPrevDown {};
    std::array<bool, kButtonCount> gJustPressed {};
    std::array<bool, kButtonCount> gJustReleased {};
    std::array<bool, kButtonCount> gRepeatPressed {};
    std::array<unsigned int, kButtonCount> gPressStartMs {};
    std::array<unsigned int, kButtonCount> gHeldMs {};
    std::array<unsigned int, kButtonCount> gNextRepeatMs {};

    int btnIndex(GamepadButton btn)
    {
        return static_cast<int>(btn);
    }

    bool isValidButton(GamepadButton btn)
    {
        int idx = btnIndex(btn);
        return idx >= 0 && idx < kButtonCount;
    }

    GamepadButton mapSdlButton(Uint8 sdlButton)
    {
        GamepadButton base = GamepadButton::Count;
        switch (sdlButton) {
        case SDL_CONTROLLER_BUTTON_A:
            base = GamepadButton::A;
            break;
        case SDL_CONTROLLER_BUTTON_B:
            base = GamepadButton::B;
            break;
        case SDL_CONTROLLER_BUTTON_X:
            base = GamepadButton::X;
            break;
        case SDL_CONTROLLER_BUTTON_Y:
            base = GamepadButton::Y;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            base = GamepadButton::DPadUp;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            base = GamepadButton::DPadDown;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            base = GamepadButton::DPadLeft;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            base = GamepadButton::DPadRight;
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            base = GamepadButton::LB;
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            base = GamepadButton::RB;
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:
            base = GamepadButton::L3;
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
            base = GamepadButton::R3;
            break;
        case SDL_CONTROLLER_BUTTON_START:
            base = GamepadButton::Start;
            break;
        case SDL_CONTROLLER_BUTTON_BACK:
            base = GamepadButton::Select;
            break;
        default:
            return GamepadButton::Count;
        }
        return gamepadRemapFaceButton(base, settings.handheld.abxy_swap);
    }

    GamepadButton mapAndroidScancode(SDL_Scancode scancode, bool* isAcBack)
    {
        if (isAcBack != nullptr) {
            *isAcBack = false;
        }

        if (scancode == SDL_SCANCODE_AC_BACK) {
            if (isAcBack != nullptr) {
                *isAcBack = true;
            }
            return GamepadButton::B;
        }

#if FALLOUT_TOUCH_ONLY
        switch (scancode) {
        case SDL_SCANCODE_UP:
            return GamepadButton::DPadUp;
        case SDL_SCANCODE_DOWN:
            return GamepadButton::DPadDown;
        case SDL_SCANCODE_LEFT:
            return GamepadButton::DPadLeft;
        case SDL_SCANCODE_RIGHT:
            return GamepadButton::DPadRight;
        case SDL_SCANCODE_SELECT:
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            return GamepadButton::A;
        case SDL_SCANCODE_ESCAPE:
            return GamepadButton::B;
        case SDL_SCANCODE_MENU:
            return GamepadButton::Start;
        default:
            break;
        }

        if (!SDL_IsTextInputActive()) {
            switch (scancode) {
            case SDL_SCANCODE_W:
                return GamepadButton::DPadUp;
            case SDL_SCANCODE_S:
                return GamepadButton::DPadDown;
            case SDL_SCANCODE_A:
                return GamepadButton::DPadLeft;
            case SDL_SCANCODE_D:
                return GamepadButton::DPadRight;
            case SDL_SCANCODE_SPACE:
            case SDL_SCANCODE_J:
                return GamepadButton::A;
            case SDL_SCANCODE_BACKSPACE:
            case SDL_SCANCODE_K:
                return GamepadButton::B;
            case SDL_SCANCODE_X:
            case SDL_SCANCODE_U:
                return GamepadButton::X;
            case SDL_SCANCODE_Y:
            case SDL_SCANCODE_I:
                return GamepadButton::Y;
            case SDL_SCANCODE_Q:
            case SDL_SCANCODE_LEFTBRACKET:
                return GamepadButton::LB;
            case SDL_SCANCODE_E:
            case SDL_SCANCODE_RIGHTBRACKET:
                return GamepadButton::RB;
            case SDL_SCANCODE_Z:
            case SDL_SCANCODE_LSHIFT:
                return GamepadButton::L3;
            case SDL_SCANCODE_C:
            case SDL_SCANCODE_RSHIFT:
                return GamepadButton::R3;
            case SDL_SCANCODE_TAB:
                return GamepadButton::Select;
            case SDL_SCANCODE_F1:
                return GamepadButton::Start;
            default:
                break;
            }
        }
        return GamepadButton::Count;
#else
        return GamepadButton::Count;
#endif
    }

    SDL_GameController* findControllerByInstanceId(SDL_JoystickID instanceId)
    {
        for (SDL_GameController* ctrl : gControllers) {
            SDL_Joystick* joy = SDL_GameControllerGetJoystick(ctrl);
            if (joy != nullptr && SDL_JoystickInstanceID(joy) == instanceId) {
                return ctrl;
            }
        }
        return nullptr;
    }

    void openControllerDevice(int deviceIndex)
    {
        if (!SDL_IsGameController(deviceIndex)) {
            return;
        }

        SDL_JoystickID instanceId = SDL_JoystickGetDeviceInstanceID(deviceIndex);
        if (instanceId >= 0 && findControllerByInstanceId(instanceId) != nullptr) {
            return;
        }

        SDL_GameController* ctrl = SDL_GameControllerOpen(deviceIndex);
        if (ctrl != nullptr) {
            gControllers.push_back(ctrl);
            if (gLastActiveController == nullptr) {
                gLastActiveController = ctrl;
            }
        }
    }

    void closeControllerInstance(SDL_JoystickID instanceId)
    {
        for (auto it = gControllers.begin(); it != gControllers.end(); ++it) {
            SDL_Joystick* joy = SDL_GameControllerGetJoystick(*it);
            if (joy != nullptr && SDL_JoystickInstanceID(joy) == instanceId) {
                if (gLastActiveController == *it) {
                    gLastActiveController = nullptr;
                }
                SDL_GameControllerClose(*it);
                gControllers.erase(it);
                break;
            }
        }

        if (gControllers.empty()) {
            gSdlButtonDown.fill(false);
            gRawAxes.fill(0);
        } else if (gLastActiveController == nullptr) {
            gLastActiveController = gControllers.front();
        }
    }

    void clearInputArrays()
    {
        gSdlButtonDown.fill(false);
        gRawAxes.fill(0);
        gKeyButtonDown.fill(false);
        gAcBackButtonDown = false;
        gKeyLtDown = false;
        gKeyRtDown = false;
        gLatchedPress.fill(false);
        gCurrentDown.fill(false);
        gPrevDown.fill(false);
        gJustPressed.fill(false);
        gJustReleased.fill(false);
        gRepeatPressed.fill(false);
        gPressStartMs.fill(0);
        gHeldMs.fill(0);
        gNextRepeatMs.fill(0);
    }

    void resetAllStates()
    {
        gGamepadActive = false;
        clearInputArrays();
    }

} // namespace

void gamepadInit()
{
    if (gInitialized) {
        return;
    }

    resetAllStates();

    if ((SDL_WasInit(SDL_INIT_GAMECONTROLLER) & SDL_INIT_GAMECONTROLLER) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) {
            gSubsystemOwned = true;
        }
    }

    SDL_GameControllerEventState(SDL_ENABLE);

    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        openControllerDevice(i);
    }

    gInitialized = true;
}

void gamepadExit()
{
    if (!gInitialized) {
        return;
    }

    for (SDL_GameController* ctrl : gControllers) {
        SDL_GameControllerClose(ctrl);
    }
    gControllers.clear();
    gLastActiveController = nullptr;

    if (gSubsystemOwned) {
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
        gSubsystemOwned = false;
    }

    resetAllStates();
    gInitialized = false;
}

bool gamepadHandleSdlEvent(const SDL_Event* event)
{
    if (event == nullptr) {
        return false;
    }

    switch (event->type) {
    case SDL_CONTROLLERDEVICEADDED:
        openControllerDevice(event->cdevice.which);
        return true;

    case SDL_CONTROLLERDEVICEREMOVED:
        closeControllerInstance(event->cdevice.which);
        return true;

    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP: {
        bool down = event->type == SDL_CONTROLLERBUTTONDOWN;
        if (event->cbutton.button < SDL_CONTROLLER_BUTTON_MAX) {
            gSdlButtonDown[event->cbutton.button] = down;
        }
        if (down) {
            gLastActiveController = findControllerByInstanceId(event->cbutton.which);
            gGamepadActive = true;
            GamepadButton mapped = mapSdlButton(event->cbutton.button);
            if (isValidButton(mapped)) {
                gLatchedPress[btnIndex(mapped)] = true;
            }
        }
        return true;
    }

    case SDL_CONTROLLERAXISMOTION: {
        if (event->caxis.axis < SDL_CONTROLLER_AXIS_MAX) {
            gRawAxes[event->caxis.axis] = event->caxis.value;
        }
        float lx = 0.0f;
        float ly = 0.0f;
        float rx = 0.0f;
        float ry = 0.0f;
        gamepadLeftStick(&lx, &ly);
        gamepadRightStick(&rx, &ry);
        if (std::hypot(lx, ly) >= kActivateStickThreshold
            || std::hypot(rx, ry) >= kActivateStickThreshold
            || gamepadLeftTrigger() >= kActivateTriggerThreshold
            || gamepadRightTrigger() >= kActivateTriggerThreshold) {
            gLastActiveController = findControllerByInstanceId(event->caxis.which);
            gGamepadActive = true;
        }
        return true;
    }

    case SDL_KEYDOWN:
    case SDL_KEYUP: {
        bool down = event->type == SDL_KEYUP ? false : true;
#if FALLOUT_TOUCH_ONLY
        if (event->key.keysym.scancode == SDL_SCANCODE_1 || event->key.keysym.scancode == SDL_SCANCODE_COMMA) {
            if (!down || !SDL_IsTextInputActive()) {
                gKeyLtDown = down;
                if (down) {
                    gGamepadActive = true;
                }
                return true;
            }
        }
        if (event->key.keysym.scancode == SDL_SCANCODE_3 || event->key.keysym.scancode == SDL_SCANCODE_PERIOD) {
            if (!down || !SDL_IsTextInputActive()) {
                gKeyRtDown = down;
                if (down) {
                    gGamepadActive = true;
                }
                return true;
            }
        }
#endif
        bool isAcBack = false;
        GamepadButton mapped = mapAndroidScancode(event->key.keysym.scancode, &isAcBack);
        if (!isValidButton(mapped)) {
            return false;
        }
        if (isAcBack) {
            // Only intercept AC_BACK as GamepadButton::B when gamepad mode is already
            // active (or releasing a press that started as GamepadButton::B), so
            // phone touch users keep normal Android system back navigation.
            if (down) {
                if (!gGamepadActive) {
                    return false;
                }
                gAcBackButtonDown = true;
                if (event->key.repeat == 0) {
                    gLatchedPress[btnIndex(GamepadButton::B)] = true;
                }
                return true;
            } else {
                if (!gAcBackButtonDown) {
                    return false;
                }
                gAcBackButtonDown = false;
                return true;
            }
        }

        gKeyButtonDown[btnIndex(mapped)] = down;
        if (down) {
            gGamepadActive = true;
            if (event->key.repeat == 0) {
                gLatchedPress[btnIndex(mapped)] = true;
            }
        }
        return true;
    }

    default:
        return false;
    }
}

void gamepadUpdateFrame(unsigned int nowMs)
{
    std::array<bool, kButtonCount> rawDown {};
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
        if (gSdlButtonDown[b]) {
            GamepadButton mapped = mapSdlButton(static_cast<Uint8>(b));
            if (isValidButton(mapped)) {
                rawDown[btnIndex(mapped)] = true;
            }
        }
    }

    for (int i = 0; i < kButtonCount; i++) {
        if (gKeyButtonDown[i]) {
            rawDown[i] = true;
        }
    }
    if (gAcBackButtonDown) {
        rawDown[btnIndex(GamepadButton::B)] = true;
    }

    for (int i = 0; i < kButtonCount; i++) {
        bool effectiveDown = rawDown[i] || gLatchedPress[i];
        gLatchedPress[i] = false;

        gCurrentDown[i] = effectiveDown;
        gJustPressed[i] = effectiveDown && !gPrevDown[i];
        gJustReleased[i] = !effectiveDown && gPrevDown[i];
        gPrevDown[i] = effectiveDown;

        gRepeatPressed[i] = false;
        if (gJustPressed[i]) {
            gPressStartMs[i] = nowMs;
            gHeldMs[i] = 0;
            gRepeatPressed[i] = true;
            gNextRepeatMs[i] = nowMs + kRepeatInitialDelayMs;
        } else if (effectiveDown) {
            gHeldMs[i] = nowMs >= gPressStartMs[i] ? nowMs - gPressStartMs[i] : 0;
            if (static_cast<int>(nowMs - gNextRepeatMs[i]) >= 0) {
                gRepeatPressed[i] = true;
                gNextRepeatMs[i] = nowMs + kRepeatIntervalMs;
            }
        } else {
            gHeldMs[i] = 0;
        }
    }
}

void gamepadResetState()
{
    clearInputArrays();
}

void gamepadNotifyTouchEvent()
{
    gGamepadActive = false;
}

bool gamepadIsConnected()
{
    for (SDL_GameController* ctrl : gControllers) {
        if (SDL_GameControllerGetAttached(ctrl)) {
            return true;
        }
    }
    return false;
}

bool gamepadIsActive()
{
    return gGamepadActive;
}

bool gamepadPressed(GamepadButton btn)
{
    return isValidButton(btn) && gCurrentDown[btnIndex(btn)];
}

bool gamepadJustPressed(GamepadButton btn)
{
    return isValidButton(btn) && gJustPressed[btnIndex(btn)];
}

bool gamepadJustReleased(GamepadButton btn)
{
    return isValidButton(btn) && gJustReleased[btnIndex(btn)];
}

bool gamepadRepeatPressed(GamepadButton btn)
{
    return isValidButton(btn) && gRepeatPressed[btnIndex(btn)];
}

unsigned int gamepadHeldMs(GamepadButton btn)
{
    return isValidButton(btn) ? gHeldMs[btnIndex(btn)] : 0;
}

void gamepadLeftStick(float* outX, float* outY)
{
    float x = 0.0f;
    float y = 0.0f;
    gamepadFilterStick(gRawAxes[SDL_CONTROLLER_AXIS_LEFTX], gRawAxes[SDL_CONTROLLER_AXIS_LEFTY], &x, &y);
    if (outX != nullptr) {
        *outX = x;
    }
    if (outY != nullptr) {
        *outY = y;
    }
}

void gamepadRightStick(float* outX, float* outY)
{
    float x = 0.0f;
    float y = 0.0f;
    gamepadFilterStick(gRawAxes[SDL_CONTROLLER_AXIS_RIGHTX], gRawAxes[SDL_CONTROLLER_AXIS_RIGHTY], &x, &y);
    if (outX != nullptr) {
        *outX = x;
    }
    if (outY != nullptr) {
        *outY = y;
    }
}

float gamepadLeftTrigger()
{
    return gKeyLtDown ? 1.0f : gamepadFilterTrigger(gRawAxes[SDL_CONTROLLER_AXIS_TRIGGERLEFT]);
}

float gamepadRightTrigger()
{
    return gKeyRtDown ? 1.0f : gamepadFilterTrigger(gRawAxes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
}

void gamepadRumble(float lowFreq, float highFreq, unsigned int durationMs)
{
    if (!settings.handheld.rumble || durationMs == 0) {
        return;
    }

    Uint16 low = static_cast<Uint16>(std::clamp(lowFreq, 0.0f, 1.0f) * 65535.0f);
    Uint16 high = static_cast<Uint16>(std::clamp(highFreq, 0.0f, 1.0f) * 65535.0f);

    if (gLastActiveController != nullptr && SDL_GameControllerGetAttached(gLastActiveController)) {
        SDL_GameControllerRumble(gLastActiveController, low, high, durationMs);
        return;
    }

    for (SDL_GameController* ctrl : gControllers) {
        if (SDL_GameControllerGetAttached(ctrl)) {
            SDL_GameControllerRumble(ctrl, low, high, durationMs);
            break;
        }
    }
}

std::u32string gamepadHintLabel(GamepadHintButton btn)
{
    bool switchStyle = settings.handheld.button_style == 1;
    bool flippedFace = switchStyle != settings.handheld.abxy_swap;

    switch (btn) {
    case GamepadHintButton::A:
        return flippedFace ? U"[B]" : U"[A]";
    case GamepadHintButton::B:
        return flippedFace ? U"[A]" : U"[B]";
    case GamepadHintButton::X:
        return flippedFace ? U"[Y]" : U"[X]";
    case GamepadHintButton::Y:
        return flippedFace ? U"[X]" : U"[Y]";
    case GamepadHintButton::LB:
        return switchStyle ? U"[L]" : U"[LB]";
    case GamepadHintButton::RB:
        return switchStyle ? U"[R]" : U"[RB]";
    case GamepadHintButton::LT:
        return switchStyle ? U"[ZL]" : U"[LT]";
    case GamepadHintButton::RT:
        return switchStyle ? U"[ZR]" : U"[RT]";
    case GamepadHintButton::LeftStick:
        return U"[LS]";
    case GamepadHintButton::RightStick:
        return U"[RS]";
    case GamepadHintButton::DPad:
        return U"[D-Pad]";
    case GamepadHintButton::Start:
        return switchStyle ? U"[+]" : U"[Start]";
    case GamepadHintButton::Select:
        return switchStyle ? U"[-]" : U"[Select]";
    default:
        return U"";
    }
}

} // namespace fallout
