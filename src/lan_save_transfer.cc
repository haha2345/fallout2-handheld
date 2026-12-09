#include "lan_save_transfer.h"

#include <SDL.h>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#if !defined(__EMSCRIPTEN__)
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#endif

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
#include "save_storage.h"
#include "settings.h"

namespace fallout {

#if defined(__EMSCRIPTEN__)

void muiLanSaveTransferRun()
{
}

#else

namespace {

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

    constexpr std::size_t kMaxUploadBytes = 64u * 1024u * 1024u;
    constexpr std::size_t kMaxArchiveExportBytes = 192u * 1024u * 1024u;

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

            for (const std::string& relPath : relFiles) {
                std::string fullPath = dir + "/" + relPath;
                std::vector<std::uint8_t> data;
                if (!readWholeBinaryFile(fullPath, &data)) {
                    continue;
                }
                if (outZip->size() + data.size() + 256 > kMaxArchiveExportBytes) {
                    return false;
                }

                std::string entryName = std::string(slotFolder) + relPath;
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

        if (central.empty()) {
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

    bool isSafeSlotFileName(const std::string& name)
    {
        if (name.empty() || name.size() > 64 || name[0] == '.') {
            return false;
        }
        for (char c : name) {
            if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
        }
        return true;
    }

    // Extracts uploaded ZIP bytes into free manual save slots. Returns number of imported slots.
    int importSavesFromZipBytes(const std::uint8_t* bytes, std::size_t len, std::string* outErr)
    {
        if (bytes == nullptr || len < 22) {
            if (outErr != nullptr) *outErr = "Invalid ZIP archive";
            return 0;
        }

        // Locate EOCD record within the last 65557 bytes.
        std::size_t minPos = len > 65557 ? len - 65557 : 0;
        std::size_t eocdPos = std::string::npos;
        for (std::size_t pos = len - 22;; pos--) {
            if (readLe32(bytes + pos) == 0x06054B50u) {
                eocdPos = pos;
                break;
            }
            if (pos == minPos) {
                break;
            }
        }
        if (eocdPos == std::string::npos) {
            if (outErr != nullptr) *outErr = "ZIP central directory not found";
            return 0;
        }

        std::uint16_t entryCount = readLe16(bytes + eocdPos + 10);
        std::uint32_t cdSize = readLe32(bytes + eocdPos + 12);
        std::uint32_t cdOffset = readLe32(bytes + eocdPos + 16);
        if (static_cast<std::uint64_t>(cdOffset) + cdSize > len || entryCount == 0 || entryCount > 4096) {
            if (outErr != nullptr) *outErr = "Corrupt ZIP directory bounds";
            return 0;
        }

        // Group extracted files by logical group key ("SLOT01", etc., or "_ROOT_").
        std::map<std::string, std::map<std::string, std::string>> slotGroups;
        std::size_t cdCur = cdOffset;
        std::size_t totalUnpacked = 0;

        for (std::uint16_t i = 0; i < entryCount; i++) {
            if (cdCur + 46 > cdOffset + cdSize || readLe32(bytes + cdCur) != 0x02014B50u) {
                if (outErr != nullptr) *outErr = "Corrupt ZIP central header";
                return 0;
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

            if (cdCur + 46 + nameLen + extraLen + commentLen > cdOffset + cdSize) {
                if (outErr != nullptr) *outErr = "Truncated ZIP entry";
                return 0;
            }
            std::string rawPath(reinterpret_cast<const char*>(bytes + cdCur + 46), nameLen);
            cdCur += 46 + nameLen + extraLen + commentLen;

            for (char& ch : rawPath) {
                if (ch == '\\') ch = '/';
            }
            if (rawPath.empty() || rawPath.back() == '/') {
                continue; // directory entry
            }
            if ((flags & 0x01) != 0 || (method != 0 && method != 8)) {
                if (outErr != nullptr) *outErr = "Encrypted or unsupported ZIP compression";
                return 0;
            }
            if (uncompSize > 32u * 1024u * 1024u || totalUnpacked + uncompSize > kMaxArchiveExportBytes) {
                if (outErr != nullptr) *outErr = "Archive unpacked size limit exceeded";
                return 0;
            }

            // Parse group & basename safely (reject '..')
            if (rawPath.find("..") != std::string::npos) {
                continue;
            }
            std::vector<std::string> segs;
            std::size_t p = 0;
            while (p < rawPath.size()) {
                std::size_t sl = rawPath.find('/', p);
                std::string seg = sl == std::string::npos ? rawPath.substr(p) : rawPath.substr(p, sl - p);
                if (!seg.empty()) {
                    segs.push_back(seg);
                }
                if (sl == std::string::npos) break;
                p = sl + 1;
            }
            if (segs.empty()) {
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
                    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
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

            if (static_cast<std::uint64_t>(localOff) + 30 > len || readLe32(bytes + localOff) != 0x04034B50u) {
                if (outErr != nullptr) *outErr = "Corrupt ZIP local header";
                return 0;
            }
            std::uint16_t lNameLen = readLe16(bytes + localOff + 26);
            std::uint16_t lExtraLen = readLe16(bytes + localOff + 28);
            std::size_t dataStart = static_cast<std::size_t>(localOff) + 30 + lNameLen + lExtraLen;
            if (dataStart + compSize > len) {
                if (outErr != nullptr) *outErr = "Truncated ZIP payload";
                return 0;
            }

            std::string fileBytes;
            fileBytes.resize(uncompSize);
            if (method == 0) {
                if (compSize != uncompSize) {
                    if (outErr != nullptr) *outErr = "Mismatched Store entry size";
                    return 0;
                }
                if (uncompSize > 0) {
                    std::memcpy(&fileBytes[0], bytes + dataStart, uncompSize);
                }
            } else {
                z_stream zs {};
                if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                    if (outErr != nullptr) *outErr = "zlib init failed";
                    return 0;
                }
                zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(bytes + dataStart));
                zs.avail_in = static_cast<uInt>(compSize);
                zs.next_out = reinterpret_cast<Bytef*>(uncompSize > 0 ? &fileBytes[0] : nullptr);
                zs.avail_out = static_cast<uInt>(uncompSize);
                int zrc = inflate(&zs, Z_FINISH);
                inflateEnd(&zs);
                if (zrc != Z_STREAM_END) {
                    if (outErr != nullptr) *outErr = "Deflate decompression failed";
                    return 0;
                }
            }

            std::uint32_t actualCrc = static_cast<std::uint32_t>(crc32(0L, Z_NULL, 0));
            if (!fileBytes.empty()) {
                actualCrc = static_cast<std::uint32_t>(crc32(actualCrc, reinterpret_cast<const Bytef*>(fileBytes.data()), static_cast<uInt>(fileBytes.size())));
            }
            if (actualCrc != expectedCrc) {
                if (outErr != nullptr) *outErr = "CRC32 mismatch in ZIP";
                return 0;
            }

            totalUnpacked += uncompSize;
            slotGroups[groupKey][relPath] = std::move(fileBytes);
        }

        lsgMobileRefreshSlots();
        int totalSlots = lsgGetTotalSlotCount();
        int imported = 0;

        for (auto& kv : slotGroups) {
            auto& filesMap = kv.second;
            bool hasSaveDat = false;
            for (const auto& fkv : filesMap) {
                std::string upper = fkv.first;
                for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (upper == "SAVE.DAT" && fkv.second.size() >= 512) {
                    hasSaveDat = true;
                    break;
                }
            }
            if (!hasSaveDat) {
                continue;
            }

            int targetSlot = -1;
            if (kv.first.size() >= 5 && kv.first.compare(0, 4, "SLOT") == 0) {
                int slotNum = std::atoi(kv.first.c_str() + 4);
                if (slotNum >= 1 && slotNum <= totalSlots) {
                    MobileSaveSlotInfo prefInfo;
                    if (lsgMobileGetSlotInfo(slotNum - 1, &prefInfo) && prefInfo.state == MobileSaveSlotState::Empty) {
                        targetSlot = slotNum - 1;
                    }
                }
            }
            if (targetSlot < 0) {
                targetSlot = lsgFindFreeManualSlot();
            }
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
                for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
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
                if (r.slot >= 995) {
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
            + htmlEscape(pin) + "',{method:'POST',headers:{'Content-Type':'application/octet-stream'},body:f});"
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
            if (amp == std::string::npos) break;
            pos = amp + 1;
        }
        return std::string();
    }

    struct ClientConn {
        SocketHandle fd = kInvalidSocket;
        std::string inBuf;
        std::size_t headerEnd = std::string::npos;
        std::size_t contentLength = 0;
        std::string outBuf;
        std::size_t outSent = 0;
        bool writing = false;
    };

    class LanSaveTransferScreen : public MuiScreen {
    public:
        SocketHandle listenFd = kInvalidSocket;
        std::vector<ClientConn> clients;
        std::string ip;
        int port = 0;
        std::string pin;
        std::string url;
        int qrSize = 0;
        std::vector<std::uint8_t> qrModules;
        int handledRequests = 0;
        std::string lastEvent;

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
            if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
                wsaStarted = true;
            }
#endif
            std::mt19937 rng(static_cast<unsigned int>(SDL_GetTicks()) ^ static_cast<unsigned int>(std::time(nullptr)) ^ 0xA5C3F19Du);
            unsigned int code = (rng() % 900000u) + 100000u;
            char pinBuf[16];
            std::snprintf(pinBuf, sizeof(pinBuf), "%06u", code);
            pin = pinBuf;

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

        std::string makeHttpResponse(int code, const char* statusText, const char* contentType, const std::string& body, const char* extraHeader = nullptr)
        {
            char head[512];
            std::snprintf(head, sizeof(head),
                "HTTP/1.1 %d %s\r\n"
                "Content-Type: %s\r\n"
                "Content-Length: %zu\r\n"
                "Cache-Control: no-store\r\n"
                "Connection: close\r\n"
                "%s"
                "\r\n",
                code, statusText, contentType, body.size(), extraHeader != nullptr ? extraHeader : "");
            std::string resp(head);
            resp.append(body);
            return resp;
        }

        void processHttpRequest(ClientConn* c)
        {
            std::size_t lineEnd = c->inBuf.find("\r\n");
            if (lineEnd == std::string::npos) {
                c->outBuf = makeHttpResponse(400, "Bad Request", "text/plain; charset=utf-8", "Bad Request");
                c->writing = true;
                return;
            }
            std::string reqLine = c->inBuf.substr(0, lineEnd);
            std::size_t sp1 = reqLine.find(' ');
            std::size_t sp2 = sp1 == std::string::npos ? std::string::npos : reqLine.find(' ', sp1 + 1);
            if (sp1 == std::string::npos || sp2 == std::string::npos) {
                c->outBuf = makeHttpResponse(400, "Bad Request", "text/plain; charset=utf-8", "Bad Request");
                c->writing = true;
                return;
            }
            std::string method = reqLine.substr(0, sp1);
            std::string target = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
            std::string path = target;
            std::string query;
            std::size_t qm = target.find('?');
            if (qm != std::string::npos) {
                path = target.substr(0, qm);
                query = target.substr(qm + 1);
            }

            if (path == "/favicon.ico") {
                c->outBuf = makeHttpResponse(204, "No Content", "text/plain", "");
                c->writing = true;
                return;
            }

            if (queryParam(query, "k") != pin) {
                c->outBuf = makeHttpResponse(403, "Forbidden", "text/plain; charset=utf-8", "403 Forbidden: Invalid or missing PIN (?k=...)");
                c->writing = true;
                return;
            }

            ++handledRequests;

            if (method == "GET" && (path == "/" || path == "/index.html")) {
                lastEvent = "Web UI";
                c->outBuf = makeHttpResponse(200, "OK", "text/html; charset=utf-8", buildHtmlPage(pin));
                c->writing = true;
                return;
            }

            if (method == "GET" && path == "/download") {
                std::string slotParam = queryParam(query, "slot");
                int slot = slotParam == "all" ? -1 : std::atoi(slotParam.c_str());
                std::string zipBytes;
                if (!buildSavesZipArchive(slot, &zipBytes)) {
                    c->outBuf = makeHttpResponse(404, "Not Found", "text/plain; charset=utf-8", "No save files available");
                    c->writing = true;
                    return;
                }
                char disp[128];
                if (slot < 0) {
                    std::snprintf(disp, sizeof(disp), "Content-Disposition: attachment; filename=\"fallout2_saves_all.zip\"\r\n");
                } else {
                    std::snprintf(disp, sizeof(disp), "Content-Disposition: attachment; filename=\"fallout2_SLOT%02d.zip\"\r\n", slot + 1);
                }
                lastEvent = muiText(1613, "Sent save archive to browser");
                c->outBuf = makeHttpResponse(200, "OK", "application/zip", zipBytes, disp);
                c->writing = true;
                return;
            }

            if (method == "POST" && path == "/upload") {
                std::size_t bodyOffset = c->headerEnd + 4;
                const std::uint8_t* bodyPtr = reinterpret_cast<const std::uint8_t*>(c->inBuf.data() + bodyOffset);
                std::size_t bodyLen = std::min(c->contentLength, c->inBuf.size() - bodyOffset);
                std::string err;
                int count = importSavesFromZipBytes(bodyPtr, bodyLen, &err);
                if (count > 0) {
                    _gsound_med_butt_press(-1, 0);
                    char msg[192];
                    std::snprintf(msg, sizeof(msg), muiText(1612, "Imported %d save slot(s) via Wi-Fi"), count);
                    lastEvent = msg;
                    muiNotify(msg, MuiNoticeKind::Log);
                    c->outBuf = makeHttpResponse(200, "OK", "text/plain; charset=utf-8", u32ToUtf8(muiDecodeGameText(msg)));
                } else {
                    soundPlayFile("iisxxxx1");
                    c->outBuf = makeHttpResponse(400, "Bad Request", "text/plain; charset=utf-8", "Import failed: " + err);
                }
                c->writing = true;
                return;
            }

            c->outBuf = makeHttpResponse(404, "Not Found", "text/plain; charset=utf-8", "Not Found");
            c->writing = true;
        }

        void pollNetwork()
        {
            if (listenFd == kInvalidSocket) {
                return;
            }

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
                clients.push_back(std::move(conn));
            }

            char buf[32768];
            for (std::size_t i = 0; i < clients.size();) {
                ClientConn& c = clients[i];
                bool drop = false;

                if (!c.writing) {
                    for (int step = 0; step < 8; step++) {
                        int n = static_cast<int>(recv(c.fd, buf, sizeof(buf), 0));
                        if (n > 0) {
                            if (c.inBuf.size() + static_cast<std::size_t>(n) > kMaxUploadBytes + 16384) {
                                c.outBuf = makeHttpResponse(413, "Payload Too Large", "text/plain", "Archive exceeds 64 MB limit");
                                c.writing = true;
                                break;
                            }
                            c.inBuf.append(buf, static_cast<std::size_t>(n));
                            if (c.headerEnd == std::string::npos) {
                                c.headerEnd = c.inBuf.find("\r\n\r\n");
                                if (c.headerEnd != std::string::npos) {
                                    std::string headersLower = c.inBuf.substr(0, c.headerEnd);
                                    for (char& ch : headersLower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                                    std::size_t clPos = headersLower.find("content-length:");
                                    if (clPos != std::string::npos) {
                                        c.contentLength = static_cast<std::size_t>(std::strtoull(headersLower.c_str() + clPos + 15, nullptr, 10));
                                    }
                                }
                            }
                            if (c.headerEnd != std::string::npos && c.inBuf.size() >= c.headerEnd + 4 + c.contentLength) {
                                processHttpRequest(&c);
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
                    for (int step = 0; step < 16 && c.outSent < c.outBuf.size(); step++) {
                        std::size_t chunk = std::min<std::size_t>(65536, c.outBuf.size() - c.outSent);
                        int flags = 0;
#if defined(MSG_NOSIGNAL) && !defined(_WIN32)
                        flags = MSG_NOSIGNAL;
#endif
                        int sent = static_cast<int>(send(c.fd, c.outBuf.data() + c.outSent, static_cast<int>(chunk), flags));
                        if (sent > 0) {
                            c.outSent += static_cast<std::size_t>(sent);
                        } else if (sent < 0 && sockWouldBlock()) {
                            break;
                        } else {
                            drop = true;
                            break;
                        }
                    }
                    if (c.outSent >= c.outBuf.size()) {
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
            bool skin = settings.handheld.industrial_skin;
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
            muiStrokeRoundRect(qrBox, ui.dp(6.0f), ui.dp(1.5f), kSkinAmber);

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
            muiDrawTextAligned(title, { rightX, y, rightW, ui.dp(26.0f) }, muiFitTextSize(title, rightW, ui.dp(18.0f), ui.dp(13.0f)), skin ? kSkinAmber : theme.accent, MuiAlign::Start, MuiAlign::Center);
            y += ui.dp(30.0f);

            std::u32string hint = muiDecodeGameText(muiText(1607, "Same Wi-Fi: scan QR or open URL in browser"));
            float hintSz = ui.dp(12.0f);
            for (const std::u32string& ln : muiWrapText(hint, rightW, hintSz)) {
                muiDrawText(ln, rightX, y, hintSz, skin ? kSkinCrtGreen : theme.text);
                y += muiLineHeight(hintSz);
            }
            y += ui.dp(6.0f);

            MuiRect urlBox = { rightX, y, rightW, ui.dp(38.0f) };
            muiFillRoundRect(urlBox, ui.dp(5.0f), muiRgb(0x061009, 235));
            muiStrokeRoundRect(urlBox, ui.dp(5.0f), ui.dp(1.3f), kSkinFocusGold);
            std::u32string urlText = muiDecodeUtf8(listenFd != kInvalidSocket ? url.c_str() : "---");
            muiDrawTextAligned(urlText, urlBox.inset(ui.dp(8.0f), 0.0f), muiFitTextSize(urlText, urlBox.w - ui.dp(16.0f), ui.dp(14.5f), ui.dp(10.0f)), kSkinAmber, MuiAlign::Center, MuiAlign::Center);
            y = urlBox.bottom() + ui.dp(10.0f);

            int saveCount = static_cast<int>(lsgAllSaveDatPaths().size());
            char pinLine[160];
            std::snprintf(pinLine, sizeof(pinLine), muiText(1608, "Access PIN: %s   |   Active Saves: %d"), pin.c_str(), saveCount);
            std::u32string pinU32 = muiDecodeGameText(pinLine);
            muiDrawTextAligned(pinU32, { rightX, y, rightW, ui.dp(22.0f) }, muiFitTextSize(pinU32, rightW, ui.dp(12.5f), ui.dp(10.0f)), skin ? kSkinCrtGreenBright : theme.text, MuiAlign::Start, MuiAlign::Center);
            y += ui.dp(26.0f);

            std::u32string statusU32;
            MuiColor statusCol = skin ? kSkinCrtGreen : theme.textDim;
            if (listenFd == kInvalidSocket) {
                statusU32 = muiDecodeGameText(muiText(1611, "Status: Failed to start local server"));
                statusCol = kSkinDangerRed;
            } else if (handledRequests == 0) {
                statusU32 = muiDecodeGameText(muiText(1609, "Status: Waiting for browser connection..."));
            } else {
                char stBuf[256];
                std::snprintf(stBuf, sizeof(stBuf), muiText(1610, "Status: Connected (%d req) - %s"), handledRequests, lastEvent.c_str());
                statusU32 = muiDecodeGameText(stBuf);
                statusCol = kSkinAmber;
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
        if (keyCode == KEY_ESCAPE || gamepadJustPressed(GamepadButton::B)) {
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

#endif

} // namespace fallout
