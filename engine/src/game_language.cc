#include "game_language.h"

#include <stdlib.h>
#include <string.h>

namespace fallout {

namespace {

    bool isAsciiSpace(char ch)
    {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    }

    bool hasNonWhitespace(const char* value)
    {
        if (value == nullptr) {
            return false;
        }
        while (*value != '\0') {
            if (!isAsciiSpace(*value)) {
                return true;
            }
            value++;
        }
        return false;
    }

    // Normalizes a language/locale tag for alias comparison:
    // trims surrounding ASCII whitespace, strips encoding/modifier suffixes
    // ('.' / '@'), converts '_' to '-', and lowercases ASCII letters.
    bool normalizeLanguageTag(const char* value, char* out, size_t outSize)
    {
        if (value == nullptr || out == nullptr || outSize == 0) {
            return false;
        }
        while (*value != '\0' && isAsciiSpace(*value)) {
            value++;
        }
        const char* end = value;
        while (*end != '\0' && *end != '.' && *end != '@') {
            end++;
        }
        while (end > value && isAsciiSpace(*(end - 1))) {
            end--;
        }
        size_t len = static_cast<size_t>(end - value);
        if (len == 0 || len >= outSize) {
            return false;
        }
        for (size_t i = 0; i < len; i++) {
            char ch = value[i];
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            } else if (ch == '_') {
                ch = '-';
            }
            out[i] = ch;
        }
        out[len] = '\0';
        return true;
    }

    bool oneOfNormalized(const char* normalized, const char* const* names, size_t count)
    {
        for (size_t index = 0; index < count; index++) {
            if (strcmp(normalized, names[index]) == 0) {
                return true;
            }
        }
        return false;
    }

    bool startsWith(const char* value, const char* prefix)
    {
        size_t prefixLen = strlen(prefix);
        return strncmp(value, prefix, prefixLen) == 0;
    }

    const char* systemLocaleHint()
    {
        static const char* const vars[] = { "LC_ALL", "LC_MESSAGES", "LANG" };
        for (size_t i = 0; i < sizeof(vars) / sizeof(vars[0]); i++) {
            const char* value = getenv(vars[i]);
            if (hasNonWhitespace(value)) {
                return value;
            }
        }
        return nullptr;
    }

} // namespace

bool gameLanguageIsChinese(const char* language)
{
    char normalized[64];
    if (!normalizeLanguageTag(language, normalized, sizeof(normalized))) {
        return false;
    }
    static const char* const names[] = {
        "chinese",
        "chs",
        "simplified",
        "simplified-chinese",
        "zh",
        "zh-cn",
        "zh-sg",
        "zh-chs",
        "zh-hans",
    };
    return oneOfNormalized(normalized, names, sizeof(names) / sizeof(names[0]))
        || startsWith(normalized, "zh-hans-");
}

bool gameLanguageIsTraditionalChinese(const char* language)
{
    char normalized[64];
    if (!normalizeLanguageTag(language, normalized, sizeof(normalized))) {
        return false;
    }
    static const char* const names[] = {
        "cht",
        "traditional",
        "traditional-chinese",
        "zh-tw",
        "zh-hk",
        "zh-mo",
        "zh-cht",
        "zh-hant",
    };
    return oneOfNormalized(normalized, names, sizeof(names) / sizeof(names[0]))
        || startsWith(normalized, "zh-hant-");
}

const char* gameLanguage(const char* configured,
    bool hasConfiguredText,
    const char* simplifiedText,
    const char* traditionalText)
{
    if (gameLanguageIsChinese(configured)) {
        if (hasConfiguredText) {
            return configured;
        }
        if (simplifiedText == nullptr) {
            return traditionalText != nullptr ? traditionalText : configured;
        }
        return simplifiedText;
    }
    if (gameLanguageIsTraditionalChinese(configured)) {
        if (hasConfiguredText) {
            return configured;
        }
        if (traditionalText == nullptr) {
            return simplifiedText != nullptr ? simplifiedText : configured;
        }
        return traditionalText;
    }
    if (hasNonWhitespace(configured)) {
        return configured;
    }
    if (traditionalText != nullptr && simplifiedText == nullptr) {
        return traditionalText;
    }
    if (simplifiedText != nullptr && traditionalText == nullptr) {
        return simplifiedText;
    }
    if (simplifiedText != nullptr && traditionalText != nullptr) {
        const char* hint = systemLocaleHint();
        if (gameLanguageIsTraditionalChinese(hint)) {
            return traditionalText;
        }
        if (gameLanguageIsChinese(hint)) {
            return simplifiedText;
        }
        return simplifiedText;
    }
    return "english";
}

} // namespace fallout
