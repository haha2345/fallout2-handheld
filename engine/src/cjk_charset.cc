#include "cjk_charset.h"

#include <stddef.h>

#include "chs_gbk_table.h"
#include "cjk_big5_table.h"

namespace fallout {

namespace {

    constexpr char32_t kReplacementChar = 0xFFFD;

    bool sameName(const char* left, const char* right)
    {
        if (left == nullptr || right == nullptr) {
            return false;
        }
        while (*left != '\0' && *right != '\0') {
            char a = *left++;
            char b = *right++;
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) {
                return false;
            }
        }
        return *left == '\0' && *right == '\0';
    }

    bool isContinuation(unsigned char ch)
    {
        return (ch & 0xC0) == 0x80;
    }

    // A complete UTF-8 character at [text], or 0 when the bytes are not one.
    // Mixed translations are common: some tools update a few entries as UTF-8
    // while the rest of the Big5 file stays untouched.
    int decodeUtf8(const unsigned char* text, char32_t* codepoint)
    {
        unsigned char first = text[0];
        int length;
        char32_t value;
        if (first >= 0xC2 && first <= 0xDF) {
            length = 2;
            value = first & 0x1F;
        } else if (first >= 0xE0 && first <= 0xEF) {
            length = 3;
            value = first & 0x0F;
        } else if (first >= 0xF0 && first <= 0xF4) {
            length = 4;
            value = first & 0x07;
        } else {
            return 0;
        }

        for (int index = 1; index < length; index++) {
            if (!isContinuation(text[index])) {
                return 0;
            }
            value = (value << 6) | (text[index] & 0x3F);
        }

        if ((length == 3 && value < 0x800)
            || (length == 4 && value < 0x10000)
            || (value >= 0xD800 && value <= 0xDFFF)
            || value > 0x10FFFF) {
            return 0;
        }

        *codepoint = value;
        return length;
    }

    bool isValidUtf8Run(const unsigned char* bytes)
    {
        const unsigned char* cursor = bytes;
        while (*cursor >= 0x80) {
            char32_t cp = 0;
            int length = decodeUtf8(cursor, &cp);
            if (length <= 0) {
                return false;
            }
            cursor += length;
        }
        return true;
    }

    int decodeNext(const char* text, CjkEncoding encoding, char32_t* codepoint)
    {
        if (text == nullptr || *text == '\0') {
            *codepoint = 0;
            return 0;
        }

        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(text);
        unsigned char first = bytes[0];
        if (first < 0x80) {
            *codepoint = first;
            return 1;
        }

        int utf8Length = decodeUtf8(bytes, codepoint);
        if (encoding == CjkEncoding::Utf8 && utf8Length > 0) {
            return utf8Length;
        }
        // Only treat multi-byte UTF-8 (3+ bytes, >= U+0800) as UTF-8 inside a
        // GBK/Big5 stream when the contiguous non-ASCII run is valid UTF-8, so
        // 2-byte GBK pairs like "讯息" or "筛选" are never misread.
        if (utf8Length >= 3 && isValidUtf8Run(bytes)) {
            return utf8Length;
        }

        if (encoding == CjkEncoding::Big5
            && bytes[1] != '\0'
            && first >= kCjkBig5LeadMin
            && first <= kCjkBig5LeadMax) {
            unsigned char second = bytes[1];
            if ((second >= 0x40 && second <= 0x7E) || (second >= 0xA1 && second <= 0xFE)) {
                char32_t value = cjkBig5ToUnicode(first, second);
                *codepoint = value != 0 ? value : kReplacementChar;
                return 2;
            }
        }

        if (encoding == CjkEncoding::Gbk
            && bytes[1] != '\0'
            && first >= kChsGbkLeadMin
            && first <= kChsGbkLeadMax
            && bytes[1] >= kChsGbkTrailMin
            && bytes[1] <= kChsGbkTrailMax
            && bytes[1] != 0x7F) {
            char32_t value = chsGbkToUnicode(first, bytes[1]);
            *codepoint = value != 0 ? value : kReplacementChar;
            return 2;
        }

        *codepoint = kReplacementChar;
        return 1;
    }

    void appendUtf8(std::string* out, char32_t codepoint)
    {
        if (codepoint < 0x80) {
            out->push_back(static_cast<char>(codepoint));
        } else if (codepoint < 0x800) {
            out->push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
            out->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else if (codepoint < 0x10000) {
            out->push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
            out->push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            out->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        } else {
            out->push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
            out->push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
            out->push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            out->push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
    }

} // namespace

CjkEncoding cjkEncodingFromName(const char* name)
{
    if (sameName(name, "big5") || sameName(name, "cp950")) {
        return CjkEncoding::Big5;
    }
    if (sameName(name, "utf-8") || sameName(name, "utf8")) {
        return CjkEncoding::Utf8;
    }
    return CjkEncoding::Gbk;
}

bool cjkIsUtf8String(const char* text)
{
    if (text == nullptr || *text == '\0') {
        return false;
    }

    bool seen3Or4Byte = false;
    const unsigned char* cursor = reinterpret_cast<const unsigned char*>(text);
    while (*cursor != '\0') {
        if (*cursor < 0x80) {
            cursor++;
            continue;
        }
        char32_t codepoint = 0;
        int length = decodeUtf8(cursor, &codepoint);
        if (length <= 0) {
            return false;
        }
        if (length >= 3) {
            seen3Or4Byte = true;
        }
        cursor += length;
    }
    return seen3Or4Byte;
}

int cjkCharLength(const char* text, CjkEncoding encoding)
{
    char32_t codepoint;
    return decodeNext(text, encoding, &codepoint);
}

char32_t cjkDecodeChar(const char* text, CjkEncoding encoding, int* length)
{
    char32_t codepoint = 0;
    int consumed = decodeNext(text, encoding, &codepoint);
    if (length != nullptr) {
        *length = consumed;
    }
    return codepoint;
}

std::u32string cjkDecodeString(const char* text, CjkEncoding encoding)
{
    std::u32string result;
    if (text == nullptr) {
        return result;
    }

    CjkEncoding effectiveEncoding = (encoding != CjkEncoding::Utf8 && cjkIsUtf8String(text))
        ? CjkEncoding::Utf8
        : encoding;

    const char* cursor = text;
    while (*cursor != '\0') {
        char32_t codepoint = 0;
        int consumed = decodeNext(cursor, effectiveEncoding, &codepoint);
        if (consumed <= 0) {
            break;
        }
        result.push_back(codepoint);
        cursor += consumed;
    }
    return result;
}

std::string cjkEncodeString(const std::u32string& text, CjkEncoding encoding)
{
    std::string result;
    for (char32_t codepoint : text) {
        if (codepoint < 0x80) {
            result.push_back(static_cast<char>(codepoint));
            continue;
        }

        if (encoding == CjkEncoding::Utf8) {
            appendUtf8(&result, codepoint);
            continue;
        }

        uint16_t encoded = encoding == CjkEncoding::Big5
            ? cjkUnicodeToBig5(codepoint)
            : chsUnicodeToGbk(codepoint);
        if (encoded != 0) {
            result.push_back(static_cast<char>(encoded >> 8));
            result.push_back(static_cast<char>(encoded & 0xFF));
        }
    }
    return result;
}

} // namespace fallout
