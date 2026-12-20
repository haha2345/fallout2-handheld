// Tests for sfall's virtual filesystem (src/sfall_filesystem.cc).

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "sfall_filesystem.h"

using namespace fallout;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition);     \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (false)

namespace {

std::map<std::string, std::vector<uint8_t>> gMockFiles;
int gArtCacheFlushCount = 0;

std::string normalizeMockPath(const char* path)
{
    std::string out = path != nullptr ? path : "";
    for (char& ch : out) {
        if (ch == '/') {
            ch = '\\';
        } else if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

} // namespace

namespace fallout {

void artCacheFlush()
{
    gArtCacheFlushCount++;
}

int dbGetFileSize(const char* filePath, int* sizePtr)
{
    auto it = gMockFiles.find(normalizeMockPath(filePath));
    if (it == gMockFiles.end()) {
        return -1;
    }
    *sizePtr = static_cast<int>(it->second.size());
    return 0;
}

int dbGetFileContents(const char* filePath, void* ptr)
{
    auto it = gMockFiles.find(normalizeMockPath(filePath));
    if (it == gMockFiles.end()) {
        return -1;
    }
    if (!it->second.empty()) {
        memcpy(ptr, it->second.data(), it->second.size());
    }
    return 0;
}

} // namespace fallout

static void testCreateAndFindAndReset()
{
    sfallFileSystemReset();
    gArtCacheFlushCount = 0;

    CHECK(sfallFileSystemCreate(nullptr, 4) == -1);
    CHECK(sfallFileSystemCreate("", 4) == -1);
    CHECK(sfallFileSystemCreate("data\\neg.bin", -1) == -1);
    CHECK(sfallFileSystemFind(nullptr) == -1);
    CHECK(sfallFileSystemFind("") == -1);
    CHECK(sfallFileSystemFind("data\\missing.bin") == -1);

    int id = sfallFileSystemCreate("Data/Test.Bin", 6);
    CHECK(id >= 0);
    CHECK(gArtCacheFlushCount == 1);
    CHECK(sfallFileSystemFind("data\\test.bin") == id);
    CHECK(sfallFileSystemFind("DATA/TEST.BIN") == id);
    CHECK(sfallFileSystemCreate("data\\test.bin", 99) == id);
    CHECK(sfallFileSystemSize(id) == 6);
    CHECK(sfallFileSystemPos(id) == 0);

    // Zero-initialized bytes.
    for (int i = 0; i < 6; i++) {
        CHECK(sfallFileSystemReadByte(id) == 0);
    }
    CHECK(sfallFileSystemPos(id) == 6);

    // fs_create entries must not resolve as an empty alias path.
    char resolved[128] = {};
    CHECK(!sfallFileSystemResolveAlias("data\\test.bin", resolved, sizeof(resolved)));

    // Zero-length created file.
    int emptyId = sfallFileSystemCreate("data\\empty.bin", 0);
    CHECK(emptyId >= 0 && emptyId != id);
    CHECK(sfallFileSystemSize(emptyId) == 0);
    CHECK(sfallFileSystemPos(emptyId) == 0);
    CHECK(sfallFileSystemReadByte(emptyId) == 0);

    sfallFileSystemReset();
    CHECK(sfallFileSystemFind("data\\test.bin") == -1);
    CHECK(sfallFileSystemSize(id) == -1);
    CHECK(sfallFileSystemPos(id) == -1);
}

static void testSeekAndResizeAndDelete()
{
    sfallFileSystemReset();

    int id = sfallFileSystemCreate("data\\rw.bin", 4);
    CHECK(id >= 0);

    // Invalid IDs are safe no-ops / return sentinels.
    CHECK(sfallFileSystemSize(-1) == -1);
    CHECK(sfallFileSystemPos(-1) == -1);
    CHECK(sfallFileSystemSize(999) == -1);
    CHECK(sfallFileSystemPos(999) == -1);
    sfallFileSystemSeek(-1, 2);
    sfallFileSystemSeek(999, 2);
    sfallFileSystemResize(-1, 10);
    sfallFileSystemResize(999, 10);
    sfallFileSystemWriteByte(-1, 0xAB);
    sfallFileSystemWriteByte(999, 0xAB);
    CHECK(sfallFileSystemReadByte(-1) == 0);
    CHECK(sfallFileSystemReadShort(-1) == 0);
    CHECK(sfallFileSystemReadInt(-1) == 0);
    CHECK(sfallFileSystemReadFloat(-1) == 0.0f);
    sfallFileSystemDelete(-1);
    sfallFileSystemDelete(999);

    sfallFileSystemWriteInt(id, 0x11223344);
    CHECK(sfallFileSystemPos(id) == 4);

    // Seek clamping.
    sfallFileSystemSeek(id, -10);
    CHECK(sfallFileSystemPos(id) == 0);
    sfallFileSystemSeek(id, 100);
    CHECK(sfallFileSystemPos(id) == 4);
    sfallFileSystemSeek(id, 2);
    CHECK(sfallFileSystemPos(id) == 2);

    // fs_resize(id, -1) marks save persistence without altering size/data.
    sfallFileSystemResize(id, -1);
    CHECK(sfallFileSystemSize(id) == 4);
    CHECK(sfallFileSystemPos(id) == 2);
    sfallFileSystemSeek(id, 0);
    CHECK(sfallFileSystemReadInt(id) == 0x11223344);

    // fs_resize(id, -2) is ignored.
    sfallFileSystemResize(id, -2);
    CHECK(sfallFileSystemSize(id) == 4);

    // Shrink clamps pos.
    sfallFileSystemSeek(id, 4);
    sfallFileSystemResize(id, 2);
    CHECK(sfallFileSystemSize(id) == 2);
    CHECK(sfallFileSystemPos(id) == 2);

    // Grow zero-fills new tail.
    sfallFileSystemResize(id, 6);
    CHECK(sfallFileSystemSize(id) == 6);
    sfallFileSystemSeek(id, 0);
    CHECK(sfallFileSystemReadByte(id) == 0x44);
    CHECK(sfallFileSystemReadByte(id) == 0x33);
    CHECK(sfallFileSystemReadByte(id) == 0x00);
    CHECK(sfallFileSystemReadByte(id) == 0x00);
    CHECK(sfallFileSystemReadByte(id) == 0x00);
    CHECK(sfallFileSystemReadByte(id) == 0x00);

    // Resize to 0.
    sfallFileSystemResize(id, 0);
    CHECK(sfallFileSystemSize(id) == 0);
    CHECK(sfallFileSystemPos(id) == 0);

    // Delete and slot reuse.
    sfallFileSystemDelete(id);
    sfallFileSystemDelete(id); // double delete safe
    CHECK(sfallFileSystemFind("data\\rw.bin") == -1);
    CHECK(sfallFileSystemSize(id) == -1);
    CHECK(sfallFileSystemPos(id) == -1);

    int reusedId = sfallFileSystemCreate("data\\reused.bin", 3);
    CHECK(reusedId == id);
    CHECK(sfallFileSystemSize(reusedId) == 3);
    CHECK(sfallFileSystemPos(reusedId) == 0);
}

static void testNumericReadWriteEndiannessAndBounds()
{
    sfallFileSystemReset();

    int id = sfallFileSystemCreate("data\\num.bin", 0);
    CHECK(id >= 0);

    // Auto-grow on writes past EOF.
    sfallFileSystemWriteByte(id, 0xFF);
    sfallFileSystemWriteByte(id, 0x80);
    sfallFileSystemWriteShort(id, -12345); // 0xCFC7 -> C7 CF in LE
    sfallFileSystemWriteInt(id, 0x12345678); // 78 56 34 12 in LE
    sfallFileSystemWriteInt(id, -42);
    const float sampleFloat = -3.25f;
    sfallFileSystemWriteFloat(id, sampleFloat);

    CHECK(sfallFileSystemSize(id) == 16);
    CHECK(sfallFileSystemPos(id) == 16);

    // Verify raw little-endian bytes.
    sfallFileSystemSeek(id, 0);
    CHECK(sfallFileSystemReadByte(id) == 0xFF);
    CHECK(sfallFileSystemReadByte(id) == 0x80);
    CHECK(sfallFileSystemReadByte(id) == 0xC7);
    CHECK(sfallFileSystemReadByte(id) == 0xCF);
    CHECK(sfallFileSystemReadByte(id) == 0x78);
    CHECK(sfallFileSystemReadByte(id) == 0x56);
    CHECK(sfallFileSystemReadByte(id) == 0x34);
    CHECK(sfallFileSystemReadByte(id) == 0x12);

    // Verify typed reads.
    sfallFileSystemSeek(id, 2);
    CHECK(sfallFileSystemReadShort(id) == -12345);
    CHECK(sfallFileSystemReadInt(id) == 0x12345678);
    CHECK(sfallFileSystemReadInt(id) == -42);
    CHECK(sfallFileSystemReadFloat(id) == sampleFloat);
    CHECK(sfallFileSystemPos(id) == 16);

    // EOF reads return 0 without advancing pos.
    CHECK(sfallFileSystemReadByte(id) == 0);
    CHECK(sfallFileSystemReadShort(id) == 0);
    CHECK(sfallFileSystemReadInt(id) == 0);
    CHECK(sfallFileSystemReadFloat(id) == 0.0f);
    CHECK(sfallFileSystemPos(id) == 16);

    // Partial EOF reads return 0 without advancing pos.
    sfallFileSystemSeek(id, 15);
    CHECK(sfallFileSystemReadShort(id) == 0);
    CHECK(sfallFileSystemPos(id) == 15);
    sfallFileSystemSeek(id, 13);
    CHECK(sfallFileSystemReadInt(id) == 0);
    CHECK(sfallFileSystemPos(id) == 13);
    CHECK(sfallFileSystemReadFloat(id) == 0.0f);
    CHECK(sfallFileSystemPos(id) == 13);
}

static void testStringAndBString()
{
    sfallFileSystemReset();

    int id = sfallFileSystemCreate("data\\str.bin", 8);
    CHECK(id >= 0);

    // Fill with sentinel 'Z'.
    for (int i = 0; i < 8; i++) {
        sfallFileSystemWriteByte(id, 'Z');
    }

    // fs_write_string writes null terminator.
    sfallFileSystemSeek(id, 0);
    sfallFileSystemWriteString(id, "AB");
    CHECK(sfallFileSystemPos(id) == 3);
    sfallFileSystemSeek(id, 0);
    CHECK(sfallFileSystemReadByte(id) == 'A');
    CHECK(sfallFileSystemReadByte(id) == 'B');
    CHECK(sfallFileSystemReadByte(id) == '\0');
    CHECK(sfallFileSystemReadByte(id) == 'Z');

    // fs_write_bstring does NOT write null terminator.
    sfallFileSystemSeek(id, 4);
    sfallFileSystemWriteBString(id, "CD");
    CHECK(sfallFileSystemPos(id) == 6);
    sfallFileSystemSeek(id, 4);
    CHECK(sfallFileSystemReadByte(id) == 'C');
    CHECK(sfallFileSystemReadByte(id) == 'D');
    CHECK(sfallFileSystemReadByte(id) == 'Z');

    // Empty strings and null pointers.
    sfallFileSystemSeek(id, 6);
    sfallFileSystemWriteBString(id, "");
    CHECK(sfallFileSystemPos(id) == 6);
    sfallFileSystemWriteString(id, nullptr);
    sfallFileSystemWriteBString(id, nullptr);
    CHECK(sfallFileSystemPos(id) == 6);
    sfallFileSystemWriteString(id, "");
    CHECK(sfallFileSystemPos(id) == 7);
    sfallFileSystemSeek(id, 6);
    CHECK(sfallFileSystemReadByte(id) == '\0');
    CHECK(sfallFileSystemReadByte(id) == 'Z');
}

static void testCopyAliasAndFrmPatchScenario()
{
    sfallFileSystemReset();
    gMockFiles.clear();

    // Missing source fails.
    CHECK(sfallFileSystemCopy("art\\a.frm", "art\\missing.frm") == -1);
    CHECK(sfallFileSystemCopy(nullptr, "art\\src.frm") == -1);
    CHECK(sfallFileSystemCopy("art\\a.frm", nullptr) == -1);

    // Mock FRM header (fps big-endian uint16 at offset 4: 0x00, 0x0A = 10 fps).
    gMockFiles["art\\critters\\magoriba.frm"] = { 0x00, 0x00, 0x00, 0x04, 0x00, 0x0A, 0x00, 0x00 };
    gMockFiles["sound\\sfx\\boom.acm"] = { 0x01, 0x02 };

    // Distinct alias resolves.
    int aliasId = sfallFileSystemCopy("art\\critters\\alias.frm", "art\\critters\\magoriba.frm");
    CHECK(aliasId >= 0);
    char resolved[128] = {};
    CHECK(sfallFileSystemResolveAlias("ART/CRITTERS/ALIAS.FRM", resolved, sizeof(resolved)));
    CHECK(strcmp(resolved, "art\\critters\\magoriba.frm") == 0);

    // SFX paths do not resolve aliases.
    int sfxId = sfallFileSystemCopy("sound\\sfx\\other.acm", "sound\\sfx\\boom.acm");
    CHECK(sfxId >= 0);
    CHECK(!sfallFileSystemResolveAlias("sound\\sfx\\other.acm", resolved, sizeof(resolved)));

    // Same-path copy (differing only in case/slash) must not self-resolve.
    int frmId = sfallFileSystemCopy("ART/CRITTERS/MAGORIBA.FRM", "art\\critters\\magoriba.frm");
    CHECK(frmId >= 0);
    CHECK(!sfallFileSystemResolveAlias("art\\critters\\magoriba.frm", resolved, sizeof(resolved)));
    CHECK(sfallFileSystemSize(frmId) == 8);

    // Seek to offset 4, read original fps bytes, patch to 20 fps.
    sfallFileSystemSeek(frmId, 4);
    CHECK(sfallFileSystemPos(frmId) == 4);
    CHECK(sfallFileSystemReadByte(frmId) == 0x00);
    CHECK(sfallFileSystemReadByte(frmId) == 0x0A);

    sfallFileSystemSeek(frmId, 4);
    sfallFileSystemWriteByte(frmId, 0x00);
    sfallFileSystemWriteByte(frmId, 0x14);

    sfallFileSystemSeek(frmId, 4);
    CHECK(sfallFileSystemReadByte(frmId) == 0x00);
    CHECK(sfallFileSystemReadByte(frmId) == 0x14);

    // Unmodified alias must NOT report modified data.
    std::vector<uint8_t> modifiedData;
    CHECK(!sfallFileSystemGetModifiedData("art\\critters\\alias.frm", &modifiedData));

    // SFX paths must NOT serve modified data.
    sfallFileSystemWriteByte(sfxId, 0x99);
    CHECK(!sfallFileSystemGetModifiedData("sound\\sfx\\other.acm", &modifiedData));

    // Modified copy serves patched bytes (case/slash insensitive) as a snapshot copy.
    CHECK(sfallFileSystemGetModifiedData("art/critters/magoriba.frm", &modifiedData));
    CHECK(modifiedData.size() == 8);
    CHECK(modifiedData[4] == 0x00 && modifiedData[5] == 0x14);

    // Subsequent writes/deletes must not alter an already returned snapshot.
    sfallFileSystemWriteByte(frmId, 0xEE);
    sfallFileSystemDelete(frmId);
    CHECK(modifiedData[6] == 0x00);
    CHECK(!sfallFileSystemGetModifiedData("art\\critters\\magoriba.frm", &modifiedData));

    // fs_create entries are immediately visible as modified data (including 0-byte resize).
    int createdId = sfallFileSystemCreate("data\\vfs_created.bin", 3);
    CHECK(createdId >= 0);
    sfallFileSystemWriteBString(createdId, "Hi!");
    CHECK(sfallFileSystemGetModifiedData("DATA/VFS_CREATED.BIN", &modifiedData));
    CHECK(modifiedData.size() == 3 && memcmp(modifiedData.data(), "Hi!", 3) == 0);
    sfallFileSystemResize(createdId, 0);
    CHECK(sfallFileSystemGetModifiedData("data\\vfs_created.bin", &modifiedData));
    CHECK(modifiedData.empty());
}

int main()
{
    testCreateAndFindAndReset();
    testSeekAndResizeAndDelete();
    testNumericReadWriteEndiannessAndBounds();
    testStringAndBString();
    testCopyAliasAndFrmPatchScenario();
    printf("sfall_filesystem_test: ok\n");
    return 0;
}
