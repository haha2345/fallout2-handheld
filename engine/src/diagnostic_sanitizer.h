#ifndef FALLOUT_DIAGNOSTIC_SANITIZER_H_
#define FALLOUT_DIAGNOSTIC_SANITIZER_H_

#include <cstddef>
#include <cstdint>
#include <string>

namespace fallout {

// Checks whether a UTF-8 sequence starting at raw[pos] is valid and returns its
// byte length (1..4), or 0 if invalid/truncated.
inline size_t diagnosticUtf8SeqLen(const unsigned char* raw, size_t len, size_t pos)
{
    if (pos >= len) {
        return 0;
    }
    unsigned char b0 = raw[pos];
    if (b0 < 0x80u) {
        return 1;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (pos + 1 < len && (raw[pos + 1] & 0xC0u) == 0x80u) {
            return 2;
        }
        return 0;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (pos + 2 < len) {
            unsigned char b1 = raw[pos + 1];
            unsigned char b2 = raw[pos + 2];
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u
                && !(b0 == 0xE0u && b1 < 0xA0u)
                && !(b0 == 0xEDu && b1 >= 0xA0u)) {
                return 3;
            }
        }
        return 0;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (pos + 3 < len) {
            unsigned char b1 = raw[pos + 1];
            unsigned char b2 = raw[pos + 2];
            unsigned char b3 = raw[pos + 3];
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u
                && !(b0 == 0xF0u && b1 < 0x90u)
                && !(b0 == 0xF4u && b1 > 0x8Fu)) {
                return 4;
            }
        }
        return 0;
    }
    return 0;
}

// Sanitizes a single diagnostic line while preserving hexadecimal opcodes and
// memory addresses (e.g. 0x8202, 0x78ae35f53c, so+0x1a2b3c) intact. Replaces
// control bytes with a single space, replaces invalid UTF-8 bytes with '?',
// trims trailing whitespace, and truncates strictly on UTF-8 codepoint boundaries.
inline std::string cleanDiagnosticLine(const std::string& value, size_t maxLen = 320)
{
    std::string out;
    if (maxLen == 0) {
        return out;
    }
    out.reserve(value.size() < maxLen ? value.size() : maxLen);
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(value.data());
    const size_t len = value.size();
    size_t i = 0;

    while (i < len && out.size() < maxLen) {
        unsigned char b = bytes[i];
        if (b < 0x20u || b == 0x7Fu) {
            if (!out.empty() && out.back() != ' ') {
                out.push_back(' ');
            }
            i++;
            continue;
        }
        if (b < 0x80u) {
            out.push_back(static_cast<char>(b));
            i++;
            continue;
        }
        size_t seq = diagnosticUtf8SeqLen(bytes, len, i);
        if (seq == 0) {
            out.push_back('?');
            i++;
            continue;
        }
        if (out.size() + seq > maxLen) {
            break;
        }
        out.append(value.data() + i, seq);
        i += seq;
    }

    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

// Sanitizes a multi-line UTF-8 log tail read from disk. If skippedHead is true,
// leading UTF-8 continuation bytes (0x80..0xBF) are dropped so mid-character
// seeks never produce garbage. Strips '\r', keeps '\n' and '\t', preserves all
// hex values, and replaces malformed UTF-8 bytes with '?'.
inline std::string sanitizeUtf8LogTail(const char* raw, size_t len, bool skippedHead)
{
    std::string out;
    if (raw == nullptr || len == 0) {
        return out;
    }
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(raw);
    size_t i = 0;
    if (skippedHead) {
        while (i < len && (bytes[i] & 0xC0u) == 0x80u) {
            i++;
        }
    }
    out.reserve(len - i);
    while (i < len) {
        unsigned char b = bytes[i];
        if (b == '\r') {
            i++;
            continue;
        }
        if (b == '\n' || b == '\t' || (b >= 0x20u && b < 0x7Fu)) {
            out.push_back(static_cast<char>(b));
            i++;
            continue;
        }
        if (b < 0x20u || b == 0x7Fu) {
            out.push_back(' ');
            i++;
            continue;
        }
        size_t seq = diagnosticUtf8SeqLen(bytes, len, i);
        if (seq == 0) {
            out.push_back('?');
            i++;
            continue;
        }
        out.append(raw + i, seq);
        i += seq;
    }
    return out;
}

} // namespace fallout

#endif /* FALLOUT_DIAGNOSTIC_SANITIZER_H_ */
