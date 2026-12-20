#include "sfall_filesystem.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "art.h"
#include "db.h"
#include "platform_compat.h"

namespace fallout {

typedef struct SfallFileSystemEntry {
    bool active = false;
    bool loaded = false;
    bool modified = false;
    bool persistInSave = false;
    std::string path;
    std::string source;
    std::string normalizedPath;
    size_t initialSize = 0;
    size_t pos = 0;
    std::vector<uint8_t> data;
} SfallFileSystemEntry;

static std::vector<SfallFileSystemEntry> entries;

static std::string normalizePath(const char* path)
{
    std::string normalized = path != nullptr ? path : "";
    for (char& ch : normalized) {
        if (ch == '/') {
            ch = '\\';
        } else if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return normalized;
}

static bool isSoundEffectsPath(const std::string& normalizedPath)
{
    return normalizedPath.rfind("sound\\sfx\\", 0) == 0;
}

static int findEntryIndex(const char* path)
{
    if (path == nullptr || path[0] == '\0') {
        return -1;
    }

    std::string normalized = normalizePath(path);
    for (size_t index = 0; index < entries.size(); index++) {
        if (entries[index].active && entries[index].normalizedPath == normalized) {
            return static_cast<int>(index);
        }
    }

    return -1;
}

static SfallFileSystemEntry* getEntry(int id)
{
    if (id < 0 || static_cast<size_t>(id) >= entries.size() || !entries[id].active) {
        return nullptr;
    }
    return &entries[id];
}

static int insertEntry(SfallFileSystemEntry&& entry)
{
    for (size_t index = 0; index < entries.size(); index++) {
        if (!entries[index].active) {
            entries[index] = std::move(entry);
            artCacheFlush();
            return static_cast<int>(index);
        }
    }

    entries.push_back(std::move(entry));
    artCacheFlush();
    return static_cast<int>(entries.size() - 1);
}

static size_t entrySize(const SfallFileSystemEntry& entry)
{
    return entry.loaded ? entry.data.size() : entry.initialSize;
}

static void ensureLoaded(SfallFileSystemEntry& entry)
{
    if (entry.loaded) {
        return;
    }

    entry.data.assign(entry.initialSize, 0);
    if (entry.initialSize > 0 && !entry.source.empty()) {
        dbGetFileContents(entry.source.c_str(), entry.data.data());
    }
    entry.loaded = true;
}

static bool readBytes(int id, uint8_t* out, size_t count)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr) {
        return false;
    }

    size_t size = entrySize(*entry);
    if (entry->pos > size || size - entry->pos < count) {
        return false;
    }

    ensureLoaded(*entry);
    if (count > 0) {
        memcpy(out, entry->data.data() + entry->pos, count);
        entry->pos += count;
    }
    return true;
}

static void writeBytes(int id, const uint8_t* bytes, size_t count)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr || count == 0 || bytes == nullptr) {
        return;
    }

    if (entry->pos > static_cast<size_t>(INT_MAX) || count > static_cast<size_t>(INT_MAX) - entry->pos) {
        return;
    }

    ensureLoaded(*entry);

    size_t endPos = entry->pos + count;
    if (endPos > entry->data.size()) {
        entry->data.resize(endPos, 0);
    }

    memcpy(entry->data.data() + entry->pos, bytes, count);
    entry->pos = endPos;

    if (!entry->modified) {
        entry->modified = true;
        artCacheFlush();
    }
}

int sfallFileSystemCreate(const char* path, int size)
{
    if (path == nullptr || path[0] == '\0' || size < 0) {
        return -1;
    }

    int existingIndex = findEntryIndex(path);
    if (existingIndex != -1) {
        return existingIndex;
    }

    SfallFileSystemEntry entry;
    entry.active = true;
    entry.loaded = true;
    entry.modified = true;
    entry.path = path;
    entry.normalizedPath = normalizePath(path);
    entry.initialSize = static_cast<size_t>(size);
    entry.pos = 0;
    entry.data.assign(entry.initialSize, 0);

    return insertEntry(std::move(entry));
}

int sfallFileSystemCopy(const char* path, const char* source)
{
    if (path == nullptr || path[0] == '\0' || source == nullptr || source[0] == '\0') {
        return -1;
    }

    int existingIndex = findEntryIndex(path);
    if (existingIndex != -1) {
        return existingIndex;
    }

    int fileSize = 0;
    if (dbGetFileSize(source, &fileSize) != 0 || fileSize < 0) {
        return -1;
    }

    SfallFileSystemEntry entry;
    entry.active = true;
    entry.loaded = false;
    entry.modified = false;
    entry.path = path;
    entry.source = normalizePath(source);
    entry.normalizedPath = normalizePath(path);
    entry.initialSize = static_cast<size_t>(fileSize);
    entry.pos = 0;

    return insertEntry(std::move(entry));
}

int sfallFileSystemFind(const char* path)
{
    return findEntryIndex(path);
}

void sfallFileSystemDelete(int id)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr) {
        return;
    }

    entry->active = false;
    entry->loaded = false;
    entry->modified = false;
    entry->persistInSave = false;
    entry->path.clear();
    entry->source.clear();
    entry->normalizedPath.clear();
    entry->initialSize = 0;
    entry->pos = 0;
    entry->data.clear();
    artCacheFlush();
}

void sfallFileSystemReset()
{
    if (entries.empty()) {
        return;
    }

    entries.clear();
    artCacheFlush();
}

int sfallFileSystemSize(int id)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr) {
        return -1;
    }

    size_t size = entrySize(*entry);
    return size > static_cast<size_t>(INT_MAX) ? INT_MAX : static_cast<int>(size);
}

int sfallFileSystemPos(int id)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr) {
        return -1;
    }

    return entry->pos > static_cast<size_t>(INT_MAX) ? INT_MAX : static_cast<int>(entry->pos);
}

void sfallFileSystemSeek(int id, int pos)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr) {
        return;
    }

    size_t size = entrySize(*entry);
    if (pos <= 0) {
        entry->pos = 0;
    } else if (static_cast<size_t>(pos) > size) {
        entry->pos = size;
    } else {
        entry->pos = static_cast<size_t>(pos);
    }
}

void sfallFileSystemResize(int id, int size)
{
    SfallFileSystemEntry* entry = getEntry(id);
    if (entry == nullptr) {
        return;
    }

    // sfall convention: fs_resize(id, -1) flags the virtual file to be
    // persisted in save games without altering its contents or size.
    if (size == -1) {
        entry->persistInSave = true;
        return;
    }

    if (size < -1) {
        return;
    }

    size_t newSize = static_cast<size_t>(size);
    if (newSize == 0) {
        entry->data.clear();
        entry->loaded = true;
    } else {
        ensureLoaded(*entry);
        entry->data.resize(newSize, 0);
    }

    entry->initialSize = newSize;
    if (entry->pos > newSize) {
        entry->pos = newSize;
    }
    entry->modified = true;
    artCacheFlush();
}

int sfallFileSystemReadByte(int id)
{
    uint8_t byte = 0;
    if (!readBytes(id, &byte, 1)) {
        return 0;
    }
    return static_cast<int>(byte);
}

int sfallFileSystemReadShort(int id)
{
    uint8_t bytes[2] = { 0, 0 };
    if (!readBytes(id, bytes, sizeof(bytes))) {
        return 0;
    }
    uint16_t raw = static_cast<uint16_t>(bytes[0])
        | static_cast<uint16_t>(static_cast<uint16_t>(bytes[1]) << 8);
    int16_t value = 0;
    memcpy(&value, &raw, sizeof(value));
    return static_cast<int>(value);
}

int sfallFileSystemReadInt(int id)
{
    uint8_t bytes[4] = { 0, 0, 0, 0 };
    if (!readBytes(id, bytes, sizeof(bytes))) {
        return 0;
    }
    uint32_t raw = static_cast<uint32_t>(bytes[0])
        | (static_cast<uint32_t>(bytes[1]) << 8)
        | (static_cast<uint32_t>(bytes[2]) << 16)
        | (static_cast<uint32_t>(bytes[3]) << 24);
    int32_t value = 0;
    memcpy(&value, &raw, sizeof(value));
    return static_cast<int>(value);
}

float sfallFileSystemReadFloat(int id)
{
    uint8_t bytes[4] = { 0, 0, 0, 0 };
    if (!readBytes(id, bytes, sizeof(bytes))) {
        return 0.0f;
    }
    uint32_t raw = static_cast<uint32_t>(bytes[0])
        | (static_cast<uint32_t>(bytes[1]) << 8)
        | (static_cast<uint32_t>(bytes[2]) << 16)
        | (static_cast<uint32_t>(bytes[3]) << 24);
    float value = 0.0f;
    memcpy(&value, &raw, sizeof(value));
    return value;
}

void sfallFileSystemWriteByte(int id, int data)
{
    uint8_t byte = static_cast<uint8_t>(data & 0xFF);
    writeBytes(id, &byte, 1);
}

void sfallFileSystemWriteShort(int id, int data)
{
    uint16_t raw = static_cast<uint16_t>(data & 0xFFFF);
    uint8_t bytes[2] = {
        static_cast<uint8_t>(raw & 0xFF),
        static_cast<uint8_t>((raw >> 8) & 0xFF),
    };
    writeBytes(id, bytes, sizeof(bytes));
}

void sfallFileSystemWriteInt(int id, int data)
{
    uint32_t raw = static_cast<uint32_t>(data);
    uint8_t bytes[4] = {
        static_cast<uint8_t>(raw & 0xFF),
        static_cast<uint8_t>((raw >> 8) & 0xFF),
        static_cast<uint8_t>((raw >> 16) & 0xFF),
        static_cast<uint8_t>((raw >> 24) & 0xFF),
    };
    writeBytes(id, bytes, sizeof(bytes));
}

void sfallFileSystemWriteFloat(int id, float data)
{
    uint32_t raw = 0;
    memcpy(&raw, &data, sizeof(raw));
    uint8_t bytes[4] = {
        static_cast<uint8_t>(raw & 0xFF),
        static_cast<uint8_t>((raw >> 8) & 0xFF),
        static_cast<uint8_t>((raw >> 16) & 0xFF),
        static_cast<uint8_t>((raw >> 24) & 0xFF),
    };
    writeBytes(id, bytes, sizeof(bytes));
}

void sfallFileSystemWriteString(int id, const char* data)
{
    if (data == nullptr) {
        return;
    }
    writeBytes(id, reinterpret_cast<const uint8_t*>(data), strlen(data) + 1);
}

void sfallFileSystemWriteBString(int id, const char* data)
{
    if (data == nullptr) {
        return;
    }
    writeBytes(id, reinterpret_cast<const uint8_t*>(data), strlen(data));
}

bool sfallFileSystemGetModifiedData(const char* path, std::vector<uint8_t>* outData)
{
    if (path == nullptr || path[0] == '\0' || outData == nullptr) {
        return false;
    }

    std::string normalized = normalizePath(path);
    if (isSoundEffectsPath(normalized)) {
        return false;
    }

    int entryIndex = findEntryIndex(path);
    if (entryIndex == -1 || !entries[entryIndex].modified) {
        return false;
    }

    ensureLoaded(entries[entryIndex]);
    *outData = entries[entryIndex].data;
    return true;
}

bool sfallFileSystemResolveAlias(const char* path, char* resolvedPath, size_t resolvedPathSize)
{
    if (path == nullptr || path[0] == '\0' || resolvedPath == nullptr || resolvedPathSize == 0) {
        return false;
    }

    std::string normalized = normalizePath(path);
    if (isSoundEffectsPath(normalized)) {
        return false;
    }

    int entryIndex = findEntryIndex(path);
    if (entryIndex == -1 || entries[entryIndex].source.empty() || entries[entryIndex].source == normalized) {
        return false;
    }

    int written = snprintf(resolvedPath, resolvedPathSize, "%s", entries[entryIndex].source.c_str());
    return written >= 0 && static_cast<size_t>(written) < resolvedPathSize;
}

} // namespace fallout
