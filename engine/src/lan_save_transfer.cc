#include "lan_save_transfer.h"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <map>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#if !defined(__EMSCRIPTEN__)
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#endif

#if !defined(LAN_SAVE_TRANSFER_LOGIC_ONLY)
#include <SDL.h>

#include "dev_autotest.h"
#include "exploration_ux_policy.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "kb.h"
#include "loadsave.h"
#include "mui.h"
#include "mui_draw.h"
#include "mui_notify.h"
#include "mui_skin.h"
#include "quest_tracker.h"
#include "save_storage.h"
#include "settings.h"
#endif

namespace fallout {

namespace lanTransferDetail {

namespace {

    constexpr std::uint16_t kMaxZipEntries = 4096u;

    std::uint16_t readLe16(const std::uint8_t* p)
    {
        return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
    }

    std::uint32_t readLe32(const std::uint8_t* p)
    {
        return static_cast<std::uint32_t>(p[0])
            | (static_cast<std::uint32_t>(p[1]) << 8)
            | (static_cast<std::uint32_t>(p[2]) << 16)
            | (static_cast<std::uint32_t>(p[3]) << 24);
    }

    std::string asciiLower(const std::string& s)
    {
        std::string out = s;
        for (char& ch : out) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return out;
    }

    std::string trimHttpLws(const std::string& s)
    {
        std::size_t start = 0;
        while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
            ++start;
        }
        std::size_t end = s.size();
        while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) {
            --end;
        }
        return s.substr(start, end - start);
    }

    bool isValidHeaderName(const std::string& name)
    {
        if (name.empty()) {
            return false;
        }
        for (unsigned char ch : name) {
            if (ch <= 0x20 || ch >= 0x7F || ch == ':') {
                return false;
            }
        }
        return true;
    }

    bool isSafeSlotFileName(const std::string& name)
    {
        if (name.empty() || name.size() > 64 || name[0] == '.') {
            return false;
        }
        for (char c : name) {
            unsigned char uc = static_cast<unsigned char>(c);
            if (c == '/' || c == '\\' || c == ':' || uc < 0x20 || uc == 0x7F) {
                return false;
            }
        }
        return true;
    }

    bool parseStrictUnsignedU64(const std::string& text, std::uint64_t* outValue)
    {
        if (text.empty() || outValue == nullptr) {
            return false;
        }
        std::uint64_t acc = 0;
        constexpr std::uint64_t kMaxU64 = ~static_cast<std::uint64_t>(0);
        for (char ch : text) {
            if (ch < '0' || ch > '9') {
                return false;
            }
            std::uint64_t digit = static_cast<std::uint64_t>(ch - '0');
            if (acc > (kMaxU64 - digit) / 10ULL) {
                return false;
            }
            acc = acc * 10ULL + digit;
        }
        *outValue = acc;
        return true;
    }

    bool isValidAuthorityToken(const std::string& auth)
    {
        if (auth.empty()) {
            return false;
        }
        for (unsigned char ch : auth) {
            if (ch <= 0x20 || ch >= 0x7F || ch == '/' || ch == '\\' || ch == '?' || ch == '#' || ch == '@') {
                return false;
            }
        }
        return true;
    }

    std::string stripDefaultPort(const std::string& lowerAuthority, const char* defaultPortSuffix)
    {
        std::size_t suffixLen = std::strlen(defaultPortSuffix);
        if (lowerAuthority.size() > suffixLen
            && lowerAuthority.compare(lowerAuthority.size() - suffixLen, suffixLen, defaultPortSuffix) == 0) {
            return lowerAuthority.substr(0, lowerAuthority.size() - suffixLen);
        }
        return lowerAuthority;
    }

    bool fillOsRandomBytes(std::uint8_t* dst, std::size_t count)
    {
        if (dst == nullptr || count == 0) {
            return false;
        }
#if defined(_WIN32)
        using BCryptGenRandomFn = long(__stdcall*)(void*, unsigned char*, unsigned long, unsigned long);
        HMODULE bcrypt = LoadLibraryA("bcrypt.dll");
        if (bcrypt != nullptr) {
            auto fn = reinterpret_cast<BCryptGenRandomFn>(reinterpret_cast<void*>(GetProcAddress(bcrypt, "BCryptGenRandom")));
            bool ok = (fn != nullptr && fn(nullptr, dst, static_cast<unsigned long>(count), 0x00000002UL) == 0);
            FreeLibrary(bcrypt);
            if (ok) {
                return true;
            }
        }
        using RtlGenRandomFn = unsigned char(__stdcall*)(void*, unsigned long);
        HMODULE advapi = LoadLibraryA("advapi32.dll");
        if (advapi != nullptr) {
            auto fn = reinterpret_cast<RtlGenRandomFn>(reinterpret_cast<void*>(GetProcAddress(advapi, "SystemFunction036")));
            bool ok = (fn != nullptr && fn(dst, static_cast<unsigned long>(count)) != 0);
            FreeLibrary(advapi);
            if (ok) {
                return true;
            }
        }
        return false;
#elif defined(__APPLE__)
        arc4random_buf(dst, count);
        return true;
#elif !defined(__EMSCRIPTEN__)
        int openFlags = O_RDONLY;
#ifdef O_CLOEXEC
        openFlags |= O_CLOEXEC;
#endif
        int fd = open("/dev/urandom", openFlags);
        if (fd < 0) {
            return false;
        }
        std::size_t got = 0;
        while (got < count) {
            ssize_t n = read(fd, dst + got, count - got);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                close(fd);
                return false;
            }
            if (n == 0) {
                close(fd);
                return false;
            }
            got += static_cast<std::size_t>(n);
        }
        close(fd);
        return true;
#else
        return false;
#endif
    }

    std::uint32_t nextSecureU32()
    {
        std::uint32_t val = 0;
        if (fillOsRandomBytes(reinterpret_cast<std::uint8_t*>(&val), sizeof(val))) {
            return val;
        }
        // Fallback if OS CSPRNG is unavailable: mix std::random_device with high-res clocks.
        std::random_device rd;
        std::uint64_t t1 = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        std::uint64_t t2 = static_cast<std::uint64_t>(std::chrono::system_clock::now().time_since_epoch().count());
        std::uint32_t mix = static_cast<std::uint32_t>(rd())
            ^ (static_cast<std::uint32_t>(rd()) * 2654435761u)
            ^ static_cast<std::uint32_t>(t1 ^ (t1 >> 32))
            ^ static_cast<std::uint32_t>(t2 ^ (t2 >> 32));
        return mix;
    }

} // namespace

HttpHeaderStatus findHeaderEndIncremental(
    const std::string& buf,
    std::size_t* scanOffset,
    std::size_t maxHeaderBytes,
    std::size_t* outHeaderEnd)
{
    if (scanOffset == nullptr || outHeaderEnd == nullptr) {
        return HttpHeaderStatus::BadRequest;
    }
    *outHeaderEnd = std::string::npos;

    std::size_t start = std::min(*scanOffset, buf.size());
    std::size_t found = buf.find("\r\n\r\n", start);
    if (found != std::string::npos) {
        if (found > maxHeaderBytes) {
            return HttpHeaderStatus::HeaderTooLarge;
        }
        *outHeaderEnd = found;
        *scanOffset = found;
        return HttpHeaderStatus::Ok;
    }

    if (buf.size() > maxHeaderBytes) {
        return HttpHeaderStatus::HeaderTooLarge;
    }
    // Keep the trailing 3 bytes in range so a "\r\n\r\n" split across recv calls is never missed.
    *scanOffset = buf.size() >= 3 ? (buf.size() - 3) : 0;
    return HttpHeaderStatus::Ok;
}

HttpHeaderStatus parseHttpHeaders(
    const std::string& headerBlock,
    std::size_t maxBodyBytes,
    ParsedHttpHeaders* out)
{
    if (out == nullptr || headerBlock.empty()) {
        return HttpHeaderStatus::BadRequest;
    }
    *out = ParsedHttpHeaders {};

    if (headerBlock.find('\0') != std::string::npos) {
        return HttpHeaderStatus::BadRequest;
    }

    std::size_t lineEnd = headerBlock.find("\r\n");
    std::string reqLine = (lineEnd == std::string::npos) ? headerBlock : headerBlock.substr(0, lineEnd);
    if (reqLine.find('\r') != std::string::npos || reqLine.find('\n') != std::string::npos) {
        return HttpHeaderStatus::BadRequest;
    }

    std::size_t sp1 = reqLine.find(' ');
    std::size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : reqLine.find(' ', sp1 + 1);
    std::size_t sp3 = (sp2 == std::string::npos) ? std::string::npos : reqLine.find(' ', sp2 + 1);
    if (sp1 == std::string::npos || sp1 == 0 || sp2 == std::string::npos || sp2 <= sp1 + 1 || sp3 != std::string::npos || sp2 + 1 >= reqLine.size()) {
        return HttpHeaderStatus::BadRequest;
    }

    out->method = reqLine.substr(0, sp1);
    out->target = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string version = reqLine.substr(sp2 + 1);

    for (char ch : out->method) {
        if (ch < 'A' || ch > 'Z') {
            return HttpHeaderStatus::BadRequest;
        }
    }
    if (out->target.empty() || out->target[0] != '/') {
        return HttpHeaderStatus::BadRequest;
    }
    if (version != "HTTP/1.1" && version != "HTTP/1.0") {
        return HttpHeaderStatus::BadRequest;
    }

    std::size_t qm = out->target.find('?');
    if (qm != std::string::npos) {
        out->path = out->target.substr(0, qm);
        out->query = out->target.substr(qm + 1);
    } else {
        out->path = out->target;
    }

    if (lineEnd == std::string::npos) {
        return HttpHeaderStatus::Ok;
    }

    std::size_t pos = lineEnd + 2;
    bool hasHost = false;
    while (pos < headerBlock.size()) {
        std::size_t next = headerBlock.find("\r\n", pos);
        std::string line = (next == std::string::npos) ? headerBlock.substr(pos) : headerBlock.substr(pos, next - pos);
        if (line.empty() || line.find('\r') != std::string::npos || line.find('\n') != std::string::npos) {
            return HttpHeaderStatus::BadRequest;
        }

        std::size_t colon = line.find(':');
        if (colon == std::string::npos || colon == 0) {
            return HttpHeaderStatus::BadRequest;
        }
        std::string rawName = line.substr(0, colon);
        if (!isValidHeaderName(rawName)) {
            return HttpHeaderStatus::BadRequest;
        }
        std::string name = asciiLower(rawName);
        std::string value = trimHttpLws(line.substr(colon + 1));

        if (name == "content-length") {
            if (out->hasContentLength) {
                return HttpHeaderStatus::BadRequest;
            }
            std::uint64_t parsedLen = 0;
            if (!parseStrictUnsignedU64(value, &parsedLen)) {
                return HttpHeaderStatus::BadRequest;
            }
            if (parsedLen > static_cast<std::uint64_t>(maxBodyBytes)) {
                return HttpHeaderStatus::PayloadTooLarge;
            }
            out->hasContentLength = true;
            out->contentLength = static_cast<std::size_t>(parsedLen);
        } else if (name == "transfer-encoding") {
            std::string lowerVal = asciiLower(value);
            if (lowerVal.find("chunked") != std::string::npos || !lowerVal.empty()) {
                return HttpHeaderStatus::ChunkedNotSupported;
            }
        } else if (name == "host") {
            if (hasHost) {
                return HttpHeaderStatus::BadRequest;
            }
            hasHost = true;
            out->host = value;
        } else if (name == "origin") {
            if (out->hasOrigin) {
                return HttpHeaderStatus::BadRequest;
            }
            out->hasOrigin = true;
            out->origin = value;
        }

        if (next == std::string::npos) {
            break;
        }
        pos = next + 2;
    }

    return HttpHeaderStatus::Ok;
}

bool isHttpBodyComplete(std::size_t bufSize, std::size_t headerEnd, std::size_t contentLength)
{
    if (headerEnd == std::string::npos || bufSize < 4 || headerEnd > bufSize - 4) {
        return false;
    }
    std::size_t bodyReceived = bufSize - (headerEnd + 4);
    return bodyReceived >= contentLength;
}

bool isConnTimedOut(std::uint32_t lastActiveMs, std::uint32_t nowMs, std::uint32_t timeoutMs)
{
    return static_cast<std::uint32_t>(nowMs - lastActiveMs) >= timeoutMs;
}

bool parseStrictUnsignedInt(const std::string& text, int maxValue, int* outValue)
{
    if (maxValue < 0 || outValue == nullptr) {
        return false;
    }
    std::uint64_t parsed = 0;
    if (!parseStrictUnsignedU64(text, &parsed)) {
        return false;
    }
    if (parsed > static_cast<std::uint64_t>(maxValue)) {
        return false;
    }
    *outValue = static_cast<int>(parsed);
    return true;
}

bool parseDownloadSlotParam(const std::string& slotParam, int totalSlots, int* outSlot)
{
    if (outSlot == nullptr || totalSlots <= 0) {
        return false;
    }
    if (slotParam == "all") {
        *outSlot = -1;
        return true;
    }
    return parseStrictUnsignedInt(slotParam, totalSlots - 1, outSlot);
}

bool constantTimeEqual(const std::string& a, const std::string& b)
{
    std::size_t diff = a.size() ^ b.size();
    std::size_t minLen = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < minLen; i++) {
        diff |= static_cast<std::size_t>(static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]));
    }
    return diff == 0;
}

std::string generateSecurePin6()
{
    constexpr std::uint32_t kRange = 900000u;
    constexpr std::uint32_t kLimit = (0xFFFFFFFFu / kRange) * kRange;
    std::uint32_t sample = 0;
    for (int attempt = 0; attempt < 16; attempt++) {
        sample = nextSecureU32();
        if (sample < kLimit) {
            break;
        }
    }
    unsigned int code = (sample % kRange) + 100000u;
    char pinBuf[16];
    std::snprintf(pinBuf, sizeof(pinBuf), "%06u", code);
    return std::string(pinBuf);
}

bool isSameOriginUpload(bool hasOrigin, const std::string& origin, const std::string& host)
{
    if (!hasOrigin) {
        return true;
    }
    if (origin.empty() || host.empty() || !isValidAuthorityToken(host)) {
        return false;
    }

    std::string lowerOrigin = asciiLower(origin);
    const char* defaultPort = nullptr;
    std::size_t authStart = 0;
    if (lowerOrigin.compare(0, 7, "http://") == 0) {
        defaultPort = ":80";
        authStart = 7;
    } else if (lowerOrigin.compare(0, 8, "https://") == 0) {
        defaultPort = ":443";
        authStart = 8;
    } else {
        return false;
    }

    std::string originAuth = lowerOrigin.substr(authStart);
    if (!isValidAuthorityToken(originAuth)) {
        return false;
    }

    std::string normOrigin = stripDefaultPort(originAuth, defaultPort);
    std::string normHost = stripDefaultPort(asciiLower(host), defaultPort);
    return normOrigin == normHost;
}

bool PinAuthLimiter::isLocked(std::uint32_t nowMs, std::uint32_t* outRemainingMs)
{
    if (!locked) {
        if (outRemainingMs != nullptr) {
            *outRemainingMs = 0;
        }
        return false;
    }
    std::uint32_t elapsed = static_cast<std::uint32_t>(nowMs - lockStartMs);
    if (elapsed >= lockDurationMs) {
        locked = false;
        if (outRemainingMs != nullptr) {
            *outRemainingMs = 0;
        }
        return false;
    }
    if (outRemainingMs != nullptr) {
        *outRemainingMs = lockDurationMs - elapsed;
    }
    return true;
}

void PinAuthLimiter::recordFailure(std::uint32_t nowMs)
{
    ++consecutiveFailures;
    if (consecutiveFailures >= kMaxFailuresBeforeLock) {
        std::uint32_t shift = static_cast<std::uint32_t>(std::min(backoffLevel, 4));
        std::uint32_t dur = kBaseLockMs << shift;
        if (dur > kMaxLockMs || dur < kBaseLockMs) {
            dur = kMaxLockMs;
        }
        locked = true;
        lockStartMs = nowMs;
        lockDurationMs = dur;
        if (backoffLevel < 4) {
            ++backoffLevel;
        }
    }
}

void PinAuthLimiter::recordSuccess()
{
    consecutiveFailures = 0;
    backoffLevel = 0;
    locked = false;
    lockStartMs = 0;
    lockDurationMs = 0;
}

bool isAutoSaveSlot(int slot, int totalSlots)
{
    if (slot < 0 || totalSlots <= 0) {
        return false;
    }
    if (totalSlots <= kAutosaveRingSlotCount) {
        return true;
    }
    return slot >= totalSlots - kAutosaveRingSlotCount;
}

int selectImportTargetSlot(
    const std::string& groupKey,
    int totalSlots,
    const std::function<bool(int)>& isSlotEmpty,
    const std::function<bool(int)>& isQuickSlot)
{
    if (totalSlots <= 0 || !isSlotEmpty || !isQuickSlot) {
        return -1;
    }

    if (groupKey.size() >= 5 && groupKey.compare(0, 4, "SLOT") == 0) {
        int slotNum = 0;
        if (parseStrictUnsignedInt(groupKey.substr(4), totalSlots, &slotNum) && slotNum >= 1) {
            int cand = slotNum - 1;
            if (!isAutoSaveSlot(cand, totalSlots) && !isQuickSlot(cand) && isSlotEmpty(cand)) {
                return cand;
            }
        }
    }

    for (int slot = 0; slot < totalSlots; slot++) {
        if (!isAutoSaveSlot(slot, totalSlots) && !isQuickSlot(slot) && isSlotEmpty(slot)) {
            return slot;
        }
    }
    return -1;
}

bool extractZipEntries(
    const std::uint8_t* bytes,
    std::size_t len,
    SlotFileGroups* outGroups,
    std::string* outErr)
{
    if (outGroups == nullptr) {
        if (outErr != nullptr) *outErr = "Internal error";
        return false;
    }
    outGroups->clear();

    if (bytes == nullptr || len < 22) {
        if (outErr != nullptr) *outErr = "Invalid ZIP archive";
        return false;
    }

    // Locate EOCD record within the last 65557 bytes and validate exact comment length.
    std::size_t minPos = len > 65557 ? len - 65557 : 0;
    std::size_t eocdPos = std::string::npos;
    for (std::size_t pos = len - 22;; pos--) {
        if (readLe32(bytes + pos) == 0x06054B50u) {
            std::uint16_t commentLen = readLe16(bytes + pos + 20);
            if (static_cast<std::size_t>(commentLen) == len - pos - 22) {
                eocdPos = pos;
                break;
            }
        }
        if (pos == minPos) {
            break;
        }
    }
    if (eocdPos == std::string::npos) {
        if (outErr != nullptr) *outErr = "ZIP central directory not found";
        return false;
    }

    std::uint16_t diskNum = readLe16(bytes + eocdPos + 4);
    std::uint16_t cdDiskNum = readLe16(bytes + eocdPos + 6);
    std::uint16_t entryCount = readLe16(bytes + eocdPos + 10);
    std::uint32_t cdSize = readLe32(bytes + eocdPos + 12);
    std::uint32_t cdOffset = readLe32(bytes + eocdPos + 16);
    std::uint64_t cdEnd64 = static_cast<std::uint64_t>(cdOffset) + static_cast<std::uint64_t>(cdSize);
    if (diskNum != 0 || cdDiskNum != 0
        || cdEnd64 > static_cast<std::uint64_t>(len)
        || cdEnd64 > static_cast<std::uint64_t>(eocdPos)
        || entryCount == 0
        || entryCount > kMaxZipEntries) {
        if (outErr != nullptr) *outErr = "Corrupt ZIP directory bounds";
        return false;
    }

    std::size_t cdCur = static_cast<std::size_t>(cdOffset);
    std::size_t cdEnd = static_cast<std::size_t>(cdEnd64);
    std::size_t totalUnpacked = 0;
    std::map<std::string, std::set<std::string>> seenLowerPaths;

    for (std::uint16_t i = 0; i < entryCount; i++) {
        if (cdEnd - cdCur < 46 || readLe32(bytes + cdCur) != 0x02014B50u) {
            if (outErr != nullptr) *outErr = "Corrupt ZIP central header";
            outGroups->clear();
            return false;
        }
        std::uint16_t flags = readLe16(bytes + cdCur + 8);
        std::uint16_t method = readLe16(bytes + cdCur + 10);
        std::uint32_t expectedCrc = readLe32(bytes + cdCur + 16);
        std::uint32_t compSize = readLe32(bytes + cdCur + 20);
        std::uint32_t uncompSize = readLe32(bytes + cdCur + 24);
        std::uint16_t nameLen = readLe16(bytes + cdCur + 28);
        std::uint16_t extraLen = readLe16(bytes + cdCur + 30);
        std::uint16_t commentLen = readLe16(bytes + cdCur + 32);
        std::uint32_t localOff = readLe32(bytes + cdCur + 42);

        std::uint64_t recordLen64 = 46ULL + nameLen + extraLen + commentLen;
        if (recordLen64 > static_cast<std::uint64_t>(cdEnd - cdCur)) {
            if (outErr != nullptr) *outErr = "Truncated ZIP entry";
            outGroups->clear();
            return false;
        }
        std::string rawPath(reinterpret_cast<const char*>(bytes + cdCur + 46), nameLen);
        cdCur += static_cast<std::size_t>(recordLen64);

        for (char& ch : rawPath) {
            if (ch == '\\') {
                ch = '/';
            }
        }
        if (rawPath.empty() || rawPath.back() == '/') {
            continue; // directory entry
        }
        if ((flags & 0x01) != 0 || (method != 0 && method != 8)) {
            if (outErr != nullptr) *outErr = "Encrypted or unsupported ZIP compression";
            outGroups->clear();
            return false;
        }
        if (uncompSize > kMaxSingleEntryUnpackedBytes
            || static_cast<std::size_t>(uncompSize) > kMaxArchiveExportBytes - totalUnpacked) {
            if (outErr != nullptr) *outErr = "Archive unpacked size limit exceeded";
            outGroups->clear();
            return false;
        }

        // Parse group & relative path safely (reject any ".." path segment without
        // blocking legitimate filenames that contain ".." as a substring).
        std::vector<std::string> segs;
        bool hasTraversalSegment = false;
        std::size_t p = 0;
        while (p < rawPath.size()) {
            std::size_t sl = rawPath.find('/', p);
            std::string seg = sl == std::string::npos ? rawPath.substr(p) : rawPath.substr(p, sl - p);
            if (seg == "..") {
                hasTraversalSegment = true;
                break;
            }
            if (!seg.empty()) {
                segs.push_back(std::move(seg));
            }
            if (sl == std::string::npos) {
                break;
            }
            p = sl + 1;
        }
        if (hasTraversalSegment || segs.empty()) {
            continue;
        }

        std::string groupKey = "_ROOT_";
        std::size_t slotSegIdx = std::string::npos;
        for (std::size_t s = 0; s + 1 < segs.size(); s++) {
            std::string upper = segs[s];
            bool digitsOk = upper.size() >= 5;
            for (std::size_t k = 0; k < upper.size(); k++) {
                upper[k] = static_cast<char>(std::toupper(static_cast<unsigned char>(upper[k])));
                if (k >= 4 && (upper[k] < '0' || upper[k] > '9')) {
                    digitsOk = false;
                }
            }
            if (digitsOk && upper.compare(0, 4, "SLOT") == 0) {
                groupKey = upper;
                slotSegIdx = s;
            }
        }

        std::size_t relStart = segs.size() - 1;
        if (slotSegIdx != std::string::npos) {
            relStart = slotSegIdx + 1;
        } else {
            for (std::size_t s = 0; s + 1 < segs.size(); s++) {
                std::string upper = segs[s];
                for (char& c : upper) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                if (upper == "PROTO") {
                    relStart = s;
                    break;
                }
            }
        }
        if (segs.size() - relStart > 4) {
            continue;
        }
        bool allSafe = true;
        std::string relPath;
        for (std::size_t s = relStart; s < segs.size(); s++) {
            if (!isSafeSlotFileName(segs[s])) {
                allSafe = false;
                break;
            }
            if (!relPath.empty()) {
                relPath.push_back('/');
            }
            relPath += segs[s];
        }
        if (!allSafe || relPath.empty()) {
            continue;
        }

        // Reject duplicate or case-conflicting paths within the same slot group (e.g. SAVE.DAT + save.dat).
        std::string lowerRel = asciiLower(relPath);
        if (!seenLowerPaths[groupKey].insert(lowerRel).second) {
            if (outErr != nullptr) *outErr = "Duplicate or case-conflicting entry in ZIP";
            outGroups->clear();
            return false;
        }

        // 32/64-bit overflow-safe local header & payload bounds check.
        if (static_cast<std::uint64_t>(localOff) > static_cast<std::uint64_t>(len)
            || static_cast<std::uint64_t>(len) - static_cast<std::uint64_t>(localOff) < 30ULL
            || readLe32(bytes + localOff) != 0x04034B50u) {
            if (outErr != nullptr) *outErr = "Corrupt ZIP local header";
            outGroups->clear();
            return false;
        }
        std::uint16_t lNameLen = readLe16(bytes + localOff + 26);
        std::uint16_t lExtraLen = readLe16(bytes + localOff + 28);
        std::uint64_t dataStart64 = static_cast<std::uint64_t>(localOff) + 30ULL + lNameLen + lExtraLen;
        if (dataStart64 > static_cast<std::uint64_t>(len)) {
            if (outErr != nullptr) *outErr = "Truncated ZIP payload";
            outGroups->clear();
            return false;
        }
        std::size_t dataStart = static_cast<std::size_t>(dataStart64);
        if (static_cast<std::uint64_t>(compSize) > static_cast<std::uint64_t>(kMaxUploadBytes)
            || static_cast<std::uint64_t>(compSize) > static_cast<std::uint64_t>(len - dataStart)) {
            if (outErr != nullptr) *outErr = "Truncated ZIP payload";
            outGroups->clear();
            return false;
        }

        std::string fileBytes;
        fileBytes.resize(uncompSize);
        if (method == 0) {
            if (compSize != uncompSize) {
                if (outErr != nullptr) *outErr = "Mismatched Store entry size";
                outGroups->clear();
                return false;
            }
            if (uncompSize > 0) {
                std::memcpy(&fileBytes[0], bytes + dataStart, uncompSize);
            }
        } else {
            z_stream zs {};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                if (outErr != nullptr) *outErr = "zlib init failed";
                outGroups->clear();
                return false;
            }
            std::uint8_t dummyOut = 0;
            zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(bytes + dataStart));
            zs.avail_in = static_cast<uInt>(compSize);
            zs.next_out = reinterpret_cast<Bytef*>(uncompSize > 0 ? reinterpret_cast<std::uint8_t*>(&fileBytes[0]) : &dummyOut);
            zs.avail_out = static_cast<uInt>(uncompSize);
            int zrc = inflate(&zs, Z_FINISH);
            unsigned long actualOut = zs.total_out;
            inflateEnd(&zs);
            if (zrc != Z_STREAM_END || actualOut != static_cast<unsigned long>(uncompSize)) {
                if (outErr != nullptr) *outErr = "Deflate decompression failed or size mismatch";
                outGroups->clear();
                return false;
            }
        }

        std::uint32_t actualCrc = static_cast<std::uint32_t>(crc32(0L, Z_NULL, 0));
        if (!fileBytes.empty()) {
            actualCrc = static_cast<std::uint32_t>(crc32(actualCrc, reinterpret_cast<const Bytef*>(fileBytes.data()), static_cast<uInt>(fileBytes.size())));
        }
        if (actualCrc != expectedCrc) {
            if (outErr != nullptr) *outErr = "CRC32 mismatch in ZIP";
            outGroups->clear();
            return false;
        }

        totalUnpacked += uncompSize;
        (*outGroups)[groupKey][relPath] = std::move(fileBytes);
    }

    return true;
}

} // namespace lanTransferDetail

#if !defined(LAN_SAVE_TRANSFER_LOGIC_ONLY)

#if defined(__EMSCRIPTEN__)

void muiLanSaveTransferRun()
{
}

#else

namespace {

    using namespace lanTransferDetail;

#if defined(_WIN32)
    using SocketHandle = SOCKET;
    constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
    void closeSock(SocketHandle s)
    {
        if (s != kInvalidSocket) {
            closesocket(s);
        }
    }
    bool setNonBlocking(SocketHandle s)
    {
        u_long mode = 1;
        return ioctlsocket(s, FIONBIO, &mode) == 0;
    }
    bool sockWouldBlock()
    {
        int err = WSAGetLastError();
        return err == WSAEWOULDBLOCK;
    }
#else
    using SocketHandle = int;
    constexpr SocketHandle kInvalidSocket = -1;
    void closeSock(SocketHandle s)
    {
        if (s >= 0) {
            close(s);
        }
    }
    bool setNonBlocking(SocketHandle s)
    {
        int flags = fcntl(s, F_GETFL, 0);
        if (flags == -1) {
            return false;
        }
        return fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
    }
    bool sockWouldBlock()
    {
        return errno == EAGAIN || errno == EWOULDBLOCK;
    }
#endif

    std::string detectLanIpv4()
    {
        SocketHandle udp = socket(AF_INET, SOCK_DGRAM, 0);
        if (udp == kInvalidSocket) {
            return "127.0.0.1";
        }
        sockaddr_in remote {};
        remote.sin_family = AF_INET;
        remote.sin_port = htons(80);
        inet_pton(AF_INET, "192.0.2.1", &remote.sin_addr);
        std::string ip = "127.0.0.1";
        if (connect(udp, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) == 0) {
            sockaddr_in local {};
#if defined(_WIN32)
            int len = sizeof(local);
#else
            socklen_t len = sizeof(local);
#endif
            if (getsockname(udp, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
                char buf[INET_ADDRSTRLEN] = {};
                if (inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf)) != nullptr && buf[0] != '\0') {
                    ip = buf;
                }
            }
        }
        closeSock(udp);
        return ip;
    }

    std::string htmlEscape(const std::string& s)
    {
        std::string out;
        out.reserve(s.size() + 16);
        for (char c : s) {
            switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            default:
                out.push_back(c);
                break;
            }
        }
        return out;
    }

    std::string u32ToUtf8(const std::u32string& s)
    {
        std::string out;
        out.reserve(s.size() * 3);
        for (char32_t cp : s) {
            if (cp <= 0x7F) {
                out.push_back(static_cast<char>(cp));
            } else if (cp <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0xFFFF) {
                out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0x10FFFF) {
                out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }
        return out;
    }

    std::string formatCeMessageLiteral(
        const char* pattern,
        std::initializer_list<const char*> strArgs,
        std::initializer_list<int> intArgs)
    {
        if (pattern == nullptr) {
            return std::string();
        }
        std::string out;
        out.reserve(std::strlen(pattern) + 32);
        auto strIt = strArgs.begin();
        auto intIt = intArgs.begin();
        for (const char* p = pattern; *p != '\0'; ++p) {
            if (*p == '%' && p[1] != '\0') {
                char spec = p[1];
                if (spec == '%') {
                    out.push_back('%');
                    ++p;
                    continue;
                }
                if (spec == 's' && strIt != strArgs.end()) {
                    const char* s = *strIt++;
                    if (s != nullptr) {
                        out.append(s);
                    }
                    ++p;
                    continue;
                }
                if (spec == 'd' && intIt != intArgs.end()) {
                    out.append(std::to_string(*intIt++));
                    ++p;
                    continue;
                }
            }
            out.push_back(*p);
        }
        return out;
    }

    std::string slotDirectoryPath(int slot)
    {
        std::string saveDat = lsgMobileSaveDatPath(slot);
        std::size_t sep = saveDat.find_last_of("/\\");
        if (sep == std::string::npos) {
            return std::string();
        }
        return saveDat.substr(0, sep);
    }

    bool readWholeBinaryFile(const std::string& path, std::vector<std::uint8_t>* outBytes)
    {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (f == nullptr) {
            return false;
        }
        if (std::fseek(f, 0, SEEK_END) != 0) {
            std::fclose(f);
            return false;
        }
        long sz = std::ftell(f);
        if (sz < 0 || static_cast<std::size_t>(sz) > kMaxUploadBytes) {
            std::fclose(f);
            return false;
        }
        std::rewind(f);
        outBytes->resize(static_cast<std::size_t>(sz));
        if (sz > 0 && std::fread(outBytes->data(), 1, static_cast<std::size_t>(sz), f) != static_cast<std::size_t>(sz)) {
            std::fclose(f);
            return false;
        }
        std::fclose(f);
        return true;
    }

    void appendLe16(std::string* out, std::uint16_t v)
    {
        out->push_back(static_cast<char>(v & 0xFF));
        out->push_back(static_cast<char>((v >> 8) & 0xFF));
    }

    void appendLe32(std::string* out, std::uint32_t v)
    {
        out->push_back(static_cast<char>(v & 0xFF));
        out->push_back(static_cast<char>((v >> 8) & 0xFF));
        out->push_back(static_cast<char>((v >> 16) & 0xFF));
        out->push_back(static_cast<char>((v >> 24) & 0xFF));
    }

    void collectSlotRegularFiles(const std::string& rootDir, const std::string& relPrefix, int depth, std::vector<std::string>* outRelPaths)
    {
        if (depth > 4) {
            return;
        }
        std::string curDir = relPrefix.empty() ? rootDir : (rootDir + "/" + relPrefix.substr(0, relPrefix.size() - 1));
        std::vector<std::string> entries;
        if (!saveStorage::children(curDir, entries)) {
            return;
        }
        std::sort(entries.begin(), entries.end());
        for (const std::string& name : entries) {
            if (name.empty() || name[0] == '.') {
                continue;
            }
            std::string fullPath = curDir + "/" + name;
            saveStorage::Info st;
            if (!saveStorage::inspect(fullPath, st)) {
                continue;
            }
            if (st.regular) {
                outRelPaths->push_back(relPrefix + name);
            } else if (st.directory) {
                collectSlotRegularFiles(rootDir, relPrefix + name + "/", depth + 1, outRelPaths);
            }
        }
    }

    // Builds an uncompressed (Store) ZIP archive in memory for [targetSlot] (-1 = all occupied slots).
    bool buildSavesZipArchive(int targetSlot, std::string* outZip)
    {
        outZip->clear();
        lsgMobileRefreshSlots();

        struct CentralRec {
            std::string name;
            std::uint32_t crc = 0;
            std::uint32_t size = 0;
            std::uint32_t localOffset = 0;
        };
        std::vector<CentralRec> central;

        int totalSlots = lsgGetTotalSlotCount();
        int first = targetSlot >= 0 ? targetSlot : 0;
        int last = targetSlot >= 0 ? std::min(targetSlot + 1, totalSlots) : totalSlots;

        for (int slot = first; slot < last; slot++) {
            MobileSaveSlotInfo info;
            if (!lsgMobileGetSlotInfo(slot, &info) || info.state == MobileSaveSlotState::Empty) {
                continue;
            }
            std::string dir = slotDirectoryPath(slot);
            if (dir.empty()) {
                continue;
            }
            std::vector<std::string> relFiles;
            collectSlotRegularFiles(dir, "", 0, &relFiles);
            if (relFiles.empty()) {
                continue;
            }

            char slotFolder[32];
            std::snprintf(slotFolder, sizeof(slotFolder), "SLOT%02d/", slot + 1);

            constexpr std::size_t kMaxZipU16Limit = 65535u;
            for (const std::string& relPath : relFiles) {
                if (central.size() >= kMaxZipU16Limit) {
                    return false;
                }
                std::string entryName = std::string(slotFolder) + relPath;
                if (entryName.size() > kMaxZipU16Limit) {
                    return false;
                }
                std::string fullPath = dir + "/" + relPath;
                std::vector<std::uint8_t> data;
                if (!readWholeBinaryFile(fullPath, &data)) {
                    continue;
                }
                std::size_t overhead = 30u + 46u + entryName.size() * 2u + 256u;
                if (data.size() > kMaxArchiveExportBytes || overhead > kMaxArchiveExportBytes - data.size()
                    || outZip->size() > kMaxArchiveExportBytes - data.size() - overhead) {
                    return false;
                }

                std::uint32_t crc = static_cast<std::uint32_t>(crc32(0L, Z_NULL, 0));
                if (!data.empty()) {
                    crc = static_cast<std::uint32_t>(crc32(crc, data.data(), static_cast<uInt>(data.size())));
                }
                std::uint32_t sz = static_cast<std::uint32_t>(data.size());
                std::uint32_t localOff = static_cast<std::uint32_t>(outZip->size());

                // Local file header
                appendLe32(outZip, 0x04034B50u);
                appendLe16(outZip, 20); // version needed
                appendLe16(outZip, 0x0800); // UTF-8 flag
                appendLe16(outZip, 0); // Store
                appendLe16(outZip, 0);
                appendLe16(outZip, 0);
                appendLe32(outZip, crc);
                appendLe32(outZip, sz);
                appendLe32(outZip, sz);
                appendLe16(outZip, static_cast<std::uint16_t>(entryName.size()));
                appendLe16(outZip, 0);
                outZip->append(entryName);
                if (!data.empty()) {
                    outZip->append(reinterpret_cast<const char*>(data.data()), data.size());
                }

                central.push_back({ entryName, crc, sz, localOff });
            }
        }

        if (central.empty() || central.size() > 65535u) {
            return false;
        }

        std::uint32_t cdOffset = static_cast<std::uint32_t>(outZip->size());
        for (const CentralRec& rec : central) {
            appendLe32(outZip, 0x02014B50u);
            appendLe16(outZip, 20);
            appendLe16(outZip, 20);
            appendLe16(outZip, 0x0800);
            appendLe16(outZip, 0);
            appendLe16(outZip, 0);
            appendLe16(outZip, 0);
            appendLe32(outZip, rec.crc);
            appendLe32(outZip, rec.size);
            appendLe32(outZip, rec.size);
            appendLe16(outZip, static_cast<std::uint16_t>(rec.name.size()));
            appendLe16(outZip, 0);
            appendLe16(outZip, 0);
            appendLe16(outZip, 0);
            appendLe16(outZip, 0);
            appendLe32(outZip, 0);
            appendLe32(outZip, rec.localOffset);
            outZip->append(rec.name);
        }
        std::uint32_t cdSize = static_cast<std::uint32_t>(outZip->size()) - cdOffset;

        // End of central directory
        appendLe32(outZip, 0x06054B50u);
        appendLe16(outZip, 0);
        appendLe16(outZip, 0);
        appendLe16(outZip, static_cast<std::uint16_t>(central.size()));
        appendLe16(outZip, static_cast<std::uint16_t>(central.size()));
        appendLe32(outZip, cdSize);
        appendLe32(outZip, cdOffset);
        appendLe16(outZip, 0);
        return true;
    }

    // Writes validated ZIP slot groups into free manual save slots. Returns number of imported slots.
    int writeImportedSlotGroups(const SlotFileGroups& slotGroups, std::string* outErr)
    {
        lsgMobileRefreshSlots();
        int totalSlots = lsgGetTotalSlotCount();
        int imported = 0;

        for (const auto& kv : slotGroups) {
            const auto& filesMap = kv.second;
            bool hasSaveDat = false;
            for (const auto& fkv : filesMap) {
                std::string upper = fkv.first;
                for (char& c : upper) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                if (upper == "SAVE.DAT" && fkv.second.size() >= 512) {
                    hasSaveDat = true;
                    break;
                }
            }
            if (!hasSaveDat) {
                continue;
            }

            int targetSlot = selectImportTargetSlot(
                kv.first,
                totalSlots,
                [](int slot) {
                    MobileSaveSlotInfo info;
                    return lsgMobileGetSlotInfo(slot, &info) && info.state == MobileSaveSlotState::Empty;
                },
                [](int slot) {
                    return lsgMobileIsQuickSlot(slot);
                });
            if (targetSlot < 0) {
                if (outErr != nullptr) *outErr = "No free manual save slots remaining";
                break;
            }

            std::string dstDir = slotDirectoryPath(targetSlot);
            if (dstDir.empty() || !saveStorage::makeDirectory(dstDir)) {
                continue;
            }

            bool ok = true;
            for (const auto& fkv : filesMap) {
                std::string outRel = fkv.first;
                std::string upper = outRel;
                for (char& c : upper) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                }
                if (upper == "SAVE.DAT") {
                    outRel = "SAVE.DAT";
                }
                std::size_t slash = 0;
                while ((slash = outRel.find('/', slash)) != std::string::npos) {
                    if (!saveStorage::makeDirectory(dstDir + "/" + outRel.substr(0, slash))) {
                        ok = false;
                        break;
                    }
                    slash++;
                }
                if (!ok || !saveStorage::writeFile(dstDir + "/" + outRel, fkv.second)) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                saveStorage::openDirectories(dstDir);
                saveStorage::syncTree(dstDir);
                lsgMobileRefreshSlots();
                ++imported;
            } else {
                saveStorage::removeTree(dstDir);
                lsgMobileRefreshSlots();
            }
        }

        if (imported == 0 && outErr != nullptr && outErr->empty()) {
            *outErr = "No valid SAVE.DAT folder found in ZIP";
        }
        return imported;
    }

    std::string buildHtmlPage(const std::string& pin)
    {
        lsgMobileRefreshSlots();
        int totalSlots = lsgGetTotalSlotCount();

        struct RowItem {
            int slot;
            MobileSaveSlotInfo info;
            bool quick;
        };
        std::vector<RowItem> rows;
        for (int s = 0; s < totalSlots; s++) {
            MobileSaveSlotInfo info;
            if (lsgMobileGetSlotInfo(s, &info) && info.state == MobileSaveSlotState::Occupied) {
                rows.push_back({ s, info, lsgMobileIsQuickSlot(s) });
            }
        }
        std::sort(rows.begin(), rows.end(), [](const RowItem& a, const RowItem& b) {
            return a.info.order > b.info.order;
        });

        std::string html;
        html.reserve(8192);
        html += "<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
                "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                "<title>Fallout 2 Handheld - Wireless Save Transfer</title>"
                "<style>"
                "body{background:#07110a;color:#6dff8e;font-family:system-ui,-apple-system,sans-serif;margin:0;padding:16px}"
                ".wrap{max-width:860px;margin:0 auto}"
                ".card{background:#0c1c11;border:1px solid #2b6639;border-radius:10px;padding:16px;margin-bottom:16px;box-shadow:0 4px 16px rgba(0,0,0,.45)}"
                "h1{color:#ffc247;font-size:20px;margin:0 0 8px 0}"
                ".sub{color:#9ad7a8;font-size:13px;margin-bottom:12px}"
                ".btn{display:inline-block;background:#193d23;color:#ffc247;border:1px solid #ffc247;border-radius:6px;padding:8px 14px;text-decoration:none;font-weight:600;font-size:14px;cursor:pointer}"
                ".btn:hover{background:#275c35}"
                "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:10px}"
                "th,td{border-bottom:1px solid #1d3f26;padding:9px 6px;text-align:left}"
                "th{color:#ffc247}"
                ".tag{background:#3a2b08;color:#ffc247;padding:2px 6px;border-radius:4px;font-size:11px;margin-left:6px}"
                "#msg{margin-top:10px;font-weight:600;color:#ffc247}"
                "</style></head><body><div class=\"wrap\">"
                "<div class=\"card\"><h1>Fallout 2 掌机版 (HF 1.6.2D) 局域网无线传档</h1>"
                "<div class=\"sub\">已激活槽位数：<b>"
            + std::to_string(rows.size()) + "</b> | 传输全程仅在本地局域网内进行</div>";

        if (!rows.empty()) {
            html += "<a class=\"btn\" href=\"/download?k=" + htmlEscape(pin) + "&slot=all\">打包下载全部存档 (.zip)</a>";
        }
        html += "</div><div class=\"card\"><h1>上传导入存档压缩包 (.zip)</h1>"
                "<div class=\"sub\">支持上传单槽位或多槽位 ZIP（含 SAVE.DAT），系统将自动安全导入空闲手动存档槽位，不会覆盖现有存档。</div>"
                "<input type=\"file\" id=\"zf\" accept=\".zip,application/zip\" style=\"color:#9ad7a8;margin-bottom:10px\"><br>"
                "<button class=\"btn\" onclick=\"up()\">上传并导入存档</button>"
                "<div id=\"msg\"></div></div>"
                "<div class=\"card\"><h1>当前设备存档列表</h1>";

        if (rows.empty()) {
            html += "<div class=\"sub\">当前暂无存档。</div>";
        } else {
            html += "<table><thead><tr><th>槽位</th><th>备注名称</th><th>角色</th><th>游戏日期</th><th>操作</th></tr></thead><tbody>";
            for (const RowItem& r : rows) {
                char slotBuf[24];
                std::snprintf(slotBuf, sizeof(slotBuf), "SLOT%02d", r.slot + 1);
                std::string desc = u32ToUtf8(muiDecodeGameText(r.info.description));
                std::string charName = u32ToUtf8(muiDecodeGameText(r.info.characterName));
                unsigned int mins = r.info.gameTime / 600;
                char dateBuf[48];
                std::snprintf(dateBuf, sizeof(dateBuf), "%04d-%02d-%02d %02u:%02u",
                    r.info.gameYear, r.info.gameMonth, r.info.gameDay, (mins / 60) % 24, mins % 60);

                html += "<tr><td><code>" + std::string(slotBuf) + "</code>";
                if (isAutoSaveSlot(r.slot, totalSlots)) {
                    html += "<span class=\"tag\">AUTO</span>";
                } else if (r.quick) {
                    html += "<span class=\"tag\">QUICK</span>";
                }
                html += "</td><td>" + htmlEscape(desc.empty() ? "(无备注)" : desc)
                    + "</td><td>" + htmlEscape(charName)
                    + "</td><td>" + std::string(dateBuf)
                    + "</td><td><a class=\"btn\" style=\"padding:4px 10px;font-size:12px\" href=\"/download?k="
                    + htmlEscape(pin) + "&slot=" + std::to_string(r.slot) + "\">下载 ZIP</a></td></tr>";
            }
            html += "</tbody></table>";
        }

        html += "</div></div><script>"
                "async function up(){"
                "const f=document.getElementById('zf').files[0];"
                "const m=document.getElementById('msg');"
                "if(!f){m.textContent='请先选择一个 .zip 存档压缩包';return;}"
                "m.textContent='正在上传并校验解压...';"
                "try{"
                "const r=await fetch('/upload?k="
            + htmlEscape(pin) + "',{method:'POST',mode:'same-origin',credentials:'same-origin',headers:{'Content-Type':'application/octet-stream'},body:f});"
                "const t=await r.text();"
                "m.textContent=t;"
                "if(r.ok)setTimeout(()=>location.reload(),900);"
                "}catch(e){m.textContent='上传失败: '+e;}"
                "}</script></body></html>";
        return html;
    }

    std::string queryParam(const std::string& query, const std::string& key)
    {
        std::string pat = key + "=";
        std::size_t pos = 0;
        while (pos < query.size()) {
            std::size_t amp = query.find('&', pos);
            std::string part = amp == std::string::npos ? query.substr(pos) : query.substr(pos, amp - pos);
            if (part.compare(0, pat.size(), pat) == 0) {
                return part.substr(pat.size());
            }
            if (amp == std::string::npos) {
                break;
            }
            pos = amp + 1;
        }
        return std::string();
    }

    struct ClientConn {
        SocketHandle fd = kInvalidSocket;
        std::string inBuf;
        std::size_t headerScanOffset = 0;
        std::size_t headerEnd = std::string::npos;
        ParsedHttpHeaders headers;
        std::string outHeader;
        std::string outBody;
        std::size_t outHeaderSent = 0;
        std::size_t outBodySent = 0;
        std::uint32_t lastActiveMs = 0;
        bool writing = false;
        bool holdsLargeSlot = false;
    };

    class LanSaveTransferScreen : public MuiScreen {
    public:
        SocketHandle listenFd = kInvalidSocket;
        std::vector<ClientConn> clients;
        PinAuthLimiter authLimiter;
        std::string ip;
        int port = 0;
        std::string pin;
        std::string url;
        int qrSize = 0;
        std::vector<std::uint8_t> qrModules;
        int handledRequests = 0;
        std::string lastEvent;
        int cachedSaveCount = 0;
        std::uint32_t lastSaveCountMs = 0;
        bool saveCountDirty = true;
        static constexpr std::uint32_t kSaveCountCacheMs = 1000u;

#if defined(_WIN32)
        bool wsaStarted = false;
#endif

        LanSaveTransferScreen()
        {
            modal = true;
        }

        ~LanSaveTransferScreen() override
        {
            stopServer();
        }

        bool coversScreen() override { return true; }

        void back() override
        {
            finished = true;
        }

        void startServer()
        {
#if defined(_WIN32)
            WSADATA wsa {};
            if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
                return;
            }
            wsaStarted = true;
#endif
            pin = generateSecurePin6();
            authLimiter = PinAuthLimiter {};

            listenFd = socket(AF_INET, SOCK_STREAM, 0);
            if (listenFd == kInvalidSocket) {
                return;
            }

            int yes = 1;
            setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
#if defined(SO_NOSIGPIPE) && !defined(_WIN32)
            setsockopt(listenFd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
            if (!setNonBlocking(listenFd)) {
                closeSock(listenFd);
                listenFd = kInvalidSocket;
                return;
            }

            sockaddr_in addr {};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            addr.sin_port = htons(18220);
            if (bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
                addr.sin_port = htons(0);
                if (bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
                    closeSock(listenFd);
                    listenFd = kInvalidSocket;
                    return;
                }
            }

            if (listen(listenFd, 6) != 0) {
                closeSock(listenFd);
                listenFd = kInvalidSocket;
                return;
            }

            sockaddr_in bound {};
#if defined(_WIN32)
            int blen = sizeof(bound);
#else
            socklen_t blen = sizeof(bound);
#endif
            if (getsockname(listenFd, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
                port = ntohs(bound.sin_port);
            }
            ip = detectLanIpv4();
            url = "http://" + ip + ":" + std::to_string(port) + "/?k=" + pin;
            handheldEncodeQrMatrix(url, &qrSize, &qrModules);
            saveCountDirty = true;
        }

        int getCachedSaveCount(std::uint32_t nowMs)
        {
            if (saveCountDirty || static_cast<std::uint32_t>(nowMs - lastSaveCountMs) >= kSaveCountCacheMs) {
                cachedSaveCount = static_cast<int>(lsgAllSaveDatPaths().size());
                lastSaveCountMs = nowMs;
                saveCountDirty = false;
            }
            return cachedSaveCount;
        }

        void stopServer()
        {
            for (ClientConn& c : clients) {
                closeSock(c.fd);
            }
            clients.clear();
            closeSock(listenFd);
            listenFd = kInvalidSocket;
#if defined(_WIN32)
            if (wsaStarted) {
                WSACleanup();
                wsaStarted = false;
            }
#endif
        }

        void releaseInputBuffer(ClientConn* c)
        {
            c->inBuf.clear();
            c->inBuf.shrink_to_fit();
        }

        bool hasOtherLargeTransfer(const ClientConn* self) const
        {
            for (const ClientConn& other : clients) {
                if (&other != self && other.holdsLargeSlot) {
                    return true;
                }
            }
            return false;
        }

        void setHttpResponse(
            ClientConn* c,
            int code,
            const char* statusText,
            const char* contentType,
            std::string body,
            const char* extraHeader = nullptr)
        {
            char head[512];
            int headLen = std::snprintf(head, sizeof(head),
                "HTTP/1.1 %d %s\r\n"
                "Content-Type: %s\r\n"
                "Content-Length: %zu\r\n"
                "Cache-Control: no-store\r\n"
                "Connection: close\r\n"
                "%s"
                "\r\n",
                code, statusText, contentType, body.size(), extraHeader != nullptr ? extraHeader : "");
            std::size_t safeHeadLen = 0;
            if (headLen > 0) {
                safeHeadLen = static_cast<std::size_t>(std::min<int>(headLen, static_cast<int>(sizeof(head) - 1)));
            }
            c->outHeader.assign(head, safeHeadLen);
            c->outBody = std::move(body);
            c->outHeaderSent = 0;
            c->outBodySent = 0;
            c->writing = true;
            releaseInputBuffer(c);
            if (c->outBody.size() <= kLargePayloadThresholdBytes) {
                c->holdsLargeSlot = false;
            }
        }

        void setRateLimitedResponse(ClientConn* c, std::uint32_t remainingMs)
        {
            std::uint32_t retrySec = (remainingMs + 999u) / 1000u;
            if (retrySec == 0) {
                retrySec = 1;
            }
            char hdr[64];
            std::snprintf(hdr, sizeof(hdr), "Retry-After: %u\r\n", static_cast<unsigned int>(retrySec));
            char msg[128];
            std::snprintf(msg, sizeof(msg), "429 Too Many Requests: PIN temporarily locked. Retry in %us.", static_cast<unsigned int>(retrySec));
            setHttpResponse(c, 429, "Too Many Requests", "text/plain; charset=utf-8", msg, hdr);
        }

        void processHttpRequest(ClientConn* c, std::uint32_t nowMs)
        {
            const std::string& method = c->headers.method;
            const std::string& path = c->headers.path;
            const std::string& query = c->headers.query;

            if (path == "/favicon.ico") {
                setHttpResponse(c, 204, "No Content", "text/plain", std::string());
                return;
            }

            std::uint32_t remainingMs = 0;
            if (authLimiter.isLocked(nowMs, &remainingMs)) {
                setRateLimitedResponse(c, remainingMs);
                return;
            }

            if (!constantTimeEqual(queryParam(query, "k"), pin)) {
                authLimiter.recordFailure(nowMs);
                if (authLimiter.isLocked(nowMs, &remainingMs)) {
                    setRateLimitedResponse(c, remainingMs);
                } else {
                    setHttpResponse(c, 403, "Forbidden", "text/plain; charset=utf-8", "403 Forbidden: Invalid or missing PIN (?k=...)");
                }
                return;
            }
            authLimiter.recordSuccess();

            ++handledRequests;

            if (method == "GET" && (path == "/" || path == "/index.html")) {
                lastEvent = "Web UI";
                setHttpResponse(c, 200, "OK", "text/html; charset=utf-8", buildHtmlPage(pin));
                return;
            }

            if (method == "GET" && path == "/download") {
                int totalSlots = lsgGetTotalSlotCount();
                int slot = -1;
                if (!parseDownloadSlotParam(queryParam(query, "slot"), totalSlots, &slot)) {
                    setHttpResponse(c, 400, "Bad Request", "text/plain; charset=utf-8", "Invalid slot parameter");
                    return;
                }
                if (hasOtherLargeTransfer(c)) {
                    setHttpResponse(c, 503, "Service Unavailable", "text/plain; charset=utf-8",
                        "Server busy with another transfer; retry shortly", "Retry-After: 2\r\n");
                    return;
                }
                c->holdsLargeSlot = true;
                std::string zipBytes;
                if (!buildSavesZipArchive(slot, &zipBytes)) {
                    c->holdsLargeSlot = false;
                    setHttpResponse(c, 404, "Not Found", "text/plain; charset=utf-8", "No save files available");
                    return;
                }
                char disp[128];
                if (slot < 0) {
                    std::snprintf(disp, sizeof(disp), "Content-Disposition: attachment; filename=\"fallout2_saves_all.zip\"\r\n");
                } else {
                    std::snprintf(disp, sizeof(disp), "Content-Disposition: attachment; filename=\"fallout2_SLOT%02d.zip\"\r\n", slot + 1);
                }
                lastEvent = muiText(1613, "Sent save archive to browser");
                setHttpResponse(c, 200, "OK", "application/zip", std::move(zipBytes), disp);
                return;
            }

            if (method == "POST" && path == "/upload") {
                if (!isSameOriginUpload(c->headers.hasOrigin, c->headers.origin, c->headers.host)) {
                    setHttpResponse(c, 403, "Forbidden", "text/plain; charset=utf-8", "403 Forbidden: Cross-origin upload rejected");
                    return;
                }
                std::size_t bodyOffset = c->headerEnd + 4;
                std::size_t availBody = (bodyOffset <= c->inBuf.size()) ? (c->inBuf.size() - bodyOffset) : 0;
                std::size_t bodyLen = std::min(c->headers.contentLength, availBody);
                const std::uint8_t* bodyPtr = reinterpret_cast<const std::uint8_t*>(c->inBuf.data() + bodyOffset);
                SlotFileGroups slotGroups;
                std::string err;
                bool extracted = extractZipEntries(bodyPtr, bodyLen, &slotGroups, &err);
                // Free raw upload buffer immediately before disk I/O to lower peak RAM usage.
                releaseInputBuffer(c);
                int count = extracted ? writeImportedSlotGroups(slotGroups, &err) : 0;
                if (count > 0) {
                    saveCountDirty = true;
                    if (gGameLoaded) {
                        questTrackerSyncBaseline(-1);
                    }
                    _gsound_med_butt_press(-1, 0);
                    std::string msg = formatCeMessageLiteral(muiText(1612, "Imported %d save slot(s) via Wi-Fi"), {}, { count });
                    lastEvent = msg;
                    muiNotify(msg.c_str(), MuiNoticeKind::Log);
                    setHttpResponse(c, 200, "OK", "text/plain; charset=utf-8", u32ToUtf8(muiDecodeGameText(msg.c_str())));
                } else {
                    soundPlayFile("iisxxxx1");
                    setHttpResponse(c, 400, "Bad Request", "text/plain; charset=utf-8", "Import failed: " + err);
                }
                return;
            }

            setHttpResponse(c, 404, "Not Found", "text/plain; charset=utf-8", "Not Found");
        }

        void pollNetwork()
        {
            if (listenFd == kInvalidSocket) {
                return;
            }

            std::uint32_t nowMs = static_cast<std::uint32_t>(SDL_GetTicks());

            while (clients.size() < 6) {
                sockaddr_in cliAddr {};
#if defined(_WIN32)
                int cliLen = sizeof(cliAddr);
#else
                socklen_t cliLen = sizeof(cliAddr);
#endif
                SocketHandle cfd = accept(listenFd, reinterpret_cast<sockaddr*>(&cliAddr), &cliLen);
                if (cfd == kInvalidSocket) {
                    break;
                }
                if (!setNonBlocking(cfd)) {
                    closeSock(cfd);
                    continue;
                }
#if defined(SO_NOSIGPIPE) && !defined(_WIN32)
                int yes = 1;
                setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
                ClientConn conn;
                conn.fd = cfd;
                conn.lastActiveMs = nowMs;
                clients.push_back(std::move(conn));
            }

            char buf[32768];
            for (std::size_t i = 0; i < clients.size();) {
                ClientConn& c = clients[i];
                bool drop = false;

                if (isConnTimedOut(c.lastActiveMs, nowMs, kClientTimeoutMs)) {
                    drop = true;
                }

                if (!drop && !c.writing) {
                    for (int step = 0; step < 8; step++) {
                        int n = static_cast<int>(recv(c.fd, buf, sizeof(buf), 0));
                        if (n > 0) {
                            c.lastActiveMs = nowMs;
                            std::size_t addBytes = static_cast<std::size_t>(n);

                            if (c.headerEnd == std::string::npos) {
                                if (c.inBuf.size() > kMaxHeaderBytes + 4u && addBytes > 0) {
                                    setHttpResponse(&c, 431, "Request Header Fields Too Large", "text/plain; charset=utf-8", "HTTP header exceeds 16 KiB limit");
                                    break;
                                }
                                c.inBuf.append(buf, addBytes);
                                HttpHeaderStatus scanStatus = findHeaderEndIncremental(c.inBuf, &c.headerScanOffset, kMaxHeaderBytes, &c.headerEnd);
                                if (scanStatus == HttpHeaderStatus::HeaderTooLarge) {
                                    setHttpResponse(&c, 431, "Request Header Fields Too Large", "text/plain; charset=utf-8", "HTTP header exceeds 16 KiB limit");
                                    break;
                                }
                                if (scanStatus != HttpHeaderStatus::Ok) {
                                    setHttpResponse(&c, 400, "Bad Request", "text/plain; charset=utf-8", "Malformed HTTP header");
                                    break;
                                }
                                if (c.headerEnd != std::string::npos) {
                                    HttpHeaderStatus parseStatus = parseHttpHeaders(c.inBuf.substr(0, c.headerEnd), kMaxUploadBytes, &c.headers);
                                    if (parseStatus == HttpHeaderStatus::PayloadTooLarge) {
                                        setHttpResponse(&c, 413, "Payload Too Large", "text/plain; charset=utf-8", "Archive exceeds 64 MB limit");
                                        break;
                                    }
                                    if (parseStatus == HttpHeaderStatus::ChunkedNotSupported) {
                                        setHttpResponse(&c, 501, "Not Implemented", "text/plain; charset=utf-8", "Chunked transfer encoding is not supported");
                                        break;
                                    }
                                    if (parseStatus != HttpHeaderStatus::Ok) {
                                        setHttpResponse(&c, 400, "Bad Request", "text/plain; charset=utf-8", "Bad Request");
                                        break;
                                    }
                                    if (c.headers.contentLength > 0) {
                                        // Reject unauthenticated, rate-limited, or cross-origin uploads
                                        // before buffering up to 64 MiB or claiming the large transfer slot.
                                        std::uint32_t remMs = 0;
                                        if (authLimiter.isLocked(nowMs, &remMs)) {
                                            setRateLimitedResponse(&c, remMs);
                                            break;
                                        }
                                        if (!constantTimeEqual(queryParam(c.headers.query, "k"), pin)) {
                                            authLimiter.recordFailure(nowMs);
                                            if (authLimiter.isLocked(nowMs, &remMs)) {
                                                setRateLimitedResponse(&c, remMs);
                                            } else {
                                                setHttpResponse(&c, 403, "Forbidden", "text/plain; charset=utf-8", "403 Forbidden: Invalid or missing PIN (?k=...)");
                                            }
                                            break;
                                        }
                                        if (c.headers.method == "POST" && c.headers.path == "/upload"
                                            && !isSameOriginUpload(c.headers.hasOrigin, c.headers.origin, c.headers.host)) {
                                            setHttpResponse(&c, 403, "Forbidden", "text/plain; charset=utf-8", "403 Forbidden: Cross-origin upload rejected");
                                            break;
                                        }
                                    }
                                    if (c.headers.contentLength > kLargePayloadThresholdBytes) {
                                        if (hasOtherLargeTransfer(&c)) {
                                            setHttpResponse(&c, 503, "Service Unavailable", "text/plain; charset=utf-8",
                                                "Server busy with another transfer; retry shortly", "Retry-After: 2\r\n");
                                            break;
                                        }
                                        c.holdsLargeSlot = true;
                                    }
                                    std::size_t bodySoFar = c.inBuf.size() - (c.headerEnd + 4);
                                    if (bodySoFar > kMaxUploadBytes) {
                                        setHttpResponse(&c, 413, "Payload Too Large", "text/plain; charset=utf-8", "Archive exceeds 64 MB limit");
                                        break;
                                    }
                                }
                            } else {
                                std::size_t bodySoFar = c.inBuf.size() - (c.headerEnd + 4);
                                if (addBytes > kMaxUploadBytes - bodySoFar) {
                                    setHttpResponse(&c, 413, "Payload Too Large", "text/plain; charset=utf-8", "Archive exceeds 64 MB limit");
                                    break;
                                }
                                c.inBuf.append(buf, addBytes);
                            }

                            if (c.headerEnd != std::string::npos && isHttpBodyComplete(c.inBuf.size(), c.headerEnd, c.headers.contentLength)) {
                                processHttpRequest(&c, nowMs);
                                break;
                            }
                        } else if (n == 0) {
                            drop = true;
                            break;
                        } else {
                            if (!sockWouldBlock()) {
                                drop = true;
                            }
                            break;
                        }
                    }
                }

                if (c.writing && !drop) {
                    for (int step = 0; step < 16; step++) {
                        const char* dataPtr = nullptr;
                        std::size_t remaining = 0;
                        bool sendingHeader = c.outHeaderSent < c.outHeader.size();
                        if (sendingHeader) {
                            dataPtr = c.outHeader.data() + c.outHeaderSent;
                            remaining = c.outHeader.size() - c.outHeaderSent;
                        } else if (c.outBodySent < c.outBody.size()) {
                            dataPtr = c.outBody.data() + c.outBodySent;
                            remaining = c.outBody.size() - c.outBodySent;
                        } else {
                            break;
                        }
                        std::size_t chunk = std::min<std::size_t>(65536, remaining);
                        int flags = 0;
#if defined(MSG_NOSIGNAL) && !defined(_WIN32)
                        flags = MSG_NOSIGNAL;
#endif
                        int sent = static_cast<int>(send(c.fd, dataPtr, static_cast<int>(chunk), flags));
                        if (sent > 0) {
                            c.lastActiveMs = nowMs;
                            if (sendingHeader) {
                                c.outHeaderSent += static_cast<std::size_t>(sent);
                            } else {
                                c.outBodySent += static_cast<std::size_t>(sent);
                            }
                        } else if (sent < 0 && sockWouldBlock()) {
                            break;
                        } else {
                            drop = true;
                            break;
                        }
                    }
                    if (c.outHeaderSent >= c.outHeader.size() && c.outBodySent >= c.outBody.size()) {
                        drop = true;
                    }
                }

                if (drop) {
                    closeSock(c.fd);
                    clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(i));
                } else {
                    ++i;
                }
            }
        }

        void build(MuiContext& ui) override
        {
            const MuiTheme& theme = muiTheme();
            const MuiThemePalette& pal = muiSkinPalette();
            bool skin = muiSkinIsRetroTheme();
            ui.dim();

            MuiRect safe = ui.safeRect();
            float cardW = std::min(safe.w - ui.dp(24.0f), ui.dp(660.0f));
            float cardH = std::min(safe.h - ui.dp(20.0f), ui.dp(340.0f));
            MuiRect card = { safe.centerX() - cardW * 0.5f, safe.centerY() - cardH * 0.5f, cardW, cardH };

            if (skin) {
                muiSkinDrawMetalPanel(card, ui.pixelsPerDp, true, false);
                muiSkinDrawCrtPanel(card.inset(ui.dp(6.0f)), ui.pixelsPerDp, true);
            } else {
                ui.panel(card);
            }

            MuiRect inner = card.inset(ui.dp(16.0f));
            float qrSide = std::min(inner.h - ui.dp(8.0f), inner.w * 0.38f);
            MuiRect qrBox = { inner.x, inner.centerY() - qrSide * 0.5f, qrSide, qrSide };

            // White quiet-zone card for instant camera QR scanning
            muiFillRoundRect(qrBox, ui.dp(6.0f), muiRgb(0xF6F8F6));
            muiStrokeRoundRect(qrBox, ui.dp(6.0f), ui.dp(1.5f), pal.warningAccent);

            if (qrSize > 0 && qrModules.size() == static_cast<std::size_t>(qrSize * qrSize)) {
                int quietModules = qrSize + 6;
                float modPx = std::floor((qrBox.w - ui.dp(8.0f)) / static_cast<float>(quietModules));
                if (modPx < 1.0f) {
                    modPx = (qrBox.w - ui.dp(8.0f)) / static_cast<float>(quietModules);
                }
                float totalDraw = modPx * qrSize;
                float ox = std::floor(qrBox.centerX() - totalDraw * 0.5f);
                float oy = std::floor(qrBox.centerY() - totalDraw * 0.5f);
                MuiColor darkCol = muiRgb(0x09110B);
                for (int y = 0; y < qrSize; y++) {
                    for (int x = 0; x < qrSize; x++) {
                        if (qrModules[static_cast<std::size_t>(y * qrSize + x)] != 0) {
                            muiFillRect({ ox + x * modPx, oy + y * modPx, std::ceil(modPx), std::ceil(modPx) }, darkCol);
                        }
                    }
                }
            }

            float rightX = qrBox.right() + ui.dp(16.0f);
            float rightW = inner.right() - rightX;
            float y = inner.y + ui.dp(2.0f);

            std::u32string title = muiDecodeGameText(muiText(1604, "LAN QR Save Transfer"));
            muiDrawTextAligned(title, { rightX, y, rightW, ui.dp(26.0f) }, muiFitTextSize(title, rightW, ui.dp(18.0f), ui.dp(13.0f)), skin ? pal.warningAccent : theme.accent, MuiAlign::Start, MuiAlign::Center);
            y += ui.dp(30.0f);

            std::u32string hint = muiDecodeGameText(muiText(1607, "Same Wi-Fi: scan QR or open URL in browser"));
            float hintSz = ui.dp(12.0f);
            for (const std::u32string& ln : muiWrapText(hint, rightW, hintSz)) {
                muiDrawText(ln, rightX, y, hintSz, skin ? pal.phosphorPrimary : theme.text);
                y += muiLineHeight(hintSz);
            }
            y += ui.dp(6.0f);

            MuiRect urlBox = { rightX, y, rightW, ui.dp(38.0f) };
            muiFillRoundRect(urlBox, ui.dp(5.0f), pal.crtBg);
            muiStrokeRoundRect(urlBox, ui.dp(5.0f), ui.dp(1.3f), pal.focusBracket);
            std::u32string urlText = muiDecodeUtf8(listenFd != kInvalidSocket ? url.c_str() : "---");
            muiDrawTextAligned(urlText, urlBox.inset(ui.dp(8.0f), 0.0f), muiFitTextSize(urlText, urlBox.w - ui.dp(16.0f), ui.dp(14.5f), ui.dp(10.0f)), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
            y = urlBox.bottom() + ui.dp(10.0f);

            int saveCount = getCachedSaveCount(static_cast<std::uint32_t>(SDL_GetTicks()));
            std::string pinLine = formatCeMessageLiteral(
                muiText(1608, "Access PIN: %s   |   Active Saves: %d"),
                { pin.c_str() },
                { saveCount });
            std::u32string pinU32 = muiDecodeGameText(pinLine.c_str());
            muiDrawTextAligned(pinU32, { rightX, y, rightW, ui.dp(22.0f) }, muiFitTextSize(pinU32, rightW, ui.dp(12.5f), ui.dp(10.0f)), skin ? pal.phosphorBright : theme.text, MuiAlign::Start, MuiAlign::Center);
            y += ui.dp(26.0f);

            std::u32string statusU32;
            MuiColor statusCol = skin ? pal.phosphorPrimary : theme.textDim;
            if (listenFd == kInvalidSocket) {
                statusU32 = muiDecodeGameText(muiText(1611, "Status: Failed to start local server"));
                statusCol = pal.dangerBorder;
            } else if (handledRequests == 0) {
                statusU32 = muiDecodeGameText(muiText(1609, "Status: Waiting for browser connection..."));
            } else {
                std::string stBuf = formatCeMessageLiteral(
                    muiText(1610, "Status: Connected (%d req) - %s"),
                    { lastEvent.c_str() },
                    { handledRequests });
                statusU32 = muiDecodeGameText(stBuf.c_str());
                statusCol = pal.warningAccent;
            }
            for (const std::u32string& ln : muiWrapText(statusU32, rightW, ui.dp(12.0f))) {
                muiDrawText(ln, rightX, y, ui.dp(12.0f), statusCol);
                y += muiLineHeight(ui.dp(12.0f));
            }

            float btnH = ui.dp(40.0f);
            MuiRect closeBtn = { rightX, inner.bottom() - btnH, rightW, btnH };
            if (ui.button("lan_transfer.close", closeBtn, muiDecodeGameText(muiText(1614, "Close Server")), MuiButtonStyle::Primary)) {
                _gsound_red_butt_press(-1, 0);
                finished = true;
            }
        }
    };

} // namespace

void muiLanSaveTransferRun()
{
    LanSaveTransferScreen screen;
    screen.startServer();
    muiPush(&screen);

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE || gamepadUiJustPressed(GamepadButton::B)) {
            screen.back();
        }
        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            screen.finished = true;
        }

        screen.pollNetwork();
        devAutotestTick();
        renderPresent();
        sharedFpsLimiter.throttle();
    }

    muiRemove(&screen);
    screen.stopServer();
    lsgMobileRefreshSlots();
}

#endif // defined(__EMSCRIPTEN__)

#endif // !defined(LAN_SAVE_TRANSFER_LOGIC_ONLY)

} // namespace fallout
