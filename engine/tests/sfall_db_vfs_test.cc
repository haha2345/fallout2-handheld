// End-to-end tests for db.cc reading modified sfall virtual filesystem entries.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "db.h"
#include "sfall_filesystem.h"
#include "xfile.h"

using namespace fallout;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition);     \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (false)

namespace {

std::map<std::string, std::vector<uint8_t>> gDiskFiles;
std::map<XFile*, std::pair<std::vector<uint8_t>, size_t>> gOpenDiskFiles;
std::string gLastOpenedPath;
int gDiskOpenCount = 0;

std::string norm(const char* p)
{
    std::string s = p != nullptr ? p : "";
    for (char& ch : s) {
        if (ch == '/') {
            ch = '\\';
        } else if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

} // namespace

namespace fallout {

void artCacheFlush()
{
}

XFile* xfileOpen(const char* filename, const char*)
{
    gLastOpenedPath = norm(filename);
    gDiskOpenCount++;
    auto it = gDiskFiles.find(gLastOpenedPath);
    if (it == gDiskFiles.end()) {
        return nullptr;
    }
    XFile* xf = new XFile {};
    xf->type = XFILE_TYPE_FILE;
    xf->file = nullptr;
    gOpenDiskFiles[xf] = { it->second, 0 };
    return xf;
}

int xfileClose(XFile* stream)
{
    auto it = gOpenDiskFiles.find(stream);
    if (it != gOpenDiskFiles.end()) {
        gOpenDiskFiles.erase(it);
        delete stream;
        return 0;
    }
    return EOF;
}

int xfilePrintFormattedArgs(XFile*, const char*, va_list) { return -1; }
int xfileReadChar(XFile*) { return EOF; }
char* xfileReadString(char*, int, XFile*) { return nullptr; }
int xfileWriteString(const char*, XFile*) { return -1; }
int xfileWriteChar(int, XFile*) { return -1; }

size_t xfileRead(void* ptr, size_t size, size_t count, XFile* stream)
{
    auto it = gOpenDiskFiles.find(stream);
    if (it == gOpenDiskFiles.end() || size == 0 || count == 0) {
        return 0;
    }
    auto& data = it->second.first;
    size_t& pos = it->second.second;
    size_t req = size * count;
    size_t avail = pos < data.size() ? data.size() - pos : 0;
    size_t n = req < avail ? req : avail;
    if (n > 0) {
        memcpy(ptr, data.data() + pos, n);
        pos += n;
    }
    return n / size;
}

size_t xfileWrite(const void*, size_t, size_t, XFile*) { return 0; }
int xfileSeek(XFile*, long, int) { return -1; }
long xfileTell(XFile*) { return -1; }
void xfileRewind(XFile*) {}
int xfileEof(XFile*) { return 1; }

long xfileGetSize(XFile* stream)
{
    auto it = gOpenDiskFiles.find(stream);
    return it != gOpenDiskFiles.end() ? static_cast<long>(it->second.first.size()) : -1;
}

bool xbaseOpen(const char*) { return false; }
bool xbaseReopenAll(char*) { return false; }
bool xlistInit(const char*, XList*) { return false; }
void xlistFree(XList*) {}

} // namespace fallout

static void testSelfCopyPatchReadThrough()
{
    sfallFileSystemReset();
    gDiskFiles.clear();
    gDiskOpenCount = 0;

    // Mock FRM: 4-byte version (big-endian 0x00000004) + 2-byte fps (0x000A = 10) + 2 pad bytes.
    gDiskFiles["art\\critters\\magoriba.frm"] = { 0x00, 0x00, 0x00, 0x04, 0x00, 0x0A, 0x00, 0x00 };

    // Copy to same path (gl_k_goris_derobing / gl_k_walking_speed pattern).
    int id = sfallFileSystemCopy("art\\critters\\magoriba.frm", "art\\critters\\magoriba.frm");
    CHECK(id >= 0);

    // Before mutation, fileOpen still goes to disk (unmodified alias fast path).
    int opensBefore = gDiskOpenCount;
    int diskSize = -1;
    CHECK(dbGetFileSize("art\\critters\\magoriba.frm", &diskSize) == 0);
    CHECK(diskSize == 8);
    CHECK(gDiskOpenCount > opensBefore);

    // Patch fps at offset 4 from 10 to 20.
    sfallFileSystemSeek(id, 4);
    sfallFileSystemWriteByte(id, 0x00);
    sfallFileSystemWriteByte(id, 0x14);

    // After mutation, dbGetFileSize, dbGetFileContents, and fileOpen serve VFS bytes without hitting disk.
    opensBefore = gDiskOpenCount;
    int vfsSize = -1;
    CHECK(dbGetFileSize("ART/CRITTERS/MAGORIBA.FRM", &vfsSize) == 0);
    CHECK(vfsSize == 8);
    CHECK(gDiskOpenCount == opensBefore);

    uint8_t buf[8] = {};
    CHECK(dbGetFileContents("art\\critters\\magoriba.frm", buf) == 0);
    CHECK(buf[4] == 0x00 && buf[5] == 0x14);
    CHECK(gDiskOpenCount == opensBefore);

    // Stream operations: fileOpen, fileReadInt32 (big-endian), fileReadInt16, fileSeek, fileTell, fileRewind, fileEof.
    File* stream = fileOpen("art\\critters\\magoriba.frm", "rb");
    CHECK(stream != nullptr);
    CHECK(fileGetSize(stream) == 8);
    CHECK(fileTell(stream) == 0);

    int version = 0;
    CHECK(fileReadInt32(stream, &version) == 0);
    CHECK(version == 4);

    short fps = 0;
    CHECK(fileReadInt16(stream, &fps) == 0);
    CHECK(fps == 20);
    CHECK(fileTell(stream) == 6);

    // Modify & delete VFS entry while stream is open -> snapshot remains intact.
    sfallFileSystemWriteByte(id, 0xFF);
    sfallFileSystemDelete(id);
    CHECK(fileSeek(stream, 6, SEEK_SET) == 0);
    CHECK(fileReadChar(stream) == 0x00);
    CHECK(fileReadChar(stream) == 0x00);
    CHECK(fileReadChar(stream) == EOF);
    CHECK(fileEof(stream) == 1);

    fileRewind(stream);
    CHECK(fileTell(stream) == 0);
    CHECK(fileEof(stream) == 0);

    CHECK(fileSeek(stream, -1, SEEK_SET) == -1);
    CHECK(fileSeek(stream, 0, SEEK_END) == 0);
    CHECK(fileTell(stream) == 8);
    CHECK(fileClose(stream) == 0);

    // After deletion, reads hit disk again with original bytes.
    memset(buf, 0, sizeof(buf));
    CHECK(dbGetFileContents("art\\critters\\magoriba.frm", buf) == 0);
    CHECK(buf[5] == 0x0A);
}

static void testCreatedFileAndReadString()
{
    sfallFileSystemReset();

    int id = sfallFileSystemCreate("data\\test.txt", 0);
    CHECK(id >= 0);
    sfallFileSystemWriteBString(id, "line1\nline2");

    File* stream = fileOpen("data/test.txt", "rt");
    CHECK(stream != nullptr);

    char line[32] = {};
    CHECK(fileReadString(line, sizeof(line), stream) != nullptr);
    CHECK(strcmp(line, "line1\n") == 0);
    CHECK(fileReadString(line, sizeof(line), stream) != nullptr);
    CHECK(strcmp(line, "line2") == 0);
    CHECK(fileReadString(line, sizeof(line), stream) == nullptr);
    CHECK(fileEof(stream) == 1);
    CHECK(fileClose(stream) == 0);
}

int main()
{
    testSelfCopyPatchReadThrough();
    testCreatedFileAndReadString();
    printf("sfall_db_vfs_test: ok\n");
    return 0;
}
