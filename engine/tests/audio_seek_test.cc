// Behavior tests for audioSeek on compressed (ACM) sounds and paired
// allocation/free cleanup. Uses in-memory stubs for File* IO and ACM decoding
// so tests are deterministic and need no disk or real compressed assets.

#include "audio.h"
#include "db.h"
#include "debug.h"
#include "memory_manager.h"
#include "ogg_decoder.h"
#include "sound_decoder.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

namespace {

constexpr size_t kSourcePcmSize = 200000; // 100,000 samples * 2 bytes

unsigned char gSourcePcm[kSourcePcmSize];

struct FakeFileState {
    size_t pos = 0;
};

struct FakeDecoderState {
    size_t pos = 0;
};

struct FakeFileSlot {
    int id;
};

FakeFileSlot gFakeFileSlot { 1 };
std::unordered_map<fallout::File*, FakeFileState> gOpenFiles;
std::unordered_map<void*, size_t> gLiveAllocations;

void resetSourcePcm()
{
    for (size_t i = 0; i < kSourcePcmSize; ++i) {
        gSourcePcm[i] = static_cast<unsigned char>((i * 7) % 251 + 1);
    }
}

bool isCompressedName(const char* path)
{
    const char* dot = path != nullptr ? strrchr(path, '.') : nullptr;
    return dot != nullptr && (strcmp(dot, ".acm") == 0 || strcmp(dot, ".ACM") == 0);
}

bool queryCompressed(char* filePath)
{
    return isCompressedName(filePath);
}

} // namespace

namespace fallout {

void* internal_malloc_safe(size_t size, const char*, int)
{
    void* p = malloc(size);
    if (p != nullptr) {
        gLiveAllocations[p] = size;
    }
    return p;
}

void* internal_realloc_safe(void* ptr, size_t size, const char*, int)
{
    if (ptr != nullptr) {
        gLiveAllocations.erase(ptr);
    }
    void* p = realloc(ptr, size);
    if (p != nullptr) {
        gLiveAllocations[p] = size;
    }
    return p;
}

void internal_free_safe(void* ptr, const char*, int)
{
    if (ptr != nullptr) {
        auto it = gLiveAllocations.find(ptr);
        if (it != gLiveAllocations.end()) {
            gLiveAllocations.erase(it);
        } else {
            fprintf(stderr, "audio_seek_test: internal_free_safe of untracked pointer %p\n", ptr);
        }
        free(ptr);
    }
}

int debugPrint(const char*, ...)
{
    return 0;
}

int compat_stricmp(const char* a, const char* b)
{
    while (*a != '\0' && *b != '\0') {
        unsigned char ca = static_cast<unsigned char>(*a);
        unsigned char cb = static_cast<unsigned char>(*b);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb) return static_cast<int>(ca) - static_cast<int>(cb);
        ++a; ++b;
    }
    return static_cast<int>(static_cast<unsigned char>(*a)) - static_cast<int>(static_cast<unsigned char>(*b));
}

File* fileOpen(const char*, const char*)
{
    gOpenFiles[reinterpret_cast<File*>(&gFakeFileSlot)] = FakeFileState {};
    return reinterpret_cast<File*>(&gFakeFileSlot);
}

int fileClose(File* stream)
{
    gOpenFiles.erase(stream);
    return 0;
}

size_t fileRead(void* buf, size_t size, size_t count, File* stream)
{
    auto it = gOpenFiles.find(stream);
    if (it == gOpenFiles.end()) {
        return 0;
    }
    size_t want = size * count;
    size_t remaining = (it->second.pos < kSourcePcmSize) ? (kSourcePcmSize - it->second.pos) : 0;
    if (want > remaining) {
        want = remaining;
    }
    if (want > 0) {
        memcpy(buf, gSourcePcm + it->second.pos, want);
    }
    it->second.pos += want;
    return want;
}

int fileSeek(File* stream, long offset, int origin)
{
    auto it = gOpenFiles.find(stream);
    if (it == gOpenFiles.end()) {
        return -1;
    }
    long base = 0;
    if (origin == SEEK_SET) base = 0;
    else if (origin == SEEK_CUR) base = static_cast<long>(it->second.pos);
    else if (origin == SEEK_END) base = static_cast<long>(kSourcePcmSize);
    long next = base + offset;
    if (next < 0) next = 0;
    it->second.pos = static_cast<size_t>(next);
    return 0;
}

long fileTell(File* stream)
{
    auto it = gOpenFiles.find(stream);
    return it == gOpenFiles.end() ? 0L : static_cast<long>(it->second.pos);
}

int fileGetSize(File*)
{
    return static_cast<int>(kSourcePcmSize);
}

bool oggDecoderIsFilePath(const char*)
{
    return false;
}

bool oggDecoderDecode(File*, AudioFileInfo*, unsigned char**, int*)
{
    return false;
}

SoundDecoder* soundDecoderInit(SoundDecoderReadProc*, void* data, int* channelsPtr, int* sampleRatePtr, int* sampleCountPtr)
{
    SoundDecoder* dec = static_cast<SoundDecoder*>(malloc(sizeof(SoundDecoder)));
    memset(dec, 0, sizeof(*dec));
    FakeDecoderState* st = static_cast<FakeDecoderState*>(malloc(sizeof(FakeDecoderState)));
    st->pos = 0;
    dec->data = st; // Used by our stub decode only; production readProc unused here.
    *channelsPtr = 1;
    *sampleRatePtr = 22050;
    *sampleCountPtr = static_cast<int>(kSourcePcmSize / 2);
    (void)data;
    return dec;
}

size_t soundDecoderDecode(SoundDecoder* dec, void* buffer, size_t size)
{
    FakeDecoderState* st = static_cast<FakeDecoderState*>(dec->data);
    size_t remaining = st->pos < kSourcePcmSize ? (kSourcePcmSize - st->pos) : 0;
    // Cap each stub read to 1024 bytes to model bounded small read chunks (and
    // to keep buggy callers from overflowing small temporary buffers).
    size_t n = size;
    if (n > remaining) n = remaining;
    if (n > 1024) n = 1024;
    if (n > 0) {
        memcpy(buffer, gSourcePcm + st->pos, n);
        st->pos += n;
    }
    return n;
}

void soundDecoderFree(SoundDecoder* dec)
{
    if (dec == nullptr) return;
    free(dec->data);
    free(dec);
}

SoundError soundSetDefaultFileIO(SoundOpenProc*, SoundCloseProc*, SoundReadProc*, SoundWriteProc*, SoundSeekProc*, SoundTellProc*, SoundFileLengthProc*)
{
    return SOUND_NO_ERROR;
}

} // namespace fallout

namespace {

int gFailures = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            fprintf(stderr, "audio_seek_test:%d: FAILED: %s\n", __LINE__, #cond);         \
            ++gFailures;                                                                   \
        }                                                                                  \
    } while (0)

} // namespace

int main()
{
    using namespace fallout;

    resetSourcePcm();
    CHECK(gLiveAllocations.empty());

    audioInit(queryCompressed);
    bool memBacked = false;
    AudioFileInfo info {};
    int handle = audioOpen("sfxtest.acm", &info, &memBacked);
    CHECK(handle > 0);

    if (handle > 0) {
        // Absolute seek to 10,000 must land exactly on byte 10,000.
        long p1 = audioSeek(handle, 10000, SEEK_SET);
        long t1 = audioTell(handle);
        CHECK(p1 == 10000);
        CHECK(t1 == 10000);

        // Reading after that seek must return source bytes starting at 10,000.
        unsigned char out[128];
        size_t got = audioRead(handle, out, sizeof(out));
        CHECK(got == sizeof(out));
        CHECK(memcmp(out, gSourcePcm + 10000, sizeof(out)) == 0);

        // Forward relative seek by +5000 from 10128 -> 15128.
        long baseBefore = audioTell(handle);
        long p2 = audioSeek(handle, 5000, SEEK_CUR);
        long t2 = audioTell(handle);
        CHECK(t2 == baseBefore + 5000);
        CHECK(p2 == t2);
        size_t got2 = audioRead(handle, out, sizeof(out));
        CHECK(got2 == sizeof(out));
        if (got2 == sizeof(out) && t2 >= 0 && static_cast<size_t>(t2) + sizeof(out) <= kSourcePcmSize) {
            CHECK(memcmp(out, gSourcePcm + t2, sizeof(out)) == 0);
        }

        audioClose(handle);
    }

    audioExit();

    // All temporary seek buffers, decoder states and gAudioList entries must be freed.
    CHECK(gLiveAllocations.empty());
    if (!gLiveAllocations.empty()) {
        fprintf(stderr, "audio_seek_test: leaked %zu tracked allocation block(s)\n", gLiveAllocations.size());
    }

    if (gFailures != 0) {
        fprintf(stderr, "audio_seek_test: %d check(s) FAILED\n", gFailures);
        return EXIT_FAILURE;
    }
    printf("audio_seek_test: ok\n");
    return EXIT_SUCCESS;
}
