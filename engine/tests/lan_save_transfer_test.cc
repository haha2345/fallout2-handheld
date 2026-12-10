#include "lan_save_transfer.h"

#include <zlib.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace fallout::lanTransferDetail;

#define CHECK(expr)                                                                           \
    do {                                                                                      \
        if (!(expr)) {                                                                        \
            std::fprintf(stderr, "lan_save_transfer_test:%d: FAILED: %s\n", __LINE__, #expr); \
            return EXIT_FAILURE;                                                              \
        }                                                                                     \
    } while (0)

void appendLe16(std::vector<std::uint8_t>* out, std::uint16_t v)
{
    out->push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out->push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

void appendLe32(std::vector<std::uint8_t>* out, std::uint32_t v)
{
    out->push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out->push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out->push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out->push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

std::vector<std::uint8_t> rawDeflate(const std::string& input)
{
    z_stream zs {};
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return {};
    }
    std::vector<std::uint8_t> out(deflateBound(&zs, static_cast<uLong>(input.size())) + 16);
    std::uint8_t dummyIn = 0;
    zs.next_in = const_cast<Bytef*>(input.empty() ? &dummyIn : reinterpret_cast<const Bytef*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    int rc = deflate(&zs, Z_FINISH);
    std::size_t produced = static_cast<std::size_t>(zs.total_out);
    deflateEnd(&zs);
    if (rc != Z_STREAM_END) {
        return {};
    }
    out.resize(produced);
    return out;
}

std::uint32_t calcCrc32(const std::string& data)
{
    std::uint32_t crc = static_cast<std::uint32_t>(crc32(0L, Z_NULL, 0));
    if (!data.empty()) {
        crc = static_cast<std::uint32_t>(crc32(crc, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
    }
    return crc;
}

struct ZipSpecEntry {
    std::string name;
    std::uint16_t method = 0; // 0 = Store, 8 = Deflate
    std::vector<std::uint8_t> compressedData;
    std::uint32_t claimedCompSize = 0;
    std::uint32_t claimedUncompSize = 0;
    std::uint32_t claimedCrc = 0;
    bool overrideLocalOffset = false;
    std::uint32_t forcedLocalOffset = 0;
};

ZipSpecEntry makeStoreEntry(const std::string& name, const std::string& payload)
{
    ZipSpecEntry e;
    e.name = name;
    e.method = 0;
    e.compressedData.assign(payload.begin(), payload.end());
    e.claimedCompSize = static_cast<std::uint32_t>(payload.size());
    e.claimedUncompSize = static_cast<std::uint32_t>(payload.size());
    e.claimedCrc = calcCrc32(payload);
    return e;
}

ZipSpecEntry makeDeflateEntry(const std::string& name, const std::string& payload)
{
    ZipSpecEntry e;
    e.name = name;
    e.method = 8;
    e.compressedData = rawDeflate(payload);
    e.claimedCompSize = static_cast<std::uint32_t>(e.compressedData.size());
    e.claimedUncompSize = static_cast<std::uint32_t>(payload.size());
    e.claimedCrc = calcCrc32(payload);
    return e;
}

std::vector<std::uint8_t> buildCustomZip(
    const std::vector<ZipSpecEntry>& entries,
    const std::string& eocdComment = std::string(),
    bool corruptCommentLen = false)
{
    std::vector<std::uint8_t> zip;
    std::vector<std::uint32_t> localOffsets;
    localOffsets.reserve(entries.size());

    for (const ZipSpecEntry& e : entries) {
        std::uint32_t localOff = static_cast<std::uint32_t>(zip.size());
        localOffsets.push_back(e.overrideLocalOffset ? e.forcedLocalOffset : localOff);

        appendLe32(&zip, 0x04034B50u);
        appendLe16(&zip, 20);
        appendLe16(&zip, 0x0800);
        appendLe16(&zip, e.method);
        appendLe16(&zip, 0);
        appendLe16(&zip, 0);
        appendLe32(&zip, e.claimedCrc);
        appendLe32(&zip, e.claimedCompSize);
        appendLe32(&zip, e.claimedUncompSize);
        appendLe16(&zip, static_cast<std::uint16_t>(e.name.size()));
        appendLe16(&zip, 0);
        zip.insert(zip.end(), e.name.begin(), e.name.end());
        zip.insert(zip.end(), e.compressedData.begin(), e.compressedData.end());
    }

    std::uint32_t cdOffset = static_cast<std::uint32_t>(zip.size());
    for (std::size_t i = 0; i < entries.size(); i++) {
        const ZipSpecEntry& e = entries[i];
        appendLe32(&zip, 0x02014B50u);
        appendLe16(&zip, 20);
        appendLe16(&zip, 20);
        appendLe16(&zip, 0x0800);
        appendLe16(&zip, e.method);
        appendLe16(&zip, 0);
        appendLe16(&zip, 0);
        appendLe32(&zip, e.claimedCrc);
        appendLe32(&zip, e.claimedCompSize);
        appendLe32(&zip, e.claimedUncompSize);
        appendLe16(&zip, static_cast<std::uint16_t>(e.name.size()));
        appendLe16(&zip, 0);
        appendLe16(&zip, 0);
        appendLe16(&zip, 0);
        appendLe16(&zip, 0);
        appendLe32(&zip, 0);
        appendLe32(&zip, localOffsets[i]);
        zip.insert(zip.end(), e.name.begin(), e.name.end());
    }
    std::uint32_t cdSize = static_cast<std::uint32_t>(zip.size()) - cdOffset;

    appendLe32(&zip, 0x06054B50u);
    appendLe16(&zip, 0);
    appendLe16(&zip, 0);
    appendLe16(&zip, static_cast<std::uint16_t>(entries.size()));
    appendLe16(&zip, static_cast<std::uint16_t>(entries.size()));
    appendLe32(&zip, cdSize);
    appendLe32(&zip, cdOffset);
    std::uint16_t reportedCommentLen = static_cast<std::uint16_t>(eocdComment.size());
    if (corruptCommentLen) {
        reportedCommentLen = static_cast<std::uint16_t>(reportedCommentLen + 3u);
    }
    appendLe16(&zip, reportedCommentLen);
    zip.insert(zip.end(), eocdComment.begin(), eocdComment.end());
    return zip;
}

} // namespace

int main()
{
    // 1. P0-5: Incremental header end scanning & 16 KiB header limit
    {
        std::string buf = "POST /upload?k=123456 HTTP/1.1\r\nHost: 192.168.1.5:18220\r";
        std::size_t scanOffset = 0;
        std::size_t headerEnd = std::string::npos;
        CHECK(findHeaderEndIncremental(buf, &scanOffset, kMaxHeaderBytes, &headerEnd) == HttpHeaderStatus::Ok);
        CHECK(headerEnd == std::string::npos);

        buf += "\n\r";
        CHECK(findHeaderEndIncremental(buf, &scanOffset, kMaxHeaderBytes, &headerEnd) == HttpHeaderStatus::Ok);
        CHECK(headerEnd == std::string::npos);

        buf += "\nBODY";
        CHECK(findHeaderEndIncremental(buf, &scanOffset, kMaxHeaderBytes, &headerEnd) == HttpHeaderStatus::Ok);
        CHECK(headerEnd == buf.size() - 8); // index of "\r\n\r\n"

        // Oversized header without terminator must be rejected at 16 KiB.
        std::string bigHdr(kMaxHeaderBytes + 1, 'A');
        scanOffset = 0;
        headerEnd = std::string::npos;
        CHECK(findHeaderEndIncremental(bigHdr, &scanOffset, kMaxHeaderBytes, &headerEnd) == HttpHeaderStatus::HeaderTooLarge);

        // Header ending after kMaxHeaderBytes must be rejected even if "\r\n\r\n" is present.
        bigHdr += "\r\n\r\n";
        scanOffset = 0;
        CHECK(findHeaderEndIncremental(bigHdr, &scanOffset, kMaxHeaderBytes, &headerEnd) == HttpHeaderStatus::HeaderTooLarge);

        // Valid small header + >16 KiB body in one recv must succeed.
        std::string hdrPlusBigBody = "POST /upload?k=123456 HTTP/1.1\r\nContent-Length: 20000\r\n\r\n" + std::string(20000, 'Z');
        scanOffset = 0;
        headerEnd = std::string::npos;
        CHECK(findHeaderEndIncremental(hdrPlusBigBody, &scanOffset, kMaxHeaderBytes, &headerEnd) == HttpHeaderStatus::Ok);
        CHECK(headerEnd != std::string::npos && headerEnd < kMaxHeaderBytes);
    }

    // 2. P0-5: Strict HTTP header parsing, Content-Length validation, chunked rejection, overflow-safe body check
    {
        ParsedHttpHeaders h;
        // Decoy X-Fake-Content-Length must not spoof real Content-Length.
        std::string validReq =
            "POST /upload?k=654321 HTTP/1.1\r\n"
            "Host: 192.168.1.9:18220\r\n"
            "Origin: http://192.168.1.9:18220\r\n"
            "X-Fake-Content-Length: 0\r\n"
            "cOnTeNt-LeNgTh: 1024";
        CHECK(parseHttpHeaders(validReq, kMaxUploadBytes, &h) == HttpHeaderStatus::Ok);
        CHECK(h.method == "POST" && h.path == "/upload" && h.query == "k=654321");
        CHECK(h.hasContentLength && h.contentLength == 1024);
        CHECK(h.host == "192.168.1.9:18220" && h.hasOrigin && h.origin == "http://192.168.1.9:18220");

        // Negative / signed / junk / overflowing Content-Length must be rejected.
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: -1", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: +10", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: 10abc", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: ", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: 99999999999999999999999999", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);

        // Exceeding kMaxUploadBytes returns PayloadTooLarge (413).
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: 67108865", kMaxUploadBytes, &h) == HttpHeaderStatus::PayloadTooLarge);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: 67108864", kMaxUploadBytes, &h) == HttpHeaderStatus::Ok);

        // Duplicate Content-Length and Transfer-Encoding: chunked must be rejected.
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: 10\r\nContent-Length: 20", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length: 10\r\nContent-Length: 10", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nTransfer-Encoding: chunked", kMaxUploadBytes, &h) == HttpHeaderStatus::ChunkedNotSupported);

        // Header name smuggling with trailing whitespace before ':' must be rejected.
        CHECK(parseHttpHeaders("POST /upload HTTP/1.1\r\nContent-Length : 10", kMaxUploadBytes, &h) == HttpHeaderStatus::BadRequest);

        // Overflow-safe body completion check:
        CHECK(!isHttpBodyComplete(100, 50, std::numeric_limits<std::size_t>::max()));
        CHECK(!isHttpBodyComplete(100, 50, 47));
        CHECK(isHttpBodyComplete(100, 50, 46));
        CHECK(isHttpBodyComplete(100, 50, 0));

        // Wrap-safe 32-bit tick idle timeout:
        CHECK(!isConnTimedOut(1000u, 15999u, 15000u));
        CHECK(isConnTimedOut(1000u, 16000u, 15000u));
        CHECK(!isConnTimedOut(0xFFFFF000u, 0x00001000u, 15000u)); // 8192ms elapsed across wrap
        CHECK(isConnTimedOut(0xFFFFF000u, 0x00003000u, 15000u));  // 16384ms elapsed across wrap
    }

    // 3. P1-3: CSPRNG PIN, constant-time compare, brute-force limiter & same-origin upload guard
    {
        std::set<std::string> uniquePins;
        for (int i = 0; i < 20; i++) {
            std::string p = generateSecurePin6();
            CHECK(p.size() == 6);
            int num = 0;
            CHECK(parseStrictUnsignedInt(p, 999999, &num));
            CHECK(num >= 100000 && num <= 999999);
            uniquePins.insert(p);
        }
        CHECK(uniquePins.size() > 1);

        CHECK(constantTimeEqual("123456", "123456"));
        CHECK(!constantTimeEqual("123456", "123457"));
        CHECK(!constantTimeEqual("123456", "12345"));

        PinAuthLimiter lim;
        std::uint32_t rem = 0;
        for (int i = 0; i < 4; i++) {
            lim.recordFailure(1000u + static_cast<std::uint32_t>(i) * 100u);
            CHECK(!lim.isLocked(1500u, &rem));
        }
        // 5th failure locks for 30 seconds (tested across 32-bit tick wraparound).
        std::uint32_t lockAt = 0xFFFFD000u;
        lim.recordFailure(lockAt);
        CHECK(lim.isLocked(lockAt + 5000u, &rem));
        CHECK(rem == 25000u);
        CHECK(lim.isLocked(static_cast<std::uint32_t>(lockAt + 29999u), &rem));
        CHECK(rem == 1u);
        CHECK(!lim.isLocked(static_cast<std::uint32_t>(lockAt + 30000u), &rem));

        // Failure right after unlock escalates exponentially to 60s.
        std::uint32_t t2 = static_cast<std::uint32_t>(lockAt + 30000u);
        lim.recordFailure(t2);
        CHECK(lim.isLocked(static_cast<std::uint32_t>(t2 + 1000u), &rem));
        CHECK(rem == 59000u);

        // Successful auth clears lockout and resets backoff level.
        lim.recordSuccess();
        CHECK(!lim.isLocked(t2 + 1000u, &rem));
        lim.recordFailure(t2 + 2000u);
        CHECK(!lim.isLocked(t2 + 2000u, &rem));

        // Same-origin upload check:
        CHECK(isSameOriginUpload(false, "", "192.168.1.9:18220")); // non-browser client without Origin
        CHECK(isSameOriginUpload(true, "http://192.168.1.9:18220", "192.168.1.9:18220"));
        CHECK(isSameOriginUpload(true, "HTTP://192.168.1.9:18220", "192.168.1.9:18220"));
        CHECK(isSameOriginUpload(true, "http://192.168.1.9:80", "192.168.1.9"));
        CHECK(!isSameOriginUpload(true, "http://evil.example:18220", "192.168.1.9:18220"));
        CHECK(!isSameOriginUpload(true, "http://192.168.1.9:9999", "192.168.1.9:18220"));
        CHECK(!isSameOriginUpload(true, "null", "192.168.1.9:18220"));
        CHECK(!isSameOriginUpload(true, "", "192.168.1.9:18220"));
        CHECK(!isSameOriginUpload(true, "http://192.168.1.9:18220@evil.com", "192.168.1.9:18220"));
        CHECK(!isSameOriginUpload(true, "http://192.168.1.9:18220/extra", "192.168.1.9:18220"));
        CHECK(!isSameOriginUpload(true, "http://192.168.1.9:18220", ""));
    }

    // 4. P0-4 & P1-4 & P2-9: ZIP security boundaries
    {
        std::string savePayload(600, 'S');
        SlotFileGroups groups;
        std::string err;

        // 4a. Valid Store + Deflate + 0-byte Deflate file (regression for next_out == nullptr Z_STREAM_ERROR):
        auto validZip = buildCustomZip({
            makeStoreEntry("SLOT01/SAVE.DAT", savePayload),
            makeDeflateEntry("SLOT01/MAP.SAV", "deflated-map-content-1234567890"),
            makeDeflateEntry("SLOT01/EMPTY.DAT", ""),
        });
        CHECK(extractZipEntries(validZip.data(), validZip.size(), &groups, &err));
        CHECK(groups.size() == 1 && groups.count("SLOT01") == 1);
        CHECK(groups["SLOT01"]["SAVE.DAT"] == savePayload);
        CHECK(groups["SLOT01"]["MAP.SAV"] == "deflated-map-content-1234567890");
        CHECK(groups["SLOT01"].count("EMPTY.DAT") == 1 && groups["SLOT01"]["EMPTY.DAT"].empty());

        // 4b. P0-4: 32-bit wrap-around compSize = 0xFFFFFFFF must be rejected cleanly.
        {
            ZipSpecEntry badComp = makeDeflateEntry("SLOT01/SAVE.DAT", savePayload);
            badComp.claimedCompSize = 0xFFFFFFFFu;
            auto badZip = buildCustomZip({ badComp });
            CHECK(!extractZipEntries(badZip.data(), badZip.size(), &groups, &err));
            CHECK(groups.empty());
        }

        // 4c. P0-4: localOffset near UINT32_MAX overflow must be rejected cleanly.
        {
            ZipSpecEntry badOff = makeStoreEntry("SLOT01/SAVE.DAT", savePayload);
            badOff.overrideLocalOffset = true;
            badOff.forcedLocalOffset = 0xFFFFFFF0u;
            auto badZip = buildCustomZip({ badOff });
            CHECK(!extractZipEntries(badZip.data(), badZip.size(), &groups, &err));
            CHECK(groups.empty());
        }

        // 4d. P1-4: Short deflate stream padded with trailing zeros to match forged CRC32 must be rejected.
        {
            std::string shortText = "HELLO";
            std::string zeroPadded = shortText + std::string(1024, '\0');
            ZipSpecEntry forged;
            forged.name = "SLOT01/SAVE.DAT";
            forged.method = 8;
            forged.compressedData = rawDeflate(shortText);
            forged.claimedCompSize = static_cast<std::uint32_t>(forged.compressedData.size());
            forged.claimedUncompSize = static_cast<std::uint32_t>(zeroPadded.size());
            forged.claimedCrc = calcCrc32(zeroPadded); // crafted CRC matching zero-padded buffer
            auto badZip = buildCustomZip({ forged });
            CHECK(!extractZipEntries(badZip.data(), badZip.size(), &groups, &err));
            CHECK(groups.empty());
        }

        // 4e. P1-4: Deflate stream decompressing to >0 bytes while claiming uncompSize == 0 must be rejected.
        {
            ZipSpecEntry forged = makeDeflateEntry("SLOT01/SAVE.DAT", "NONEMPTY");
            forged.claimedUncompSize = 0;
            forged.claimedCrc = calcCrc32("");
            auto badZip = buildCustomZip({ forged });
            CHECK(!extractZipEntries(badZip.data(), badZip.size(), &groups, &err));
            CHECK(groups.empty());
        }

        // 4f. P1-4: Case-conflicting filenames in same slot (SAVE.DAT + save.dat) must reject whole archive.
        {
            auto conflictZip = buildCustomZip({
                makeStoreEntry("SLOT01/SAVE.DAT", savePayload),
                makeStoreEntry("SLOT01/save.dat", ""),
            });
            CHECK(!extractZipEntries(conflictZip.data(), conflictZip.size(), &groups, &err));
            CHECK(groups.empty());
        }

        // 4g. P1-4: Duplicate identical path in same slot must reject whole archive.
        {
            auto dupZip = buildCustomZip({
                makeStoreEntry("SLOT01/SAVE.DAT", savePayload),
                makeStoreEntry("SLOT01/SAVE.DAT", savePayload),
            });
            CHECK(!extractZipEntries(dupZip.data(), dupZip.size(), &groups, &err));
            CHECK(groups.empty());
        }

        // 4h. P2-9: EOCD comment containing spoofed PK\x05\x06 signature must still find real EOCD via commentLen check.
        {
            std::string commentWithFakeSig = "hello ";
            commentWithFakeSig.push_back('P');
            commentWithFakeSig.push_back('K');
            commentWithFakeSig.push_back('\x05');
            commentWithFakeSig.push_back('\x06');
            commentWithFakeSig += std::string(24, 'x');
            auto zipWithComment = buildCustomZip({ makeStoreEntry("SLOT02/SAVE.DAT", savePayload) }, commentWithFakeSig, false);
            CHECK(extractZipEntries(zipWithComment.data(), zipWithComment.size(), &groups, &err));
            CHECK(groups.count("SLOT02") == 1 && groups["SLOT02"]["SAVE.DAT"] == savePayload);

            // Corrupt EOCD comment length mismatch must be rejected.
            auto badCommentZip = buildCustomZip({ makeStoreEntry("SLOT02/SAVE.DAT", savePayload) }, "abc", true);
            CHECK(!extractZipEntries(badCommentZip.data(), badCommentZip.size(), &groups, &err));
        }

        // 4i. Path traversal and control-character filenames are ignored/blocked.
        {
            std::string nulName = "SLOT01/SAVE";
            nulName.push_back('\0');
            nulName += ".DAT";
            auto traversalZip = buildCustomZip({
                makeStoreEntry("../evil/SAVE.DAT", savePayload),
                makeStoreEntry(nulName, savePayload),
                makeStoreEntry("SLOT03/SAVE.DAT", savePayload),
            });
            CHECK(extractZipEntries(traversalZip.data(), traversalZip.size(), &groups, &err));
            CHECK(groups.size() == 1 && groups.count("SLOT03") == 1);
        }

        // 4j. B6: SLOTxx/handheld_meta.ini sidecar survives ZIP export/import roundtrip (Store & Deflate).
        {
            const std::string metaIni = "[quest_tracker]\nnext_seq=7\npinned=101,202\n\n[quest_states]\n101=1,0,0\n202=2,0,0\n";
            auto sidecarStoreZip = buildCustomZip({
                makeStoreEntry("SLOT05/SAVE.DAT", savePayload),
                makeStoreEntry("SLOT05/ce.sav", "ce-save-data"),
                makeStoreEntry("SLOT05/handheld_meta.ini", metaIni),
            });
            CHECK(extractZipEntries(sidecarStoreZip.data(), sidecarStoreZip.size(), &groups, &err));
            CHECK(groups.count("SLOT05") == 1);
            CHECK(groups["SLOT05"].count("handheld_meta.ini") == 1);
            CHECK(groups["SLOT05"]["handheld_meta.ini"] == metaIni);

            auto sidecarDeflateZip = buildCustomZip({
                makeDeflateEntry("SLOT06/SAVE.DAT", savePayload),
                makeDeflateEntry("SLOT06/handheld_meta.ini", metaIni),
            });
            CHECK(extractZipEntries(sidecarDeflateZip.data(), sidecarDeflateZip.size(), &groups, &err));
            CHECK(groups.count("SLOT06") == 1);
            CHECK(groups["SLOT06"].count("handheld_meta.ini") == 1);
            CHECK(groups["SLOT06"]["handheld_meta.ini"] == metaIni);
        }
    }

    // 5. P2-9 & P1-4: Strict /download?slot= parsing & autosave/quick slot exclusion on import
    {
        int slot = -99;
        CHECK(parseDownloadSlotParam("all", 1000, &slot) && slot == -1);
        CHECK(parseDownloadSlotParam("0", 1000, &slot) && slot == 0);
        CHECK(parseDownloadSlotParam("999", 1000, &slot) && slot == 999);
        CHECK(!parseDownloadSlotParam("", 1000, &slot));
        CHECK(!parseDownloadSlotParam("abc", 1000, &slot));
        CHECK(!parseDownloadSlotParam("-1", 1000, &slot));
        CHECK(!parseDownloadSlotParam("-2", 1000, &slot));
        CHECK(!parseDownloadSlotParam("1000", 1000, &slot));
        CHECK(!parseDownloadSlotParam("12abc", 1000, &slot));
        CHECK(!parseDownloadSlotParam(" 1", 1000, &slot));
        CHECK(!parseDownloadSlotParam("+1", 1000, &slot));
        CHECK(!parseDownloadSlotParam("99999999999999", 1000, &slot));

        // Autosave ring = last 5 slots (995..999 out of 1000); quick slots = 0..9.
        CHECK(!isAutoSaveSlot(994, 1000));
        CHECK(isAutoSaveSlot(995, 1000));
        CHECK(isAutoSaveSlot(999, 1000));

        auto isQuick = [](int s) { return s >= 0 && s < 10; };
        auto allEmpty = [](int) { return true; };

        // Preferred SLOT996 (0-based 995, autosave ring) must NOT be used; falls back to first free manual slot 10.
        CHECK(selectImportTargetSlot("SLOT996", 1000, allEmpty, isQuick) == 10);
        // Preferred SLOT01 (0-based 0, quick slot) must NOT be used; falls back to 10.
        CHECK(selectImportTargetSlot("SLOT01", 1000, allEmpty, isQuick) == 10);
        // Preferred SLOT15 (0-based 14, empty manual slot) is honored.
        CHECK(selectImportTargetSlot("SLOT15", 1000, allEmpty, isQuick) == 14);
        // Overflowing SLOT number must not trigger UB; falls back to first free manual slot 10.
        CHECK(selectImportTargetSlot("SLOT99999999999999999999", 1000, allEmpty, isQuick) == 10);
        // When all manual slots (10..994) are occupied, return -1 rather than using quick (0..9) or autosave (995..999).
        auto onlyManualFull = [](int s) { return s < 10 || s >= 995; };
        CHECK(selectImportTargetSlot("SLOT996", 1000, onlyManualFull, isQuick) == -1);
        CHECK(selectImportTargetSlot("_ROOT_", 1000, onlyManualFull, isQuick) == -1);
    }

    std::printf("lan_save_transfer_test: ok\n");
    return EXIT_SUCCESS;
}
