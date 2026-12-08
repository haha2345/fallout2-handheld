#include "exploration_ux_policy.h"

#include <stdio.h>
#include <stdlib.h>

namespace {

using namespace fallout;

#define CHECK(expr)                                                                         \
    do {                                                                                    \
        if (!(expr)) {                                                                      \
            fprintf(stderr, "exploration_ux_policy_test:%d: FAILED: %s\n", __LINE__, #expr); \
            return EXIT_FAILURE;                                                            \
        }                                                                                   \
    } while (0)

} // namespace

int main()
{
    // Windows-style config path preserves directory prefix.
    CHECK(explorationUxResolvePinsPath("D:\\Games\\Fallout2\\fallout2.cfg", "/data/user/0/app/files")
        == "D:\\Games\\Fallout2\\handheld_pins.ini");

    // POSIX-style config path preserves directory prefix.
    CHECK(explorationUxResolvePinsPath("/storage/emulated/0/Fallout2/fallout2.cfg", "/data/user/0/app/files")
        == "/storage/emulated/0/Fallout2/handheld_pins.ini");

    // Bare config filename falls back to Android internal storage directory.
    CHECK(explorationUxResolvePinsPath("fallout2.cfg", "/data/user/0/app/files")
        == "/data/user/0/app/files/handheld_pins.ini");
    CHECK(explorationUxResolvePinsPath("fallout2.cfg", "/data/user/0/app/files/")
        == "/data/user/0/app/files/handheld_pins.ini");

    // Missing both falls back to relative name.
    CHECK(explorationUxResolvePinsPath(nullptr, nullptr) == "handheld_pins.ini");
    CHECK(explorationUxResolvePinsPath("", "") == "handheld_pins.ini");

    printf("exploration_ux_policy_test: ok\n");
    return EXIT_SUCCESS;
}
