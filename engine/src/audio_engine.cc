#include "audio_engine.h"

#include <string.h>

#include <algorithm>

#include <memory>
#include <mutex>

#include <SDL.h>

namespace fallout {

static constexpr int kAudioEngineTargetSampleRate = 44100;

struct AudioEngineSoundBuffer {
    bool active = false;
    unsigned int size = 0;
    int bitsPerSample = 0;
    int channels = 0;
    int rate = 0;
    void* data = nullptr;
    int volume = 0;
    bool playing = false;
    bool looping = false;
    unsigned int pos = 0;
    SDL_AudioStream* stream = nullptr;
#ifdef __EMSCRIPTEN__
    bool flushed = false;
#endif
    std::recursive_mutex mutex;

    AudioEngineSoundBuffer() = default;

    ~AudioEngineSoundBuffer()
    {
        if (active) {
            if (data) {
                free(data);
                data = nullptr;
            }
            if (stream) {
                SDL_FreeAudioStream(stream);
                stream = nullptr;
            }
        }
    }

    AudioEngineSoundBuffer(const AudioEngineSoundBuffer&) = delete;
    AudioEngineSoundBuffer& operator=(const AudioEngineSoundBuffer&) = delete;
};

extern bool gProgramIsActive;

static bool soundBufferIsValid(int soundBufferIndex);
static void audioEngineMixin(void* userData, Uint8* stream, int length);

static SDL_AudioSpec gAudioEngineSpec;
static SDL_AudioDeviceID gAudioEngineDeviceId = -1;
static std::unique_ptr<AudioEngineSoundBuffer[]> gAudioEngineSoundBuffers;
static int audioEngineSoundBufferCount = 0;

static bool audioEngineIsInitialized()
{
    return gAudioEngineDeviceId != -1;
}

static bool soundBufferIsValid(int soundBufferIndex)
{
    return soundBufferIndex >= 0 && soundBufferIndex < audioEngineSoundBufferCount;
}

#ifdef __EMSCRIPTEN__
// Browser SDL mixes on the UI thread. Feed complete blocks rather than calling
// the converter once for every source frame. Keep read-ahead bounded: streaming
// sounds use pos to refill their source ring, so buffering the entire ring here
// would skip those refills. SDL owns any resampler staging/padding.
static void audioEngineMixWebBuffer(AudioEngineSoundBuffer* soundBuffer, Uint8* output, int length)
{
    const unsigned int frameSize = soundBuffer->bitsPerSample / 8 * soundBuffer->channels;
    unsigned char converted[1024];
    int written = 0;
    while (written < length) {
        int available = SDL_AudioStreamAvailable(soundBuffer->stream);
        if (available < 0) break;
        if (available > 0) {
            int count = length - written;
            if (count > sizeof(converted)) count = sizeof(converted);
            int received = SDL_AudioStreamGet(soundBuffer->stream, converted, count);
            if (received <= 0) break;
            SDL_MixAudioFormat(output + written, converted, gAudioEngineSpec.format, received, soundBuffer->volume);
            written += received;
            continue;
        }
        if (soundBuffer->pos == soundBuffer->size) {
            if (soundBuffer->looping) {
                soundBuffer->pos = 0;
            } else if (!soundBuffer->flushed) {
                // One-shot effects must also emit their final converter block.
                if (SDL_AudioStreamFlush(soundBuffer->stream) < 0) break;
                soundBuffer->flushed = true;
                continue;
            } else {
                soundBuffer->playing = false;
                break;
            }
        }
        unsigned int count = soundBuffer->size - soundBuffer->pos;
        if (count > 256 * frameSize) count = 256 * frameSize;
        int putResult;
        if (soundBuffer->bitsPerSample == 8 && soundBuffer->channels > 0 && soundBuffer->channels <= 2) {
            // Widen S8 to S16 before SDL_AudioStreamPut: bit-exact
            // ((Sint16)(x * 256) / 32768.0f == x / 128.0f) and avoids SDL 2.30.0's
            // SDL_Convert_S8_to_F32_SSE2 16-byte heap underflow bug on >= 16-sample blocks.
            Sint16 widened[256 * 2];
            const Sint8* src = static_cast<const Sint8*>(soundBuffer->data) + soundBuffer->pos;
            for (unsigned int i = 0; i < count; i++) {
                widened[i] = static_cast<Sint16>(static_cast<int>(src[i]) * 256);
            }
            putResult = SDL_AudioStreamPut(soundBuffer->stream, widened, static_cast<int>(count * sizeof(Sint16)));
        } else {
            putResult = SDL_AudioStreamPut(soundBuffer->stream, static_cast<Uint8*>(soundBuffer->data) + soundBuffer->pos, count);
        }
        if (putResult < 0) break;
        soundBuffer->pos += count;
        if (soundBuffer->looping && soundBuffer->pos == soundBuffer->size) soundBuffer->pos = 0;
    }
}
#endif

static void audioEngineMixin(void* userData, Uint8* stream, int length)
{
    memset(stream, gAudioEngineSpec.silence, length);

    if (!gProgramIsActive) {
        return;
    }

    for (int index = 0; index < audioEngineSoundBufferCount; index++) {
        AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[index]);
        std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

        if (soundBuffer->active && soundBuffer->playing) {
#ifdef __EMSCRIPTEN__
            audioEngineMixWebBuffer(soundBuffer, stream, length);
#else
            // Pull ready converted PCM in blocks and only feed the converter when
            // its queue is empty. `written` tracks output bytes while `soundBuffer->pos`
            // advances ONLY by source bytes fed into the converter: the two cursors
            // never drift even when sample-rate/channel conversion is active, and the
            // callback runs O(output blocks) stream ops instead of thousands of
            // single-frame Put/Get round trips holding soundBuffer->mutex.
            unsigned char buffer[4096];
            int written = 0;
            const int srcFrameSize = soundBuffer->bitsPerSample / 8 * soundBuffer->channels;
            while (written < length) {
                int remaining = std::min(static_cast<int>(sizeof(buffer)), length - written);
                int bytesRead = SDL_AudioStreamGet(soundBuffer->stream, buffer, remaining);
                if (bytesRead < 0) {
                    break;
                }
                if (bytesRead > 0) {
                    SDL_MixAudioFormat(stream + written, buffer, gAudioEngineSpec.format, bytesRead, soundBuffer->volume);
                    written += bytesRead;
                    continue;
                }

                if (soundBuffer->size == 0 || srcFrameSize <= 0) {
                    soundBuffer->playing = false;
                    break;
                }
                if (soundBuffer->pos >= soundBuffer->size) {
                    if (soundBuffer->looping) {
                        soundBuffer->pos = 0;
                    } else {
                        soundBuffer->playing = false;
                        break;
                    }
                }

                if (soundBuffer->bitsPerSample == 8) {
                    // Widen up to 512 S8 samples to S16 (stream input format is AUDIO_S16).
                    Sint16 widened[512];
                    unsigned int samples = soundBuffer->size - soundBuffer->pos;
                    if (samples > 512u) {
                        samples = 512u;
                    }
                    const Sint8* src = reinterpret_cast<const Sint8*>(soundBuffer->data) + soundBuffer->pos;
                    for (unsigned int i = 0; i < samples; ++i) {
                        widened[i] = static_cast<Sint16>(static_cast<int>(src[i]) * 256);
                    }
                    if (SDL_AudioStreamPut(soundBuffer->stream, widened, static_cast<int>(samples * sizeof(Sint16))) < 0) {
                        soundBuffer->playing = false;
                        break;
                    }
                    soundBuffer->pos += samples;
                } else {
                    unsigned int count = soundBuffer->size - soundBuffer->pos;
                    const unsigned int maxBytes = static_cast<unsigned int>(srcFrameSize) * 1024u;
                    if (count > maxBytes) {
                        count = maxBytes;
                    }
                    if (SDL_AudioStreamPut(soundBuffer->stream, static_cast<Uint8*>(soundBuffer->data) + soundBuffer->pos, static_cast<int>(count)) < 0) {
                        soundBuffer->playing = false;
                        break;
                    }
                    soundBuffer->pos += count;
                }
            }
#endif
        }
    }
}

bool audioEngineInit(int soundBufferCount)
{
    if (soundBufferCount <= 0) {
        return false;
    }

    // Buffers must exist before the device starts calling the mixer.
    gAudioEngineSoundBuffers = std::make_unique<AudioEngineSoundBuffer[]>(soundBufferCount);
    audioEngineSoundBufferCount = soundBufferCount;

    SDL_AudioSpec desiredSpec;
    // Request 44.1 kHz output so 44.1 kHz ACM music can play without being
    // downsampled by the mixer on the common path.
    desiredSpec.freq = kAudioEngineTargetSampleRate;
    desiredSpec.format = AUDIO_S16;
    desiredSpec.channels = 2;
    desiredSpec.samples = 1024;
#ifdef __SWITCH__
    // 1024 frames is ~23 ms at 44.1 kHz: a single slow SD read for the
    // streamed ACM music (libnx FS round trips while the main thread loads a
    // sound effect from the card) underruns the mixer and the music dips.
    // ~93 ms of head room absorbs those spikes; turn-based play does not
    // notice the extra latency.
    desiredSpec.samples = 4096;
#endif
#ifdef __EMSCRIPTEN__
    // The block the browser asks the main-thread mixer for. It feeds a queue
    // played on the audio thread (os/web/browser.js routeAudioOutput), or
    // SDL's ScriptProcessor where AudioWorklet is missing.
    desiredSpec.samples = 2048;
#endif
    desiredSpec.callback = audioEngineMixin;

    int allowedChanges = SDL_AUDIO_ALLOW_FREQUENCY_CHANGE
        | SDL_AUDIO_ALLOW_FORMAT_CHANGE
        | SDL_AUDIO_ALLOW_SAMPLES_CHANGE;
    gAudioEngineDeviceId = SDL_OpenAudioDevice(nullptr, 0, &desiredSpec, &gAudioEngineSpec, allowedChanges);
    if (gAudioEngineDeviceId == 0) {
        gAudioEngineDeviceId = -1;
        gAudioEngineSoundBuffers.reset();
        audioEngineSoundBufferCount = 0;
        return false;
    }

    SDL_PauseAudioDevice(gAudioEngineDeviceId, 0);

    return true;
}

void audioEngineExit()
{
    if (audioEngineIsInitialized()) {
        SDL_CloseAudioDevice(gAudioEngineDeviceId);
        gAudioEngineDeviceId = -1;

        gAudioEngineSoundBuffers.reset();
        audioEngineSoundBufferCount = 0;
    }
}

void audioEnginePause()
{
    if (audioEngineIsInitialized()) {
        SDL_PauseAudioDevice(gAudioEngineDeviceId, 1);
    }
}

void audioEngineResume()
{
    if (audioEngineIsInitialized()) {
        SDL_PauseAudioDevice(gAudioEngineDeviceId, 0);
    }
}

int audioEngineCreateSoundBuffer(unsigned int size, int bitsPerSample, int channels, int rate)
{
#ifdef __EMSCRIPTEN__
    if ((bitsPerSample != 8 && bitsPerSample != 16) || channels <= 0 || channels > 2
        || rate <= 0 || size == 0 || size % (bitsPerSample / 8 * channels) != 0) return -1;
#endif
    if (!audioEngineIsInitialized()) {
        return -1;
    }

    for (int index = 0; index < audioEngineSoundBufferCount; index++) {
        AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[index]);
        std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

        if (!soundBuffer->active) {
            if (size == 0) {
                return -1;
            }

            void* data = malloc(size);
            if (data == nullptr) {
                return -1;
            }

            SDL_AudioFormat streamFormat = (bitsPerSample == 16 || (bitsPerSample == 8 && channels > 0 && channels <= 2))
                ? AUDIO_S16
                : AUDIO_S8;
            SDL_AudioStream* stream = SDL_NewAudioStream(streamFormat, channels, rate, gAudioEngineSpec.format, gAudioEngineSpec.channels, gAudioEngineSpec.freq);
            if (stream == nullptr) {
                free(data);
                return -1;
            }

            soundBuffer->size = size;
            soundBuffer->bitsPerSample = bitsPerSample;
            soundBuffer->channels = channels;
            soundBuffer->rate = rate;
            soundBuffer->volume = SDL_MIX_MAXVOLUME;
            soundBuffer->playing = false;
            soundBuffer->looping = false;
            soundBuffer->pos = 0;
            soundBuffer->data = data;
            soundBuffer->stream = stream;
#ifdef __EMSCRIPTEN__
            soundBuffer->flushed = false;
#endif
            soundBuffer->active = true;
            return index;
        }
    }

    return -1;
}

bool audioEngineSoundBufferRelease(int soundBufferIndex)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    soundBuffer->active = false;

    free(soundBuffer->data);
    soundBuffer->data = nullptr;

    SDL_FreeAudioStream(soundBuffer->stream);
    soundBuffer->stream = nullptr;

    return true;
}

bool audioEngineSoundBufferSetVolume(int soundBufferIndex, int volume)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    soundBuffer->volume = volume;

    return true;
}

bool audioEngineSoundBufferGetVolume(int soundBufferIndex, int* volumePtr)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    *volumePtr = soundBuffer->volume;

    return true;
}

bool audioEngineSoundBufferSetPan(int soundBufferIndex, int pan)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    // NOTE: Audio engine does not support sound panning. I'm not sure it's
    // even needed. For now this value is silently ignored.

    return true;
}

bool audioEngineSoundBufferPlay(int soundBufferIndex, unsigned int flags)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    soundBuffer->playing = true;

    if ((flags & AUDIO_ENGINE_SOUND_BUFFER_PLAY_LOOPING) != 0) {
        soundBuffer->looping = true;
    }

    return true;
}

bool audioEngineSoundBufferStop(int soundBufferIndex)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    soundBuffer->playing = false;

    return true;
}

bool audioEngineSoundBufferGetCurrentPosition(int soundBufferIndex, unsigned int* readPosPtr, unsigned int* writePosPtr)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    if (readPosPtr != nullptr) {
        *readPosPtr = soundBuffer->pos;
    }

    if (writePosPtr != nullptr) {
        *writePosPtr = soundBuffer->pos;

        if (soundBuffer->playing) {
            // 15 ms lead
            // See: https://docs.microsoft.com/en-us/previous-versions/windows/desktop/mt708925(v=vs.85)#remarks
            *writePosPtr += soundBuffer->rate / 150;
            *writePosPtr %= soundBuffer->size;
        }
    }

    return true;
}

bool audioEngineSoundBufferSetCurrentPosition(int soundBufferIndex, unsigned int pos)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    unsigned int frameSize = static_cast<unsigned int>((soundBuffer->bitsPerSample / 8) * soundBuffer->channels);
    if (frameSize == 0) {
        frameSize = 1;
    }
    unsigned int aligned = soundBuffer->size > 0 ? (pos % soundBuffer->size) : 0;
    aligned -= aligned % frameSize;
    soundBuffer->pos = aligned;
    // Discard converted samples queued before the seek so playback resumes at the
    // requested source position rather than old stream backlog.
    SDL_AudioStreamClear(soundBuffer->stream);
#ifdef __EMSCRIPTEN__
    soundBuffer->flushed = false;
#endif

    return true;
}

bool audioEngineSoundBufferLock(int soundBufferIndex, unsigned int writePos, unsigned int writeBytes, void** audioPtr1, unsigned int* audioBytes1, void** audioPtr2, unsigned int* audioBytes2, unsigned int flags)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);

    // Keep the mutex held across Lock/Unlock so writes into the returned ring
    // pointers cannot race with audioEngineMixin on the audio thread. All
    // recursive_mutex internal helpers below re-enter safely on this thread.
    soundBuffer->mutex.lock();

    if (!soundBuffer->active) {
        soundBuffer->mutex.unlock();
        return false;
    }

    if (audioPtr1 == nullptr || audioBytes1 == nullptr || soundBuffer->data == nullptr || soundBuffer->size == 0) {
        soundBuffer->mutex.unlock();
        return false;
    }

    if ((flags & AUDIO_ENGINE_SOUND_BUFFER_LOCK_FROM_WRITE_POS) != 0) {
        if (!audioEngineSoundBufferGetCurrentPosition(soundBufferIndex, nullptr, &writePos)) {
            soundBuffer->mutex.unlock();
            return false;
        }
    }

    if ((flags & AUDIO_ENGINE_SOUND_BUFFER_LOCK_ENTIRE_BUFFER) != 0) {
        writeBytes = soundBuffer->size;
    }

    if (writePos >= soundBuffer->size || writeBytes > soundBuffer->size) {
        soundBuffer->mutex.unlock();
        return false;
    }

    if (writeBytes <= soundBuffer->size - writePos) {
        *(unsigned char**)audioPtr1 = (unsigned char*)soundBuffer->data + writePos;
        *audioBytes1 = writeBytes;

        if (audioPtr2 != nullptr) {
            *audioPtr2 = nullptr;
        }

        if (audioBytes2 != nullptr) {
            *audioBytes2 = 0;
        }
    } else {
        unsigned int remainder = writePos + writeBytes - soundBuffer->size;
        *(unsigned char**)audioPtr1 = (unsigned char*)soundBuffer->data + writePos;
        *audioBytes1 = soundBuffer->size - writePos;

        if (audioPtr2 != nullptr) {
            *(unsigned char**)audioPtr2 = (unsigned char*)soundBuffer->data;
        }

        if (audioBytes2 != nullptr) {
            *audioBytes2 = writeBytes - (soundBuffer->size - writePos);
        }
    }

    // Mutex remains held until audioEngineSoundBufferUnlock().
    return true;
}

bool audioEngineSoundBufferUnlock(int soundBufferIndex, void* audioPtr1, unsigned int audioBytes1, void* audioPtr2, unsigned int audioBytes2)
{
    (void)audioPtr1;
    (void)audioBytes1;
    (void)audioPtr2;
    (void)audioBytes2;

    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    // Releases the lock acquired by audioEngineSoundBufferLock().
    soundBuffer->mutex.unlock();
    return true;
}

bool audioEngineSoundBufferGetStatus(int soundBufferIndex, unsigned int* statusPtr)
{
    if (!audioEngineIsInitialized()) {
        return false;
    }

    if (!soundBufferIsValid(soundBufferIndex)) {
        return false;
    }

    AudioEngineSoundBuffer* soundBuffer = &(gAudioEngineSoundBuffers[soundBufferIndex]);
    std::lock_guard<std::recursive_mutex> lock(soundBuffer->mutex);

    if (!soundBuffer->active) {
        return false;
    }

    if (statusPtr == nullptr) {
        return false;
    }

    *statusPtr = 0;

    if (soundBuffer->playing) {
        *statusPtr |= AUDIO_ENGINE_SOUND_BUFFER_STATUS_PLAYING;

        if (soundBuffer->looping) {
            *statusPtr |= AUDIO_ENGINE_SOUND_BUFFER_STATUS_LOOPING;
        }
    }

    return true;
}

} // namespace fallout
