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

    fprintf(stderr, "game_language_test: ok\n");
    return 0;
}
