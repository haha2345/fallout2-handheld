#include "gamepad_input.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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
    constexpr unsigned int kControllerMirrorWindowMs = 250;
    constexpr unsigned int kUiButtonBounceGuardMs = 150;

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

    std::array<bool, kButtonCount> gUiCurrentDown {};
    std::array<bool, kButtonCount> gUiPrevDown {};
    std::array<bool, kButtonCount> gUiJustPressed {};
    std::array<bool, kButtonCount> gUiJustReleased {};
    std::array<bool, kButtonCount> gUiRepeatPressed {};
    std::array<unsigned int, kButtonCount> gUiPressStartMs {};
    std::array<unsigned int, kButtonCount> gUiHeldMs {};
    std::array<unsigned int, kButtonCount> gUiNextRepeatMs {};

    std::array<bool, kButtonCount> gRawPhysDown {};
    std::array<bool, kButtonCount> gPrevRawPhysDown {};
    std::array<bool, kButtonCount> gHardwareButtonDown {};
    std::array<bool, kButtonCount> gSuppressedPhysUntilRelease {};
    unsigned int gLastControllerAnyEventMs = 0;
    bool gHasControllerEvent = false;
    std::array<unsigned int, kButtonCount> gLastControllerBtnMs {};
    std::array<bool, kButtonCount> gHasControllerBtnEvent {};
    std::array<unsigned int, kButtonCount> gSuppressedBounceUntilMs {};
    bool gListeningForRebind = false;
    GamepadButton gCapturedRebindButton = GamepadButton::Count;

    std::string gCachedRemapSpec;
    GamepadRemapTable gRemapTable {};
    bool gRemapInitialized = false;

    void syncCustomRemapTable()
    {
        if (gRemapInitialized && gCachedRemapSpec == settings.handheld.gamepad_remap) {
            return;
        }
        gRemapInitialized = true;
        gCachedRemapSpec = settings.handheld.gamepad_remap;
        gamepadParseRemapSpec(gCachedRemapSpec.c_str(), &gRemapTable);
    }

    int btnIndex(GamepadButton btn)
    {
        return static_cast<int>(btn);
    }

    bool isValidButton(GamepadButton btn)
    {
        int idx = btnIndex(btn);
        return idx >= 0 && idx < kButtonCount;
    }

    bool isDpadButton(GamepadButton btn)
    {
        return btn == GamepadButton::DPadUp
            || btn == GamepadButton::DPadDown
            || btn == GamepadButton::DPadLeft
            || btn == GamepadButton::DPadRight;
    }

    bool isRebindableButton(GamepadButton btn)
    {
        return isValidButton(btn) && !isDpadButton(btn);
    }

    GamepadButton mapSdlButton(Uint8 sdlButton);

    bool isControllerButtonDownForLogical(GamepadButton btn)
    {
        if (!isValidButton(btn)) {
            return false;
        }
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
            if (gSdlButtonDown[b] && mapSdlButton(static_cast<Uint8>(b)) == btn) {
                return true;
            }
        }
        return false;
    }

    bool shouldIgnoreMirroredControllerKey(GamepadButton mapped, unsigned int nowMs)
    {
        if (!gamepadIsConnected() || !isValidButton(mapped)) {
            return false;
        }
        if (isControllerButtonDownForLogical(mapped)) {
            return true;
        }
        int idx = btnIndex(mapped);
        if (gHasControllerBtnEvent[idx]
            && nowMs >= gLastControllerBtnMs[idx]
            && (nowMs - gLastControllerBtnMs[idx]) < kControllerMirrorWindowMs) {
            return true;
        }
        if (gHasControllerEvent
            && nowMs >= gLastControllerAnyEventMs
            && (nowMs - gLastControllerAnyEventMs) < kControllerMirrorWindowMs) {
            return true;
        }
        return false;
    }

    void suppressCurrentlyHeldPhysicalButtons()
    {
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
            if (gSdlButtonDown[b]) {
                GamepadButton mapped = mapSdlButton(static_cast<Uint8>(b));
                if (isValidButton(mapped)) {
                    gSuppressedPhysUntilRelease[btnIndex(mapped)] = true;
                }
            }
        }
        for (int phys = 0; phys < kButtonCount; phys++) {
            if (gKeyButtonDown[phys] || gLatchedPress[phys]) {
                gSuppressedPhysUntilRelease[phys] = true;
            }
        }
        if (gAcBackButtonDown) {
            gSuppressedPhysUntilRelease[btnIndex(GamepadButton::B)] = true;
        }
    }

    GamepadButton mapSdlButtonBase(Uint8 sdlButton)
    {
        switch (sdlButton) {
        case SDL_CONTROLLER_BUTTON_A:
            return GamepadButton::A;
        case SDL_CONTROLLER_BUTTON_B:
            return GamepadButton::B;
        case SDL_CONTROLLER_BUTTON_X:
            return GamepadButton::X;
        case SDL_CONTROLLER_BUTTON_Y:
            return GamepadButton::Y;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            return GamepadButton::DPadUp;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            return GamepadButton::DPadDown;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            return GamepadButton::DPadLeft;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            return GamepadButton::DPadRight;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            return GamepadButton::LB;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            return GamepadButton::RB;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:
            return GamepadButton::L3;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
            return GamepadButton::R3;
        case SDL_CONTROLLER_BUTTON_START:
            return GamepadButton::Start;
        case SDL_CONTROLLER_BUTTON_BACK:
            return GamepadButton::Select;
        default:
            return GamepadButton::Count;
        }
    }

    GamepadButton mapSdlButton(Uint8 sdlButton)
    {
        GamepadButton base = mapSdlButtonBase(sdlButton);
        if (!isValidButton(base)) {
            return GamepadButton::Count;
        }
        return gamepadRemapFaceButton(base, settings.handheld.abxy_swap);
    }

    GamepadButton mapAndroidScancode(SDL_Scancode scancode, bool allowWhenTextInputActive, bool* isAcBack)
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

        if (allowWhenTextInputActive || !SDL_IsTextInputActive()) {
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
        (void)allowWhenTextInputActive;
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

        // Recompute button/axis state across remaining controllers so unplugging
        // one device in a multi-controller setup never leaves buttons or sticks stuck.
        gSdlButtonDown.fill(false);
        gRawAxes.fill(0);
        for (SDL_GameController* ctrl : gControllers) {
            if (ctrl == nullptr || !SDL_GameControllerGetAttached(ctrl)) {
                continue;
            }
            for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
                if (SDL_GameControllerGetButton(ctrl, static_cast<SDL_GameControllerButton>(b)) != 0) {
                    gSdlButtonDown[b] = true;
                }
            }
            for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; a++) {
                Sint16 val = SDL_GameControllerGetAxis(ctrl, static_cast<SDL_GameControllerAxis>(a));
                if (std::abs(static_cast<int>(val)) > std::abs(static_cast<int>(gRawAxes[a]))) {
                    gRawAxes[a] = val;
                }
            }
        }
        if (!gControllers.empty() && gLastActiveController == nullptr) {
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
        gUiCurrentDown.fill(false);
        gUiPrevDown.fill(false);
        gUiJustPressed.fill(false);
        gUiJustReleased.fill(false);
        gUiRepeatPressed.fill(false);
        gUiPressStartMs.fill(0);
        gUiHeldMs.fill(0);
        gUiNextRepeatMs.fill(0);
        gRawPhysDown.fill(false);
        gPrevRawPhysDown.fill(false);
        gHardwareButtonDown.fill(false);
        gSuppressedPhysUntilRelease.fill(false);
        gLastControllerAnyEventMs = 0;
        gHasControllerEvent = false;
        gLastControllerBtnMs.fill(0);
        gHasControllerBtnEvent.fill(false);
        gSuppressedBounceUntilMs.fill(0);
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
        unsigned int nowMs = SDL_GetTicks();
        gLastControllerAnyEventMs = nowMs;
        gHasControllerEvent = true;
        if (event->cbutton.button < SDL_CONTROLLER_BUTTON_MAX) {
            gSdlButtonDown[event->cbutton.button] = down;
        }
        GamepadButton mapped = mapSdlButton(event->cbutton.button);
        if (isValidButton(mapped)) {
            gLastControllerBtnMs[btnIndex(mapped)] = nowMs;
            gHasControllerBtnEvent[btnIndex(mapped)] = true;
        }
        if (down) {
            // Only a button the game actually maps switches to gamepad mode
            // (and fades the touch HUD): on Switch the driver also reports
            // unmapped buttons (Guide / MISC1 / Capture), and those must not
            // hide the touch controls the player is still using.
            if (isValidButton(mapped)) {
                gLastActiveController = findControllerByInstanceId(event->cbutton.which);
                gGamepadActive = true;
                gLatchedPress[btnIndex(mapped)] = true;
            }
        } else {
            if (isValidButton(mapped)) {
                int idx = btnIndex(mapped);
                bool bounceActive = gSuppressedBounceUntilMs[idx] != 0
                    && static_cast<int>(gSuppressedBounceUntilMs[idx] - nowMs) > 0;
                if (!bounceActive) {
                    gSuppressedPhysUntilRelease[idx] = false;
                }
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
            if (!SDL_IsTextInputActive() || (!down && gKeyLtDown)) {
                gKeyLtDown = down;
                if (down) {
                    gGamepadActive = true;
                }
                return true;
            }
        }
        if (event->key.keysym.scancode == SDL_SCANCODE_3 || event->key.keysym.scancode == SDL_SCANCODE_PERIOD) {
            if (!SDL_IsTextInputActive() || (!down && gKeyRtDown)) {
                gKeyRtDown = down;
                if (down) {
                    gGamepadActive = true;
                }
                return true;
            }
        }
#endif
        bool isAcBack = false;
        // Allow KEYUP through even if text input activated while a key was held
        // so `gKeyButtonDown` never gets stuck on release.
        GamepadButton mapped = mapAndroidScancode(event->key.keysym.scancode, !down, &isAcBack);
        if (!isValidButton(mapped)) {
            return false;
        }
        if (!down && !isAcBack && SDL_IsTextInputActive() && !gKeyButtonDown[btnIndex(mapped)]) {
            return false;
        }
        unsigned int nowMs = SDL_GetTicks();
        bool heldByKey = isAcBack ? gAcBackButtonDown : gKeyButtonDown[btnIndex(mapped)];
        if ((down || !heldByKey) && shouldIgnoreMirroredControllerKey(mapped, nowMs)) {
            return true;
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
                int idxB = btnIndex(GamepadButton::B);
                bool bounceActive = gSuppressedBounceUntilMs[idxB] != 0
                    && static_cast<int>(gSuppressedBounceUntilMs[idxB] - nowMs) > 0;
                if (!bounceActive) {
                    gSuppressedPhysUntilRelease[idxB] = false;
                }
                return true;
            }
        }

        gKeyButtonDown[btnIndex(mapped)] = down;
        if (down) {
            gGamepadActive = true;
            if (event->key.repeat == 0) {
                gLatchedPress[btnIndex(mapped)] = true;
            }
        } else {
            int idx = btnIndex(mapped);
            bool bounceActive = gSuppressedBounceUntilMs[idx] != 0
                && static_cast<int>(gSuppressedBounceUntilMs[idx] - nowMs) > 0;
            if (!bounceActive) {
                gSuppressedPhysUntilRelease[idx] = false;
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
    syncCustomRemapTable();

    std::array<bool, kButtonCount> physDown {};
    std::array<bool, kButtonCount> hwDown {};
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
        if (gSdlButtonDown[b]) {
            GamepadButton base = mapSdlButtonBase(static_cast<Uint8>(b));
            if (isValidButton(base)) {
                hwDown[btnIndex(base)] = true;
                GamepadButton mapped = gamepadRemapFaceButton(base, settings.handheld.abxy_swap);
                if (isValidButton(mapped)) {
                    physDown[btnIndex(mapped)] = true;
                }
            }
        }
    }

    for (int i = 0; i < kButtonCount; i++) {
        if (gKeyButtonDown[i]) {
            physDown[i] = true;
            hwDown[i] = true;
        }
    }
    if (gAcBackButtonDown) {
        physDown[btnIndex(GamepadButton::B)] = true;
        hwDown[btnIndex(GamepadButton::B)] = true;
    }
    gHardwareButtonDown = hwDown;

    for (int phys = 0; phys < kButtonCount; phys++) {
        bool downNow = physDown[phys] || gLatchedPress[phys];
        gLatchedPress[phys] = false;
        if (!downNow) {
            gSuppressedPhysUntilRelease[phys] = false;
        }
        if (gSuppressedBounceUntilMs[phys] != 0
            && static_cast<int>(gSuppressedBounceUntilMs[phys] - nowMs) <= 0) {
            gSuppressedBounceUntilMs[phys] = 0;
        }
        GamepadButton physBtn = static_cast<GamepadButton>(phys);
        if (gListeningForRebind
            && !isValidButton(gCapturedRebindButton)
            && downNow
            && !gPrevRawPhysDown[phys]
            && isRebindableButton(physBtn)) {
            // Ignore D-Pad directions so UI navigation cannot be accidentally
            // rebound onto invisible/unlisted rows.
            gCapturedRebindButton = physBtn;
        }
        gRawPhysDown[phys] = downNow;
        gPrevRawPhysDown[phys] = downNow;
    }

    if (gListeningForRebind) {
        // Suppress logical button dispatch while capturing a keybind so B/Start won't close settings.
        gCurrentDown.fill(false);
        gJustPressed.fill(false);
        gJustReleased.fill(false);
        gRepeatPressed.fill(false);
        gPrevDown.fill(false);
        gHeldMs.fill(0);
        gUiCurrentDown.fill(false);
        gUiJustPressed.fill(false);
        gUiJustReleased.fill(false);
        gUiRepeatPressed.fill(false);
        gUiPrevDown.fill(false);
        gUiHeldMs.fill(0);
        return;
    }

    auto updateButtonTrack = [&](int idx, int phys,
                                 std::array<bool, kButtonCount>& curDown,
                                 std::array<bool, kButtonCount>& prevDown,
                                 std::array<bool, kButtonCount>& justPressed,
                                 std::array<bool, kButtonCount>& justReleased,
                                 std::array<bool, kButtonCount>& repeatPressed,
                                 std::array<unsigned int, kButtonCount>& pressStartMs,
                                 std::array<unsigned int, kButtonCount>& heldMs,
                                 std::array<unsigned int, kButtonCount>& nextRepeatMs) {
        bool bounceBlocked = (phys >= 0 && phys < kButtonCount)
            && gSuppressedBounceUntilMs[phys] != 0
            && static_cast<int>(gSuppressedBounceUntilMs[phys] - nowMs) > 0;
        bool effectiveDown = (phys >= 0 && phys < kButtonCount)
            ? (gRawPhysDown[phys] && !gSuppressedPhysUntilRelease[phys] && !bounceBlocked)
            : false;

        curDown[idx] = effectiveDown;
        justPressed[idx] = effectiveDown && !prevDown[idx];
        justReleased[idx] = !effectiveDown && prevDown[idx];
        prevDown[idx] = effectiveDown;

        repeatPressed[idx] = false;
        if (justPressed[idx]) {
            pressStartMs[idx] = nowMs;
            heldMs[idx] = 0;
            repeatPressed[idx] = true;
            nextRepeatMs[idx] = nowMs + kRepeatInitialDelayMs;
        } else if (effectiveDown) {
            heldMs[idx] = nowMs >= pressStartMs[idx] ? nowMs - pressStartMs[idx] : 0;
            if (static_cast<int>(nowMs - nextRepeatMs[idx]) >= 0) {
                repeatPressed[idx] = true;
                nextRepeatMs[idx] = nowMs + kRepeatIntervalMs;
            }
        } else {
            heldMs[idx] = 0;
        }
    };

    for (int i = 0; i < kButtonCount; i++) {
        GamepadButton gameplaySrc = gamepadResolveGameplayActionSource(static_cast<GamepadButton>(i), gRemapTable);
        updateButtonTrack(i, btnIndex(gameplaySrc),
            gCurrentDown, gPrevDown, gJustPressed, gJustReleased,
            gRepeatPressed, gPressStartMs, gHeldMs, gNextRepeatMs);

        GamepadButton uiSrc = gamepadResolveUiActionSource(static_cast<GamepadButton>(i));
        updateButtonTrack(i, btnIndex(uiSrc),
            gUiCurrentDown, gUiPrevDown, gUiJustPressed, gUiJustReleased,
            gUiRepeatPressed, gUiPressStartMs, gUiHeldMs, gUiNextRepeatMs);
    }
}

void gamepadResetState()
{
    clearInputArrays();
}

void gamepadSuppressHeldButtons()
{
    suppressCurrentlyHeldPhysicalButtons();

    const unsigned int nowMs = SDL_GetTicks();
    auto isInvolved = [&](int idx) -> bool {
        return gSuppressedPhysUntilRelease[idx]
            || gRawPhysDown[idx]
            || gCurrentDown[idx]
            || gUiCurrentDown[idx]
            || gJustPressed[idx]
            || gUiJustPressed[idx]
            || gJustReleased[idx]
            || gUiJustReleased[idx]
            || gLatchedPress[idx];
    };

    const int idxA = btnIndex(GamepadButton::A);
    const int idxB = btnIndex(GamepadButton::B);
    const bool abInvolved = isInvolved(idxA) || isInvolved(idxB);

    for (int phys = 0; phys < kButtonCount; phys++) {
        if (isInvolved(phys)) {
            if (gRawPhysDown[phys]) {
                gSuppressedPhysUntilRelease[phys] = true;
            }
            gSuppressedBounceUntilMs[phys] = nowMs + kUiButtonBounceGuardMs;
        }
    }

    // Preserve RP4 Pro A/B cross-talk bounce guard ONLY when A or B actually triggered
    // the UI transition, so LB/RB/touch tab switches never block a fresh first A press.
    if (abInvolved) {
        gSuppressedBounceUntilMs[idxA] = nowMs + kUiButtonBounceGuardMs;
        gSuppressedBounceUntilMs[idxB] = nowMs + kUiButtonBounceGuardMs;
    }

    gLatchedPress.fill(false);
    gCurrentDown.fill(false);
    gPrevDown.fill(false);
    gJustPressed.fill(false);
    gJustReleased.fill(false);
    gRepeatPressed.fill(false);

    gUiCurrentDown.fill(false);
    gUiPrevDown.fill(false);
    gUiJustPressed.fill(false);
    gUiJustReleased.fill(false);
    gUiRepeatPressed.fill(false);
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

bool gamepadUiPressed(GamepadButton btn)
{
    return isValidButton(btn) && gUiCurrentDown[btnIndex(btn)];
}

bool gamepadUiJustPressed(GamepadButton btn)
{
    return isValidButton(btn) && gUiJustPressed[btnIndex(btn)];
}

bool gamepadUiJustReleased(GamepadButton btn)
{
    return isValidButton(btn) && gUiJustReleased[btnIndex(btn)];
}

bool gamepadUiRepeatPressed(GamepadButton btn)
{
    return isValidButton(btn) && gUiRepeatPressed[btnIndex(btn)];
}

unsigned int gamepadUiHeldMs(GamepadButton btn)
{
    return isValidButton(btn) ? gUiHeldMs[btnIndex(btn)] : 0;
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

    // Switch (and some USB pads) report no rumble support: skip the call
    // instead of issuing a request the driver rejects every time.
    if (gLastActiveController != nullptr && SDL_GameControllerGetAttached(gLastActiveController)
        && SDL_GameControllerHasRumble(gLastActiveController)) {
        SDL_GameControllerRumble(gLastActiveController, low, high, durationMs);
        return;
    }

    for (SDL_GameController* ctrl : gControllers) {
        if (SDL_GameControllerGetAttached(ctrl) && SDL_GameControllerHasRumble(ctrl)) {
            SDL_GameControllerRumble(ctrl, low, high, durationMs);
            break;
        }
    }
}

std::u32string gamepadPhysicalLabel(GamepadButton physicalBtn)
{
    bool switchStyle = settings.handheld.button_style == 1;
    bool flippedFace = switchStyle != settings.handheld.abxy_swap;

    switch (physicalBtn) {
    case GamepadButton::A:
        return flippedFace ? U"[B]" : U"[A]";
    case GamepadButton::B:
        return flippedFace ? U"[A]" : U"[B]";
    case GamepadButton::X:
        return flippedFace ? U"[Y]" : U"[X]";
    case GamepadButton::Y:
        return flippedFace ? U"[X]" : U"[Y]";
    case GamepadButton::DPadUp:
        return U"[D-Up]";
    case GamepadButton::DPadDown:
        return U"[D-Down]";
    case GamepadButton::DPadLeft:
        return U"[D-Left]";
    case GamepadButton::DPadRight:
        return U"[D-Right]";
    case GamepadButton::LB:
        return switchStyle ? U"[L]" : U"[LB]";
    case GamepadButton::RB:
        return switchStyle ? U"[R]" : U"[RB]";
    case GamepadButton::L3:
        return U"[L3]";
    case GamepadButton::R3:
        return U"[R3]";
    case GamepadButton::Start:
        return switchStyle ? U"[+]" : U"[Start]";
    case GamepadButton::Select:
        return switchStyle ? U"[-]" : U"[Select]";
    default:
        return U"[?]";
    }
}

GamepadButton gamepadGetBoundPhysical(GamepadButton logicalAction)
{
    syncCustomRemapTable();
    if (!isValidButton(logicalAction)) {
        return GamepadButton::Count;
    }
    return static_cast<GamepadButton>(gRemapTable.physForAction[btnIndex(logicalAction)]);
}

void gamepadBindActionToPhysical(GamepadButton logicalAction, GamepadButton physicalBtn)
{
    syncCustomRemapTable();
    if (!isRebindableButton(logicalAction) || !isRebindableButton(physicalBtn)) {
        return;
    }
    int targetAction = btnIndex(logicalAction);
    int newPhys = btnIndex(physicalBtn);
    int oldPhys = gRemapTable.physForAction[targetAction];
    if (oldPhys == newPhys) {
        return;
    }
    int conflictingAction = gRemapTable.actionForPhys[newPhys];
    gRemapTable.physForAction[targetAction] = newPhys;
    gRemapTable.actionForPhys[newPhys] = targetAction;
    if (conflictingAction >= 0 && conflictingAction < kButtonCount) {
        gRemapTable.physForAction[conflictingAction] = oldPhys;
        gRemapTable.actionForPhys[oldPhys] = conflictingAction;
    }
    settings.handheld.gamepad_remap = gamepadSerializeRemapTable(gRemapTable);
    gCachedRemapSpec = settings.handheld.gamepad_remap;
    settingsSave();
}

void gamepadResetBindings()
{
    gamepadRemapSetIdentity(&gRemapTable);
    settings.handheld.gamepad_remap.clear();
    gCachedRemapSpec.clear();
    gRemapInitialized = true;
    settingsSave();
}

bool gamepadHasCustomBindings()
{
    syncCustomRemapTable();
    for (int i = 0; i < kButtonCount; i++) {
        if (gRemapTable.physForAction[i] != i) {
            return true;
        }
    }
    return false;
}

bool gamepadRawPhysicalPressed(GamepadButton physicalBtn)
{
    return isValidButton(physicalBtn) && gRawPhysDown[btnIndex(physicalBtn)];
}

bool gamepadHardwareButtonPressed(GamepadButton hardwarePos)
{
    return isValidButton(hardwarePos) && gHardwareButtonDown[btnIndex(hardwarePos)];
}

void gamepadSetListeningForRebind(bool listening)
{
    if (gListeningForRebind && !listening) {
        suppressCurrentlyHeldPhysicalButtons();
    }
    gListeningForRebind = listening;
    gCapturedRebindButton = GamepadButton::Count;
}

bool gamepadIsListeningForRebind()
{
    return gListeningForRebind;
}

GamepadButton gamepadPollRebindCapturedButton()
{
    GamepadButton captured = gCapturedRebindButton;
    if (isValidButton(captured)) {
        suppressCurrentlyHeldPhysicalButtons();
        gCapturedRebindButton = GamepadButton::Count;
        gListeningForRebind = false;
    }
    return captured;
}

std::u32string gamepadUiHintLabel(GamepadHintButton btn)
{
    switch (btn) {
    case GamepadHintButton::A:
        return gamepadPhysicalLabel(GamepadButton::A);
    case GamepadHintButton::B:
        return gamepadPhysicalLabel(GamepadButton::B);
    case GamepadHintButton::X:
        return gamepadPhysicalLabel(GamepadButton::X);
    case GamepadHintButton::Y:
        return gamepadPhysicalLabel(GamepadButton::Y);
    case GamepadHintButton::LB:
        return gamepadPhysicalLabel(GamepadButton::LB);
    case GamepadHintButton::RB:
        return gamepadPhysicalLabel(GamepadButton::RB);
    default:
        return gamepadHintLabel(btn);
    }
}

std::u32string gamepadHintLabel(GamepadHintButton btn)
{
    syncCustomRemapTable();
    bool switchStyle = settings.handheld.button_style == 1;

    switch (btn) {
    case GamepadHintButton::A:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::A));
    case GamepadHintButton::B:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::B));
    case GamepadHintButton::X:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::X));
    case GamepadHintButton::Y:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::Y));
    case GamepadHintButton::LB:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::LB));
    case GamepadHintButton::RB:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::RB));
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
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::Start));
    case GamepadHintButton::Select:
        return gamepadPhysicalLabel(gamepadGetBoundPhysical(GamepadButton::Select));
    default:
        return U"";
    }
}

} // namespace fallout
