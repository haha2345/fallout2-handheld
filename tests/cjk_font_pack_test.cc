// A broken external Chinese font.ini must not prevent the bundled CJK font
// from being tried. This is the fallback used by the mobile APK.

#include <stdio.h>
#include <stdlib.h>

#include "cjk_font_pack.h"

#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition); \
            exit(EXIT_FAILURE);                                            \
        }                                                                  \
    } while (false)

int main()
{
    const fallout::CjkFontPack packs[] = {
        { "fonts/chs/font.ini", "fonts/chs/", false },
        { "fonts/font.ini", "fonts/", false },
        { "fonts/cjk/font.ini", "fonts/cjk/", true },
    };

    int attempts = 0;
    int selected = fallout::cjkFontPackLoadFirst(packs, sizeof(packs) / sizeof(packs[0]), [&](const fallout::CjkFontPack& pack) {
        attempts++;
        return pack.builtIn;
    });

    CHECK(selected == 2);
    CHECK(attempts == 3);
    CHECK(packs[selected].builtIn);

    fprintf(stderr, "cjk_font_pack_test: ok\n");
    return 0;
}
