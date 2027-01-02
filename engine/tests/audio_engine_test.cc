// Unit tests for audio_engine buffer locking and seek stream hygiene.
// Includes audio_engine.cc directly so tests can drive the mixer synchronously
// (without relying on real audio hardware or SDL dummy thread timing).

#include "audio_engine.cc"

#include <atomic>
#include <stdio.h>
#include <stdlib.h>
#include <thread>

namespace fallout {
bool gProgramIsActive = true;
}

namespace {

using namespace fallout;

int gFailures = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            fprintf(stderr, "audio_engine_test:%d: FAILED: %s\n", __LINE__, #cond);         \
            ++gFailures;                                                                   \
        }                                                                                  \
    } while (0)

bool testLockUnlockMutualExclusion()
{
    int idx = audioEngineCreateSoundBuffer(4096, 16, 1, 44100);
    if (idx < 0) {
        fprintf(stderr, "audioEngineCreateSoundBuffer failed\n");
        ++gFailures;
        return false;
    }

    void *p1 = nullptr, *p2 = nullptr;
    unsigned int b1 = 0, b2 = 0;
    bool locked = audioEngineSoundBufferLock(idx, 0, 64, &p1, &b1, &p2, &b2, 0);
    CHECK(locked);
    if (!locked) {
        audioEngineSoundBufferRelease(idx);
        return false;
    }

    std::atomic<bool> getterReturned { false };
    std::thread getter([&]() {
        unsigned int readPos = 0, writePos = 0;
        audioEngineSoundBufferGetCurrentPosition(idx, &readPos, &writePos);
        getterReturned.store(true, std::memory_order_release);
    });

    SDL_Delay(50);
    bool blockedWhileLocked = !getterReturned.load(std::memory_order_acquire);
    CHECK(blockedWhileLocked);

    audioEngineSoundBufferUnlock(idx, p1, b1, p2, b2);

    for (int i = 0; i < 100 && !getterReturned.load(std::memory_order_acquire); ++i) {
        SDL_Delay(10);
    }
    bool completedAfterUnlock = getterReturned.load(std::memory_order_acquire);
    getter.join();
    CHECK(completedAfterUnlock);

    audioEngineSoundBufferRelease(idx);
    return true;
}

bool testSetCurrentPositionFlushesAndAligns()
{
    int idx = audioEngineCreateSoundBuffer(4096, 16, 1, 44100);
    if (idx < 0) {
        ++gFailures;
        return false;
    }

    AudioEngineSoundBuffer* buf = &gAudioEngineSoundBuffers[idx];
    CHECK(buf->active);
    CHECK(buf->stream != nullptr);
    if (!buf->active || buf->stream == nullptr) {
        audioEngineSoundBufferRelease(idx);
        return false;
    }

    // Seed converter stream with queued output bytes as left by a prior mix chunk.
    unsigned char seed[256];
    memset(seed, 0x5A, sizeof(seed));
    SDL_AudioStreamPut(buf->stream, seed, sizeof(seed));
    CHECK(SDL_AudioStreamAvailable(buf->stream) > 0);

    // Odd byte offset on 16-bit PCM (frame size = 2 bytes) must align to a frame
    // and discard previously queued converted PCM before the new position.
    CHECK(audioEngineSoundBufferSetCurrentPosition(idx, 101));

    unsigned int readPos = 0, writePos = 0;
    audioEngineSoundBufferGetCurrentPosition(idx, &readPos, &writePos);
    CHECK(readPos == 100);
    CHECK((readPos % 2) == 0);
    CHECK(SDL_AudioStreamAvailable(buf->stream) == 0);

    audioEngineSoundBufferRelease(idx);
    return true;
}

} // namespace

int main()
{
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init audio failed: %s\n", SDL_GetError());
        return EXIT_FAILURE;
    }

    if (!audioEngineInit(8)) {
        fprintf(stderr, "audioEngineInit failed\n");
        SDL_Quit();
        return EXIT_FAILURE;
    }
    // Stop the dummy audio driver thread so only our synchronous calls mix.
    SDL_PauseAudioDevice(gAudioEngineDeviceId, 1);

    testLockUnlockMutualExclusion();
    testSetCurrentPositionFlushesAndAligns();

    audioEngineExit();
    SDL_Quit();

    if (gFailures != 0) {
        fprintf(stderr, "audio_engine_test: %d check(s) FAILED\n", gFailures);
        return EXIT_FAILURE;
    }
    printf("audio_engine_test: ok\n");
    return EXIT_SUCCESS;
}
