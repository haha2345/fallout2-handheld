#include "fps_limiter.h"

#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "perf_monitor.h"
#include "settings.h"

namespace fallout {

namespace {
    constexpr unsigned int kIdlePowerSaveThresholdMs = 3000;
    constexpr unsigned int kIdlePowerSaveFps = 30;
    unsigned int gLastInputActivityMs = 0;
    bool gHasInputActivity = false;
} // namespace

void fpsLimiterNotifyInput()
{
    gLastInputActivityMs = SDL_GetTicks();
    gHasInputActivity = true;
}

void fpsLimiterNotifyActivity()
{
    gLastInputActivityMs = SDL_GetTicks();
    gHasInputActivity = true;
}

FpsLimiter::FpsLimiter(unsigned int fps)
    : _fps(fps)
    , _ticks(0)
{
}

void FpsLimiter::mark()
{
    _ticks = SDL_GetTicks();
    if (!gHasInputActivity) {
        gLastInputActivityMs = _ticks;
        gHasInputActivity = true;
    }
}

void FpsLimiter::throttle() const
{
    unsigned int targetFps = _fps;
    unsigned int now = SDL_GetTicks();
    if (settings.handheld.idle_power_saver
        && targetFps > kIdlePowerSaveFps
        && gHasInputActivity
        && (now - gLastInputActivityMs) >= kIdlePowerSaveThresholdMs) {
        targetFps = kIdlePowerSaveFps;
    }

    unsigned int frameMs = 1000 / (targetFps > 0 ? targetFps : 60);
    if (frameMs > now - _ticks) {
        unsigned int delay = frameMs - (now - _ticks);
        perfMonitorSleep(delay);
        SDL_Delay(delay);
    }
#ifdef __EMSCRIPTEN__
    else {
        // An over-budget frame still has to yield so the browser can paint,
        // deliver touch events and run audio callbacks.
        emscripten_sleep(0);
    }
#endif
}

} // namespace fallout
