// Chinese packs disagree about [system] language and their TEXT folder name:
// chinese/CHS and cht/CHT both occur. The engine keeps the configured
// language when possible and maps the pair only when the named folder is not
// the one in the game data.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_language.h"

#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition); \
            exit(EXIT_FAILURE);                                            \
        }                                                                  \
    } while (false)

int main()
{
    CHECK(!fallout::gameLanguageIsChinese("english"));
    CHECK(!fallout::gameLanguageIsTraditionalChinese("chs"));
    CHECK(fallout::gameLanguageIsChinese("chinese"));
    CHECK(fallout::gameLanguageIsChinese("zh-CN"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("traditional-chinese"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("zh-Hant"));

    CHECK(strcmp(fallout::gameLanguage("chinese", true, "chinese", nullptr), "chinese") == 0);
    CHECK(strcmp(fallout::gameLanguage("chs", true, "chs", nullptr), "chs") == 0);
    CHECK(strcmp(fallout::gameLanguage("chs", false, "chinese", nullptr), "chinese") == 0);
    CHECK(strcmp(fallout::gameLanguage("traditional-chinese", true, nullptr, "traditional-chinese"), "traditional-chinese") == 0);
    CHECK(strcmp(fallout::gameLanguage("cht", true, nullptr, "cht"), "cht") == 0);
    CHECK(strcmp(fallout::gameLanguage("cht", false, "chs", nullptr), "chs") == 0);
    CHECK(strcmp(fallout::gameLanguage("english", true, "chs", nullptr), "english") == 0);
    CHECK(strcmp(fallout::gameLanguage("english", false, "chs", nullptr), "english") == 0);
    CHECK(strcmp(fallout::gameLanguage("french", false, "chs", nullptr), "french") == 0);
    CHECK(strcmp(fallout::gameLanguage("", false, "chinese", nullptr), "chinese") == 0);

    // Underscore POSIX/Android locales, script-region subtags, whitespace & encoding suffixes.
    CHECK(fallout::gameLanguageIsChinese("zh_CN"));
    CHECK(fallout::gameLanguageIsChinese("zh_SG"));
    CHECK(fallout::gameLanguageIsChinese("zh_Hans"));
    CHECK(fallout::gameLanguageIsChinese("zh_Hans_CN"));
    CHECK(fallout::gameLanguageIsChinese("  zh_CN.UTF-8  "));
    CHECK(fallout::gameLanguageIsChinese("simplified_chinese"));
    CHECK(!fallout::gameLanguageIsChinese("zh_TW"));
    CHECK(!fallout::gameLanguageIsChinese("zh_Hant_TW"));

    CHECK(fallout::gameLanguageIsTraditionalChinese("zh_TW"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("zh_HK"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("zh_MO"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("zh_Hant"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("zh_Hant_TW"));
    CHECK(fallout::gameLanguageIsTraditionalChinese("  zh_TW.UTF-8  "));
    CHECK(fallout::gameLanguageIsTraditionalChinese("traditional_chinese"));
    CHECK(!fallout::gameLanguageIsTraditionalChinese("zh_CN"));
    CHECK(!fallout::gameLanguageIsTraditionalChinese("zh_Hans_CN"));

    CHECK(strcmp(fallout::gameLanguage("zh_CN", false, "chs", "cht"), "chs") == 0);
    CHECK(strcmp(fallout::gameLanguage("zh_TW.UTF-8", false, "chs", "cht"), "cht") == 0);
    CHECK(strcmp(fallout::gameLanguage("zh_Hans_CN", false, "chinese", "cht"), "chinese") == 0);
    CHECK(strcmp(fallout::gameLanguage("zh_Hant_HK", false, "chinese", "cht"), "cht") == 0);

    // When configured is empty/blank and both Chinese TEXT dirs exist, never force "english".
    {
        const char* bothEmpty = fallout::gameLanguage("", false, "chinese", "cht");
        CHECK(strcmp(bothEmpty, "english") != 0);
        CHECK(strcmp(bothEmpty, "chinese") == 0 || strcmp(bothEmpty, "cht") == 0);

        const char* bothNull = fallout::gameLanguage(nullptr, false, "chs", "cht");
        CHECK(strcmp(bothNull, "english") != 0);
        CHECK(strcmp(bothNull, "chs") == 0 || strcmp(bothNull, "cht") == 0);

        const char* bothBlank = fallout::gameLanguage("   \t", false, "chs", "cht");
        CHECK(strcmp(bothBlank, "english") != 0);
        CHECK(strcmp(bothBlank, "chs") == 0 || strcmp(bothBlank, "cht") == 0);
    }

#ifndef _WIN32
    // Verify system locale hint selection when both Chinese dirs exist.
    unsetenv("LC_ALL");
    unsetenv("LC_MESSAGES");
    unsetenv("LANG");
    CHECK(strcmp(fallout::gameLanguage("", false, "chinese", "cht"), "chinese") == 0);

    setenv("LANG", "zh_TW.UTF-8", 1);
    CHECK(strcmp(fallout::gameLanguage("", false, "chinese", "cht"), "cht") == 0);

    setenv("LC_ALL", "zh_CN.UTF-8", 1);
    CHECK(strcmp(fallout::gameLanguage("", false, "chinese", "cht"), "chinese") == 0);

    setenv("LC_ALL", "en_US.UTF-8", 1);
    CHECK(strcmp(fallout::gameLanguage("", false, "chinese", "cht"), "chinese") == 0);

    unsetenv("LC_ALL");
    unsetenv("LC_MESSAGES");
    unsetenv("LANG");
#endif

    // Only when no Chinese TEXT dir exists at all does empty config fall back to "english".
    CHECK(strcmp(fallout::gameLanguage("", false, nullptr, nullptr), "english") == 0);
    CHECK(strcmp(fallout::gameLanguage(nullptr, false, nullptr, nullptr), "english") == 0);

    fprintf(stderr, "game_language_test: ok\n");
    return 0;
}
