#include "fps_limiter.h"

#include <stddef.h>

#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "perf_monitor.h"
#include "settings.h"

namespace fallout {

namespace {
    constexpr unsigned int kIdlePowerSaveThresholdMs = 8000;
    constexpr unsigned int kIdlePowerSaveFps = 30;
    constexpr size_t kMaxTrackedLimiters = 16;
    constexpr int kMaxFineSleepSteps = 32;

    struct LimiterCounterSlot {
        const FpsLimiter* owner = nullptr;
        unsigned int ticks = 0;
        Uint64 counter = 0;
        bool valid = false;
    };

    Uint64 gLastInputActivityCounter = 0;
    bool gHasInputActivity = false;
    LimiterCounterSlot gLimiterSlots[kMaxTrackedLimiters];
    size_t gNextLimiterSlot = 0;

    void clearMarkCounter(const FpsLimiter* owner)
    {
        for (size_t i = 0; i < kMaxTrackedLimiters; i++) {
            if (gLimiterSlots[i].owner == owner) {
                gLimiterSlots[i] = {};
            }
        }
    }

    void storeMarkCounter(const FpsLimiter* owner, unsigned int ticks, Uint64 counter)
    {
        for (size_t i = 0; i < kMaxTrackedLimiters; i++) {
            if (gLimiterSlots[i].owner == owner) {
                gLimiterSlots[i].ticks = ticks;
                gLimiterSlots[i].counter = counter;
                gLimiterSlots[i].valid = true;
                return;
            }
        }

        gLimiterSlots[gNextLimiterSlot] = { owner, ticks, counter, true };
        gNextLimiterSlot = (gNextLimiterSlot + 1) % kMaxTrackedLimiters;
    }

    bool loadMarkCounter(const FpsLimiter* owner, unsigned int ticks, Uint64* outCounter)
    {
        for (size_t i = 0; i < kMaxTrackedLimiters; i++) {
            if (gLimiterSlots[i].owner == owner
                && gLimiterSlots[i].valid
                && gLimiterSlots[i].ticks == ticks) {
                *outCounter = gLimiterSlots[i].counter;
                return true;
            }
        }
        return false;
    }
} // namespace

void fpsLimiterNotifyInput()
{
    gLastInputActivityCounter = SDL_GetPerformanceCounter();
    gHasInputActivity = true;
}

void fpsLimiterNotifyActivity()
{
    gLastInputActivityCounter = SDL_GetPerformanceCounter();
    gHasInputActivity = true;
}

FpsLimiter::FpsLimiter(unsigned int fps)
    : _fps(fps)
    , _ticks(0)
{
    clearMarkCounter(this);
}

void FpsLimiter::mark()
{
    const Uint64 nowCounter = SDL_GetPerformanceCounter();
    _ticks = SDL_GetTicks();
    storeMarkCounter(this, _ticks, nowCounter);
    if (!gHasInputActivity) {
        gLastInputActivityCounter = nowCounter;
        gHasInputActivity = true;
    }
}

void FpsLimiter::throttle() const
{
    const Uint64 sleepStartCounter = SDL_GetPerformanceCounter();
    const Uint64 freq = SDL_GetPerformanceFrequency();
    if (freq == 0) {
        return;
    }

    unsigned int targetFps = _fps;
    if (settings.handheld.idle_power_saver
        && targetFps > kIdlePowerSaveFps
        && gHasInputActivity) {
        const Uint64 idleTicks = sleepStartCounter > gLastInputActivityCounter
            ? (sleepStartCounter - gLastInputActivityCounter)
            : 0;
        const double idleMs = static_cast<double>(idleTicks) * 1000.0 / static_cast<double>(freq);
        if (idleMs >= static_cast<double>(kIdlePowerSaveThresholdMs)) {
            targetFps = kIdlePowerSaveFps;
        }
    }

    const unsigned int effectiveFps = targetFps > 0 ? targetFps : 60;
    const double targetFrameMs = 1000.0 / static_cast<double>(effectiveFps);
    Uint64 markCounter = 0;
    if (!loadMarkCounter(this, _ticks, &markCounter)) {
        return;
    }

    const Uint64 elapsedTicks = sleepStartCounter > markCounter ? (sleepStartCounter - markCounter) : 0;
    const double elapsedMs = static_cast<double>(elapsedTicks) * 1000.0 / static_cast<double>(freq);
    const double remainMs = targetFrameMs - elapsedMs;

    if (remainMs > 0.0) {
        const double ticksPerMs = static_cast<double>(freq) / 1000.0;
        const Uint64 targetCounter = markCounter + static_cast<Uint64>(targetFrameMs * ticksPerMs);

        if (remainMs > 2.0) {
            const Uint32 coarseDelayMs = static_cast<Uint32>(remainMs - 1.5);
            if (coarseDelayMs > 0) {
                SDL_Delay(coarseDelayMs);
            }
        }

        for (int step = 0; step < kMaxFineSleepSteps; step++) {
            const Uint64 nowCounter = SDL_GetPerformanceCounter();
            if (nowCounter >= targetCounter) {
                break;
            }
            const double leftMs = static_cast<double>(targetCounter - nowCounter) * 1000.0 / static_cast<double>(freq);
            if (leftMs < 0.5) {
                break;
            }
            SDL_Delay(1);
        }

        const Uint64 sleepEndCounter = SDL_GetPerformanceCounter();
        if (sleepEndCounter > sleepStartCounter) {
            const double sleptMs = static_cast<double>(sleepEndCounter - sleepStartCounter) * 1000.0 / static_cast<double>(freq);
            if (sleptMs >= 0.5) {
                perfMonitorSleep(static_cast<unsigned int>(sleptMs + 0.5));
            }
        }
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
