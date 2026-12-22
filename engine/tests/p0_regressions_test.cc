#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>

#include "gamepad_input.h"
#include "settings.h"
#include "sfall_ext.h"

#if defined(__SANITIZE_ADDRESS__)
extern "C" const char* __lsan_default_suppressions()
{
    return "leak:SDL_DBus_Init_Spinlocked\nleak:libdbus\n";
}
#endif

namespace fallout {

Settings settings {};

bool settingsSave()
{
    return true;
}

} // namespace fallout

namespace {

using namespace fallout;

#define CHECK(expr)                                                                   \
    do {                                                                              \
        if (!(expr)) {                                                                \
            fprintf(stderr, "p0_regressions_test:%d: FAILED: %s\n", __LINE__, #expr); \
            return EXIT_FAILURE;                                                      \
        }                                                                             \
    } while (0)

SDL_Event makeControllerBtn(SDL_JoystickID which, Uint8 button, bool down)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
    ev.cbutton.which = which;
    ev.cbutton.button = button;
    ev.cbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
    return ev;
}

SDL_Event makeKeyEvent(SDL_Scancode scancode, bool down, Uint8 repeat = 0)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.keysym.scancode = scancode;
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.repeat = repeat;
    return ev;
}

} // namespace

int main()
{
    // 1. QolSettings::walk_when_sneaking defaults to true for touch/handheld builds.
    CHECK(settings.qol.walk_when_sneaking);

    // 2. sfall_ext mods_order.txt comment parsing & incompatible x86 mod filtering.
    {
        std::string entry;
        CHECK(sfallParseModOrderLine("  D_car.dat  # trailing comment", &entry));
        CHECK(entry == "D_car.dat");

        CHECK(sfallParseModOrderLine("rpu.dat ; inline comment", &entry));
        CHECK(entry == "rpu.dat");

        CHECK(!sfallParseModOrderLine("  ;InventoryFilter.dat", &entry));
        CHECK(entry.empty());

        CHECK(!sfallParseModOrderLine("   # full line comment  \r\n", &entry));
        CHECK(entry.empty());

        CHECK(sfallIsIncompatibleX86Mod("InventoryFilter.dat"));
        CHECK(sfallIsIncompatibleX86Mod("mods\\inventoryfilter.dat"));
        CHECK(sfallIsIncompatibleX86Mod("F2MechanicsMiniRework.dat"));
        CHECK(sfallIsIncompatibleX86Mod("mods/f2mechanicsminirework.DAT"));
        CHECK(!sfallIsIncompatibleX86Mod("rpu.dat"));
        CHECK(!sfallIsIncompatibleX86Mod("fo2tweaks.dat"));
        CHECK(!sfallIsIncompatibleX86Mod("zz_hf162d_handheld_fix.dat"));
    }

    // 3. Gamepad dual-channel deduplication & modal transition suppression.
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    CHECK(SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) == 0);

    int virtualIdx = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 2, 16, 0);
    CHECK(virtualIdx >= 0);

    SDL_JoystickID instanceId = SDL_JoystickGetDeviceInstanceID(virtualIdx);
    CHECK(instanceId >= 0);

    gamepadInit();
    if (!gamepadIsConnected()) {
        SDL_Event added;
        SDL_zero(added);
        added.type = SDL_CONTROLLERDEVICEADDED;
        added.cdevice.which = virtualIdx;
        gamepadHandleSdlEvent(&added);
    }
    CHECK(gamepadIsConnected());

    unsigned int t = 1000;
    settings.handheld.abxy_swap = false;

    // 3a. RP4 Pro A + mirrored RETURN keycode deduplication (< 250 ms).
    {
        SDL_Event aDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_A, true);
        SDL_Event aUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_A, false);
        SDL_Event retDown = makeKeyEvent(SDL_SCANCODE_RETURN, true);
        SDL_Event retUp = makeKeyEvent(SDL_SCANCODE_RETURN, false);

        gamepadHandleSdlEvent(&aDown);
        gamepadUpdateFrame(t);
        CHECK(gamepadUiJustPressed(GamepadButton::A));

        t += 16;
        gamepadHandleSdlEvent(&aUp);
        gamepadUpdateFrame(t);
        CHECK(!gamepadUiJustPressed(GamepadButton::A));

        t += 16;
        // Mirrored Android RETURN arriving within 250 ms must be ignored.
        gamepadHandleSdlEvent(&retDown);
        gamepadHandleSdlEvent(&retUp);
        gamepadUpdateFrame(t);
        CHECK(!gamepadUiJustPressed(GamepadButton::A));
    }

    // 3b. RP4 Pro B + mirrored AC_BACK / ESCAPE deduplication (< 250 ms).
    {
        t += 400;
        gamepadUpdateFrame(t);

        SDL_Event bDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_B, true);
        SDL_Event bUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_B, false);
        SDL_Event backDown = makeKeyEvent(SDL_SCANCODE_AC_BACK, true);
        SDL_Event backUp = makeKeyEvent(SDL_SCANCODE_AC_BACK, false);
        SDL_Event escDown = makeKeyEvent(SDL_SCANCODE_ESCAPE, true);
        SDL_Event escUp = makeKeyEvent(SDL_SCANCODE_ESCAPE, false);

        gamepadHandleSdlEvent(&bDown);
        gamepadUpdateFrame(t);
        CHECK(gamepadUiJustPressed(GamepadButton::B));

        t += 16;
        gamepadHandleSdlEvent(&bUp);
        gamepadHandleSdlEvent(&backDown);
        gamepadHandleSdlEvent(&backUp);
        gamepadHandleSdlEvent(&escDown);
        gamepadHandleSdlEvent(&escUp);
        gamepadUpdateFrame(t);
        CHECK(!gamepadUiJustPressed(GamepadButton::B));
    }

    // 3c. Modal transition guard: pressing B -> gamepadSuppressHeldButtons() suppresses
    //     held/late bounce until physically released & past guard, while D-Pad still works.
    {
        t += 400;
        gamepadUpdateFrame(t);

        SDL_Event bDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_B, true);
        gamepadHandleSdlEvent(&bDown);
        gamepadUpdateFrame(t);
        CHECK(gamepadUiJustPressed(GamepadButton::B));

        // Modal closes on B press while physical B is still held or releasing.
        gamepadSuppressHeldButtons();

        t += 16;
        gamepadUpdateFrame(t);
        CHECK(!gamepadUiPressed(GamepadButton::B));
        CHECK(!gamepadUiJustPressed(GamepadButton::B));

        // Even if a mirrored ESCAPE arrives while guard is active, B stays suppressed.
        SDL_Event escDown = makeKeyEvent(SDL_SCANCODE_ESCAPE, true);
        SDL_Event escUp = makeKeyEvent(SDL_SCANCODE_ESCAPE, false);
        gamepadHandleSdlEvent(&escDown);
        gamepadHandleSdlEvent(&escUp);
        t += 16;
        gamepadUpdateFrame(t);
        CHECK(!gamepadUiJustPressed(GamepadButton::B));

        // D-Pad navigation is NOT blocked after gamepadSuppressHeldButtons().
        SDL_Event dpadDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_DPAD_DOWN, true);
        SDL_Event dpadUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_DPAD_DOWN, false);
        gamepadHandleSdlEvent(&dpadDown);
        t += 16;
        gamepadUpdateFrame(t);
        CHECK(gamepadUiJustPressed(GamepadButton::DPadDown));
        gamepadHandleSdlEvent(&dpadUp);
        t += 16;
        gamepadUpdateFrame(t);

        // Wait past 150 ms transition guard, release physical B, then press B again: works cleanly.
        SDL_Delay(180);
        t += 180;
        SDL_Event bUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_B, false);
        gamepadHandleSdlEvent(&bUp);
        gamepadUpdateFrame(t);
        CHECK(!gamepadUiJustPressed(GamepadButton::B));

        t += 16;
        gamepadHandleSdlEvent(&bDown);
        gamepadUpdateFrame(t);
        CHECK(gamepadUiJustPressed(GamepadButton::B));

        t += 16;
        gamepadHandleSdlEvent(&bUp);
        gamepadUpdateFrame(t);
    }

    // 3d. Fresh A bounce right after B exits a modal (even after physical B is released):
    //     within 150ms kUiTransitionGuardMs, a stray A or B tap must be suppressed.
    {
        SDL_Delay(180);
        t = SDL_GetTicks();
        gamepadUpdateFrame(t);

        SDL_Event bDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_B, true);
        SDL_Event bUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_B, false);
        gamepadHandleSdlEvent(&bDown);
        gamepadHandleSdlEvent(&bUp);
        gamepadUpdateFrame(SDL_GetTicks());
        CHECK(gamepadUiJustPressed(GamepadButton::B));

        // Modal closes cleanly on B, activating the 150ms transition guard.
        gamepadSuppressHeldButtons();

        // ~20ms later (< 150ms guard), stray dual-channel A + RETURN arrives: must be ignored!
        SDL_Delay(20);
        SDL_Event aDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_A, true);
        SDL_Event aUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_A, false);
        SDL_Event retDown = makeKeyEvent(SDL_SCANCODE_RETURN, true);
        SDL_Event retUp = makeKeyEvent(SDL_SCANCODE_RETURN, false);
        gamepadHandleSdlEvent(&aDown);
        gamepadHandleSdlEvent(&retDown);
        gamepadHandleSdlEvent(&aUp);
        gamepadHandleSdlEvent(&retUp);
        gamepadUpdateFrame(SDL_GetTicks());
        CHECK(!gamepadUiJustPressed(GamepadButton::A));
        CHECK(!gamepadUiPressed(GamepadButton::A));

        // After 180ms (> 150ms transition guard), A works normally again.
        SDL_Delay(180);
        gamepadHandleSdlEvent(&aDown);
        gamepadUpdateFrame(SDL_GetTicks());
        CHECK(gamepadUiJustPressed(GamepadButton::A));
        gamepadHandleSdlEvent(&aUp);
        SDL_Delay(16);
        gamepadUpdateFrame(SDL_GetTicks());
    }

    // 3e. Invariant F1 (Scoped Guard Liveness): LB/RB/touch tab switch calls
    //     gamepadSuppressHeldButtons() when neither A nor B is involved; a fresh
    //     first A press immediately afterwards MUST fire without any 150ms drop!
    {
        for (int trial = 0; trial < 5; trial++) {
            SDL_Delay(180);
            SDL_Event rbDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
            SDL_Event rbUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false);
            gamepadHandleSdlEvent(&rbDown);
            gamepadUpdateFrame(SDL_GetTicks());
            CHECK(gamepadUiJustPressed(GamepadButton::RB));
            gamepadSuppressHeldButtons();
            gamepadHandleSdlEvent(&rbUp);
            SDL_Delay(8);

            // Immediate fresh A press (< 150ms after RB tab switch) MUST succeed on 1st press!
            SDL_Event aDown = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_A, true);
            SDL_Event aUp = makeControllerBtn(instanceId, SDL_CONTROLLER_BUTTON_A, false);
            gamepadHandleSdlEvent(&aDown);
            gamepadUpdateFrame(SDL_GetTicks());
            CHECK(gamepadUiJustPressed(GamepadButton::A));
            gamepadHandleSdlEvent(&aUp);
            SDL_Delay(8);
            gamepadUpdateFrame(SDL_GetTicks());
        }
    }

    gamepadExit();
    SDL_JoystickDetachVirtual(virtualIdx);
    SDL_Quit();

    printf("p0_regressions_test: ok\n");
    return EXIT_SUCCESS;
}
