#include "autosave_ring_policy.h"
#include "save_music_policy.h"

#include <stdio.h>
#include <stdlib.h>

using namespace fallout;

int main()
{
    int failures = 0;

    // Manual saves keep legacy music pause behavior; background autosaves that
    // opt into keepMusicPlaying must NOT pause background music for seconds.
    if (!saveShouldPauseMusic(false)) {
        fprintf(stderr, "save_fast_policy_test: manual save should pause music\n");
        ++failures;
    }
    if (saveShouldPauseMusic(true)) {
        fprintf(stderr, "save_fast_policy_test: keepMusicPlaying=true must NOT pause music\n");
        ++failures;
    }

    // 15s cooldown allows autosaves to interrupt play back-to-back (each save
    // stalls seconds on SD); require at least 60s between autosaves.
    if (autosaveRingDebounceCooldownMs() < 60000u) {
        fprintf(stderr, "save_fast_policy_test: autosave cooldown too short (%u ms)\n", autosaveRingDebounceCooldownMs());
        ++failures;
    }

    if (failures != 0) {
        fprintf(stderr, "save_fast_policy_test: %d check(s) FAILED\n", failures);
        return EXIT_FAILURE;
    }
    printf("save_fast_policy_test: ok\n");
    return EXIT_SUCCESS;
}
