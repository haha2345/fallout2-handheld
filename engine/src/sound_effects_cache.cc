#include "sound_effects_cache.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_channels.h"
#include "cache.h"
#include "db.h"
#include "memory.h"
#include "settings.h"
#include "sound_decoder.h"
#include "sound_effects_list.h"

namespace fallout {

#define SOUND_EFFECTS_CACHE_MIN_SIZE (0x40000)

typedef struct SoundEffect {
    // NOTE: This field is only 1 byte, likely unsigned char. It always uses
    // cmp for checking implying it's not bitwise flags. Therefore it's better
    // to express it as boolean.
    bool used;
    CacheEntry* cacheHandle;
    int tag;
    int dataSize;
    int fileSize;
    // TODO: Make size_t.
    int position;
    unsigned char* data;
} SoundEffect;

static int soundEffectsCacheGetFileSizeImpl(int tag, int* sizePtr);
static int soundEffectsCacheReadDataImpl(int tag, int* sizePtr, unsigned char* data);
static void soundEffectsCacheFreeImpl(void* ptr);
static int soundEffectsCacheCreateHandles();
static void soundEffectsCacheFreeHandles();
static int soundEffectsCreate(int* handlePtr, int id, void* data, CacheEntry* cacheHandle);
static bool soundEffectsIsValidHandle(int handle);

// 0x50DE04
static const char* off_50DE04 = "";

// sfxc_initialized
// 0x51C8F0 sfxc_initialized
static bool gSoundEffectsCacheInitialized = false;

// 0x51C8F4 sfxc_cmpr
static int _sfxc_cmpr = 1;

// sfxc_pcache
// 0x51C8EC sfxc_pcache
static Cache* gSoundEffectsCache = nullptr;

// sfxc_dlevel
// 0x51C8DC sfxc_dlevel
static int gSoundEffectsCacheDebugLevel = INT_MAX;

// 0x51C8E0 sfxc_effect_path
static char* gSoundEffectsCacheEffectsPath = nullptr;

// 0x51C8E4 sfxc_handle_list
static SoundEffect* gSoundEffects = nullptr;

// Number of entries in [gSoundEffects], one per SFX audio channel.
static int soundEffectsCapacity = 0;

// 0x51C8E8 sfxc_files_open
static int _sfxc_files_open = 0;

// sfxc_init
// 0x4A8FC0
int soundEffectsCacheInit(int cacheSize, const char* effectsPath)
{
    gSoundEffectsCacheDebugLevel = settings.sound.debug_sfxc;

    if (cacheSize < SOUND_EFFECTS_CACHE_MIN_SIZE) {
        return -1;
    }

    if (effectsPath == nullptr) {
        effectsPath = off_50DE04;
    }

    gSoundEffectsCacheEffectsPath = internal_strdup(effectsPath);
    if (gSoundEffectsCacheEffectsPath == nullptr) {
        return -1;
    }

    if (soundEffectsListInit(gSoundEffectsCacheEffectsPath, _sfxc_cmpr, gSoundEffectsCacheDebugLevel) != SFXL_OK) {
        internal_free(gSoundEffectsCacheEffectsPath);
        return -1;
    }

    if (soundEffectsCacheCreateHandles() != 0) {
        soundEffectsListExit();
        internal_free(gSoundEffectsCacheEffectsPath);
        return -1;
    }

    gSoundEffectsCache = (Cache*)internal_malloc(sizeof(*gSoundEffectsCache));
    if (gSoundEffectsCache == nullptr) {
        soundEffectsCacheFreeHandles();
        soundEffectsListExit();
        internal_free(gSoundEffectsCacheEffectsPath);
        return -1;
    }

    if (!cacheInit(gSoundEffectsCache, soundEffectsCacheGetFileSizeImpl, soundEffectsCacheReadDataImpl, soundEffectsCacheFreeImpl, cacheSize)) {
        internal_free(gSoundEffectsCache);
        soundEffectsCacheFreeHandles();
        soundEffectsListExit();
        internal_free(gSoundEffectsCacheEffectsPath);
        return -1;
    }

    gSoundEffectsCacheInitialized = true;

    return 0;
}

// 0x4A90FC
void soundEffectsCacheExit()
{
    if (gSoundEffectsCacheInitialized) {
        cacheFree(gSoundEffectsCache);
        internal_free(gSoundEffectsCache);
        gSoundEffectsCache = nullptr;

        soundEffectsCacheFreeHandles();

        soundEffectsListExit();

        internal_free(gSoundEffectsCacheEffectsPath);

        gSoundEffectsCacheInitialized = false;
    }
}

// 0x4A9140
int soundEffectsCacheInitialized()
{
    return gSoundEffectsCacheInitialized;
}

// 0x4A9148
void soundEffectsCacheFlush()
{
    if (gSoundEffectsCacheInitialized) {
        cacheFlush(gSoundEffectsCache);
    }
}

// sfxc_cached_open
// 0x4A915C
int soundEffectsCacheFileOpen(const char* fname, AudioFileInfo* openInfo, bool* isMemoryBackedPtr)
{
    if (_sfxc_files_open >= soundEffectsCapacity) {
        return -1;
    }

    char* copy = internal_strdup(fname);
    if (copy == nullptr) {
        return -1;
    }

    int tag;
    int err = soundEffectsListGetTag(copy, &tag);

    internal_free(copy);

    if (err != SFXL_OK) {
        return -1;
    }

    void* data;
    CacheEntry* cacheHandle;
    if (!cacheLock(gSoundEffectsCache, tag, &data, &cacheHandle)) {
        return -1;
    }

    int handle;
    if (soundEffectsCreate(&handle, tag, data, cacheHandle) != 0) {
        cacheUnlock(gSoundEffectsCache, cacheHandle);
        return -1;
    }

    return handle;
}

// sfxc_cached_close
// 0x4A9220
int soundEffectsCacheFileClose(int handle)
{
    if (!soundEffectsIsValidHandle(handle)) {
        return -1;
    }

    SoundEffect* soundEffect = &(gSoundEffects[handle]);
    if (!cacheUnlock(gSoundEffectsCache, soundEffect->cacheHandle)) {
        return -1;
    }

    // NOTE: Original code checked `handle <= SOUND_EFFECTS_MAX_COUNT` here,
    // which is redundant since [soundEffectsIsValidHandle] already bounds it.
    if (handle < soundEffectsCapacity) {
        soundEffect->used = false;
    }

    return 0;
}

// 0x4A9274
int soundEffectsCacheFileRead(int handle, void* buf, unsigned int size)
{
    if (!soundEffectsIsValidHandle(handle)) {
        return -1;
    }

    if (size == 0) {
        return 0;
    }

    SoundEffect* soundEffect = &(gSoundEffects[handle]);
    if (size == 0 || soundEffect->dataSize - soundEffect->position <= 0) {
        return 0;
    }

    // Cache entries store decoded PCM: a cache hit is a plain memory copy with no
    // decoder recreation, temp allocation or re-synthesis on the main thread.
    size_t remaining = static_cast<size_t>(soundEffect->dataSize - soundEffect->position);
    size_t bytesToRead = static_cast<size_t>(size) < remaining ? static_cast<size_t>(size) : remaining;

    memcpy(buf, soundEffect->data + soundEffect->position, bytesToRead);
    soundEffect->position += static_cast<int>(bytesToRead);

    return static_cast<int>(bytesToRead);
}

// 0x4A9350
int soundEffectsCacheFileWrite(int handle, const void* buf, unsigned int size)
{
    return -1;
}

// 0x4A9358
long soundEffectsCacheFileSeek(int handle, long offset, int origin)
{
    if (!soundEffectsIsValidHandle(handle)) {
        return -1;
    }

    SoundEffect* soundEffect = &(gSoundEffects[handle]);

    long base = 0;
    switch (origin) {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = soundEffect->position;
        break;
    case SEEK_END:
        base = soundEffect->dataSize;
        break;
    default:
        return -1;
    }

    long target = base + offset;
    if (target < 0) {
        target = 0;
    } else if (target > soundEffect->dataSize) {
        target = soundEffect->dataSize;
    }

    soundEffect->position = static_cast<int>(target);
    return soundEffect->position;
}

// 0x4A93F4
long soundEffectsCacheFileTell(int handle)
{
    if (!soundEffectsIsValidHandle(handle)) {
        return -1;
    }

    SoundEffect* soundEffect = &(gSoundEffects[handle]);
    return soundEffect->position;
}

// 0x4A9418
long soundEffectsCacheFileLength(int handle)
{
    if (!soundEffectsIsValidHandle(handle)) {
        return 0;
    }

    SoundEffect* soundEffect = &(gSoundEffects[handle]);
    return soundEffect->dataSize;
}

// sfxc_cached_file_size
// 0x4A9434
static int soundEffectsCacheGetFileSizeImpl(int tag, int* sizePtr)
{
    // Allocate cache blocks for decoded PCM size rather than compressed file size.
    if (sizePtr == nullptr || soundEffectsListGetDataSize(tag, sizePtr) != SFXL_OK || *sizePtr <= 0) {
        return -1;
    }

    return 0;
}

// 0x4A945C
namespace {

struct CompressedMemoryReader {
    const unsigned char* data;
    int size;
    int pos;
};

int readFromMemory(void* data, void* buffer, unsigned int size)
{
    CompressedMemoryReader* reader = static_cast<CompressedMemoryReader*>(data);
    int remaining = reader->size - reader->pos;
    if (remaining <= 0) {
        return 0;
    }
    int toRead = static_cast<int>(size) < remaining ? static_cast<int>(size) : remaining;
    memcpy(buffer, reader->data + reader->pos, static_cast<size_t>(toRead));
    reader->pos += toRead;
    return toRead;
}

} // namespace

static int soundEffectsCacheReadDataImpl(int tag, int* sizePtr, unsigned char* data)
{
    if (!soundEffectsListIsValidTag(tag) || data == nullptr || sizePtr == nullptr) {
        return -1;
    }

    int pcmSize = 0;
    int compressedSize = 0;
    if (soundEffectsListGetDataSize(tag, &pcmSize) != SFXL_OK || soundEffectsListGetFileSize(tag, &compressedSize) != SFXL_OK || pcmSize <= 0 || compressedSize <= 0) {
        return -1;
    }

    char* name = nullptr;
    if (soundEffectsListGetFilePath(tag, &name) != SFXL_OK || name == nullptr) {
        return -1;
    }

    // Decode the compressed ACM once into the cache block; subsequent plays are
    // served straight from PCM in memory.
    unsigned char* compressed = static_cast<unsigned char*>(internal_malloc(compressedSize));
    if (compressed == nullptr) {
        internal_free(name);
        return -1;
    }

    bool loaded = (dbGetFileContents(name, compressed) == 0);
    internal_free(name);
    if (!loaded) {
        internal_free(compressed);
        return -1;
    }

    CompressedMemoryReader reader { compressed, compressedSize, 0 };
    int channels = 0, sampleRate = 0, sampleCount = 0;
    SoundDecoder* decoder = soundDecoderInit(readFromMemory, &reader, &channels, &sampleRate, &sampleCount);
    if (decoder == nullptr) {
        internal_free(compressed);
        return -1;
    }

    size_t decoded = soundDecoderDecode(decoder, data, static_cast<size_t>(pcmSize));
    soundDecoderFree(decoder);
    internal_free(compressed);

    if (decoded < static_cast<size_t>(pcmSize)) {
        memset(data + decoded, 0, static_cast<size_t>(pcmSize) - decoded);
    }

    *sizePtr = pcmSize;
    return 0;
}

// 0x4A94CC
static void soundEffectsCacheFreeImpl(void* ptr)
{
    internal_free(ptr);
}

// 0x4A94D4
static int soundEffectsCacheCreateHandles()
{
    soundEffectsCapacity = audioChannelsGetCount(AUDIO_CHANNEL_SFX);
    gSoundEffects = (SoundEffect*)internal_malloc(sizeof(*gSoundEffects) * soundEffectsCapacity);
    if (gSoundEffects == nullptr) {
        soundEffectsCapacity = 0;
        return -1;
    }

    for (int index = 0; index < soundEffectsCapacity; index++) {
        SoundEffect* soundEffect = &(gSoundEffects[index]);
        soundEffect->used = false;
    }

    _sfxc_files_open = 0;

    return 0;
}

// 0x4A9518
static void soundEffectsCacheFreeHandles()
{
    if (_sfxc_files_open) {
        for (int index = 0; index < soundEffectsCapacity; index++) {
            SoundEffect* soundEffect = &(gSoundEffects[index]);
            if (soundEffect->used) {
                soundEffectsCacheFileClose(index);
            }
        }
    }

    internal_free(gSoundEffects);
    gSoundEffects = nullptr;
    soundEffectsCapacity = 0;
}

// 0x4A9550
static int soundEffectsCreate(int* handlePtr, int tag, void* data, CacheEntry* cacheHandle)
{
    if (_sfxc_files_open >= soundEffectsCapacity) {
        return -1;
    }

    SoundEffect* soundEffect;
    int index;
    for (index = 0; index < soundEffectsCapacity; index++) {
        soundEffect = &(gSoundEffects[index]);
        if (!soundEffect->used) {
            break;
        }
    }

    if (index == soundEffectsCapacity) {
        return -1;
    }

    soundEffect->used = true;
    soundEffect->cacheHandle = cacheHandle;
    soundEffect->tag = tag;

    soundEffectsListGetDataSize(tag, &(soundEffect->dataSize));
    soundEffectsListGetFileSize(tag, &(soundEffect->fileSize));

    soundEffect->position = 0;

    soundEffect->data = (unsigned char*)data;

    *handlePtr = index;

    return 0;
}

// 0x4A961C
static bool soundEffectsIsValidHandle(int handle)
{
    if (handle < 0 || handle >= soundEffectsCapacity) {
        return false;
    }

    SoundEffect* soundEffect = &gSoundEffects[handle];

    if (!soundEffect->used) {
        return false;
    }

    if (soundEffect->dataSize < soundEffect->position) {
        return false;
    }

    return soundEffectsListIsValidTag(soundEffect->tag);
}

} // namespace fallout
