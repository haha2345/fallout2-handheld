#ifndef FALLOUT_LAN_SAVE_TRANSFER_H_
#define FALLOUT_LAN_SAVE_TRANSFER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace fallout {

// Runs the modal LAN QR-Code Wireless Save Transfer screen.
// Starts a temporary non-blocking local HTTP server protected by a one-time
// 6-digit PIN while open, and tears down all sockets immediately upon close.
void muiLanSaveTransferRun();

// Pure protocol, ZIP validation, auth throttling, and slot selection helpers
// exposed for standalone unit testing without SDL/engine dependencies.
namespace lanTransferDetail {

    constexpr std::size_t kMaxUploadBytes = 64u * 1024u * 1024u;
    constexpr std::size_t kMaxArchiveExportBytes = 192u * 1024u * 1024u;
    constexpr std::size_t kMaxSingleEntryUnpackedBytes = 32u * 1024u * 1024u;
    constexpr std::size_t kMaxHeaderBytes = 16u * 1024u;
    constexpr std::size_t kLargePayloadThresholdBytes = 256u * 1024u;
    constexpr std::uint32_t kClientTimeoutMs = 15000u;
    constexpr int kAutosaveRingSlotCount = 5;

    enum class HttpHeaderStatus {
        Ok = 0,
        BadRequest,
        HeaderTooLarge,
        PayloadTooLarge,
        ChunkedNotSupported,
    };

    struct ParsedHttpHeaders {
        std::string method;
        std::string target;
        std::string path;
        std::string query;
        std::string host;
        std::string origin;
        bool hasOrigin = false;
        bool hasContentLength = false;
        std::size_t contentLength = 0;
    };

    // Incrementally scans [buf] starting from [*scanOffset] for "\r\n\r\n".
    // Returns HttpHeaderStatus::HeaderTooLarge if the header exceeds [maxHeaderBytes].
    // Sets [*outHeaderEnd] to the index of "\r\n\r\n" when found, or npos while incomplete.
    HttpHeaderStatus findHeaderEndIncremental(
        const std::string& buf,
        std::size_t* scanOffset,
        std::size_t maxHeaderBytes,
        std::size_t* outHeaderEnd);

    // Strictly parses the HTTP request line and headers in [headerBlock] (excluding "\r\n\r\n").
    HttpHeaderStatus parseHttpHeaders(
        const std::string& headerBlock,
        std::size_t maxBodyBytes,
        ParsedHttpHeaders* out);

    // Overflow-safe body completion check (requires bufSize >= headerEnd + 4).
    bool isHttpBodyComplete(std::size_t bufSize, std::size_t headerEnd, std::size_t contentLength);

    // Wrap-safe idle/I/O timeout check using unsigned 32-bit tick difference.
    bool isConnTimedOut(std::uint32_t lastActiveMs, std::uint32_t nowMs, std::uint32_t timeoutMs = kClientTimeoutMs);

    // Strict base-10 non-negative integer parser (rejects whitespace, signs, junk, overflow).
    bool parseStrictUnsignedInt(const std::string& text, int maxValue, int* outValue);

    // Validates `/download?slot=...`. Sets [*outSlot] to -1 for "all" or [0, totalSlots - 1].
    bool parseDownloadSlotParam(const std::string& slotParam, int totalSlots, int* outSlot);

    // Constant-time string comparison for PIN checks.
    bool constantTimeEqual(const std::string& a, const std::string& b);

    // Generates a 6-digit PIN ("100000".."999999") using OS CSPRNG (with random_device fallback).
    std::string generateSecurePin6();

    // Validates same-origin policy for POST /upload:
    // If [hasOrigin] is false (non-browser client), returns true.
    // If [hasOrigin] is true, [origin] must be http(s)://authority matching [host] (case-insensitive).
    bool isSameOriginUpload(bool hasOrigin, const std::string& origin, const std::string& host);

    // Authentication brute-force limiter with exponential backoff lockouts.
    struct PinAuthLimiter {
        static constexpr int kMaxFailuresBeforeLock = 5;
        static constexpr std::uint32_t kBaseLockMs = 30000u;
        static constexpr std::uint32_t kMaxLockMs = 300000u;

        int consecutiveFailures = 0;
        int backoffLevel = 0;
        bool locked = false;
        std::uint32_t lockStartMs = 0;
        std::uint32_t lockDurationMs = 0;

        bool isLocked(std::uint32_t nowMs, std::uint32_t* outRemainingMs = nullptr);
        void recordFailure(std::uint32_t nowMs);
        void recordSuccess();
    };

    // Autosave ring slot range check (last 5 slots when totalSlots > 5).
    bool isAutoSaveSlot(int slot, int totalSlots);

    // Selects a safe free manual slot for [groupKey] ("SLOTxx" or "_ROOT_"), never choosing
    // occupied, quick-save, or autosave-ring slots. Returns -1 if no free manual slot remains.
    int selectImportTargetSlot(
        const std::string& groupKey,
        int totalSlots,
        const std::function<bool(int)>& isSlotEmpty,
        const std::function<bool(int)>& isQuickSlot);

    // Extracts and validates ZIP entries from [bytes, bytes + len) into logical slot groups.
    // Rejects 32/64-bit bounds overflow, bad EOCD comment length, truncated/short deflate streams,
    // CRC32 mismatch, path traversal, and case-conflicting duplicate paths within the same slot.
    using SlotFileGroups = std::map<std::string, std::map<std::string, std::string>>;
    bool extractZipEntries(
        const std::uint8_t* bytes,
        std::size_t len,
        SlotFileGroups* outGroups,
        std::string* outErr);

} // namespace lanTransferDetail

} // namespace fallout

#endif /* FALLOUT_LAN_SAVE_TRANSFER_H_ */
