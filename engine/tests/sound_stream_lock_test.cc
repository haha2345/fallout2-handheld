// Behavior test for sound streaming buffer refills (_refreshSoundBuffers):
// slow stream IO (io.read, which on hardware performs SD reads and ACM decode)
// must NOT run while the audio ring lock is held, so the audio mixer thread is
// never blocked behind card IO. Uses deterministic in-memory audioEngine stubs.

#include "platform_compat.h"
#include "sound.h"
#include "sound_tempo.h"
#include "audio_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

int gFailures = 0;
#define CHECK(expr)                                                                                 \
    do {                                                                                            \
        if (!(expr)) {                                                                              \
            fprintf(stderr, "sound_stream_lock_test:%d: FAILED: %s\n", __LINE__, #expr);             \
            ++gFailures;                                                                            \
        }                                                                                           \
    } while (0)

constexpr unsigned int kRingSize = 4 * 1024;
unsigned char gRingData[kRingSize];

int gRingLockCount = 0;          // # of currently held ring locks in stub
bool gReadWhileLocked = false;   // true if any stream IO read ran with lock held
bool gRingLockLeakedOnExit = false;
unsigned int gPlayCursor = 0;    // simulated playback read cursor in ring
unsigned long long gStreamPos = 0;

int fakeOpen(const char*, fallout::AudioFileInfo* info, bool* memBacked)
{
    info->channels = 1;
    info->sampleRate = 22050;
    info->bitsPerSample = 16;
    *memBacked = false;
    gStreamPos = 0;
    return 1;
}

int fakeClose(int) { return 0; }

int fakeRead(int, void* buf, unsigned int size)
{
    if (gRingLockCount > 0) {
        gReadWhileLocked = true;
    }
    unsigned char* p = static_cast<unsigned char*>(buf);
    for (unsigned int i = 0; i < size; ++i) {
        p[i] = static_cast<unsigned char>((gStreamPos % 251u) & 0xFF);
        ++gStreamPos;
    }
    return static_cast<int>(size);
}

int fakeWrite(int, const void*, unsigned int) { return -1; }

long fakeSeek(int, long offset, int origin)
{
    long long next = static_cast<long long>(gStreamPos);
    if (origin == SEEK_SET) next = offset;
    else if (origin == SEEK_CUR) next = static_cast<long long>(gStreamPos) + offset;
    else if (origin == SEEK_END) next = 65536LL + offset;
    if (next < 0) next = 0;
    gStreamPos = static_cast<unsigned long long>(next);
    return static_cast<long>(gStreamPos);
}

long fakeTell(int) { return static_cast<long>(gStreamPos); }
long fakeLength(int) { return 65536; }

} // namespace

namespace fallout {

int debugPrint(const char*, ...) { return 0; }
long compat_tell(int) { return 0L; }

bool audioEngineInit(int) { return true; }
void audioEngineExit() {}

int audioEngineCreateSoundBuffer(unsigned int size, int, int, int)
{
    return size == kRingSize ? 0 : 0;
}

bool audioEngineSoundBufferRelease(int) { return true; }
bool audioEngineSoundBufferSetVolume(int, int) { return true; }

bool audioEngineSoundBufferPlay(int, unsigned int) { return true; }
bool audioEngineSoundBufferStop(int) { return true; }

bool audioEngineSoundBufferGetCurrentPosition(int, unsigned int* readPos, unsigned int* writePos)
{
    if (readPos) *readPos = gPlayCursor;
    if (writePos) *writePos = gPlayCursor;
    return true;
}

bool audioEngineSoundBufferSetCurrentPosition(int, unsigned int pos)
{
    gPlayCursor = pos;
    return true;
}

bool audioEngineSoundBufferLock(int, unsigned int writePos, unsigned int writeBytes,
    void** ptr1, unsigned int* bytes1, void** ptr2, unsigned int* bytes2, unsigned int)
{
    if (writePos >= kRingSize || writeBytes > kRingSize - writePos) {
        return false;
    }
    *ptr1 = gRingData + writePos;
    *bytes1 = writeBytes;
    *ptr2 = nullptr;
    *bytes2 = 0;
    ++gRingLockCount;
    return true;
}

bool audioEngineSoundBufferUnlock(int, void*, unsigned int, void*, unsigned int)
{
    if (gRingLockCount > 0) {
        --gRingLockCount;
    }
    return true;
}

bool audioEngineSoundBufferGetStatus(int, unsigned int* status)
{
    *status = AUDIO_ENGINE_SOUND_BUFFER_STATUS_PLAYING | AUDIO_ENGINE_SOUND_BUFFER_STATUS_LOOPING;
    return true;
}

} // namespace

int main()
{
    using namespace fallout;

    // 4 ring buffers of 1024 bytes each.
    CHECK(soundInit(0, 4, 0, 1024, 22050, 4) == SOUND_NO_ERROR);

    Sound* s = soundAllocate(SOUND_TYPE_STREAMING, SOUND_FLAG_0x02 | SOUND_16BIT | SOUND_LOOPING);
    CHECK(s != nullptr);
    if (s == nullptr) {
        soundExit();
        return EXIT_FAILURE;
    }

    CHECK(soundSetFileIO(s, fakeOpen, fakeClose, fakeRead, fakeWrite, fakeSeek, fakeTell, fakeLength) == SOUND_NO_ERROR);
    char name[] = "fake.acm";
    CHECK(soundLoad(s, name) == SOUND_NO_ERROR);

    // Preload finished: reset observation flags before runtime streaming refills.
    CHECK(gRingLockCount == 0);
    gReadWhileLocked = false;

    CHECK(soundPlay(s) == SOUND_NO_ERROR);

    // Advance simulated play cursor across sections 1, 2 and wrap from 3 -> 1
    // (multi-section refills and wrap-around).
    const unsigned int cursors[] = { 1024u, 2u * 1024u, 3u * 1024u, 1024u, 2u * 1024u };
    for (unsigned int c : cursors) {
        gPlayCursor = c;
        soundContinueAll();
        CHECK(gRingLockCount == 0); // Never leak a lock after soundContinueAll.
    }

    soundDelete(s);
    soundExit();

    CHECK(!gRingLockLeakedOnExit);
    CHECK(gRingLockCount == 0);
    // Core assertion: stream IO (SD read + decode) never ran while ring lock held.
    CHECK(!gReadWhileLocked);

    if (gFailures != 0) {
        fprintf(stderr, "sound_stream_lock_test: %d check(s) FAILED\n", gFailures);
        return EXIT_FAILURE;
    }
    printf("sound_stream_lock_test: ok\n");
    return EXIT_SUCCESS;
}
