package com.alexbatalov.fallout2ce;

// The game's hang watchdog (error_report.h): it stopped showing new frames
// for 20 s, 60 s while a map or a save loads. The game's state is its frame
// count << 2 | paused(2) | loading(1) (MainActivity.nativeWatchState).
final class HangWatchdog {
    static final long LOADING_BIT = 1L;
    static final long PAUSED_BIT = 2L;
    static final long LIMIT_MS = 20000;
    static final long LOADING_LIMIT_MS = 60000;

    private long frames = -1;
    private long changed;

    static boolean loading(long state) {
        return (state & LOADING_BIT) != 0;
    }

    static boolean paused(long state) {
        return (state & PAUSED_BIT) != 0;
    }

    // Counted from [now] (the game came to the front).
    void reset(long now) {
        frames = -1;
        changed = now;
    }

    // The player chose to wait: counted from [now] again.
    void waited(long now) {
        changed = now;
    }

    // True when the frames haven't changed for longer than the limit (not
    // before the first one, and never while native side is paused/unfocused).
    boolean stalled(long now, long state) {
        long count = state >>> 2;
        if (paused(state)) {
            frames = count;
            changed = now;
            return false;
        }
        if (count != frames) {
            frames = count;
            changed = now;
            return false;
        }
        return count > 0 && now - changed >= (loading(state) ? LOADING_LIMIT_MS : LIMIT_MS);
    }
}
