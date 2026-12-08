#include "crash_archive_policy.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

namespace {

using namespace fallout;

#define CHECK(expr)                                                                            \
    do {                                                                                       \
        if (!(expr)) {                                                                         \
            fprintf(stderr, "crash_archive_policy_test:%d: FAILED: %s\n", __LINE__, #expr);    \
            return EXIT_FAILURE;                                                               \
        }                                                                                      \
    } while (0)

bool contains(const std::vector<std::string>& items, const std::string& target)
{
    return std::find(items.begin(), items.end(), target) != items.end();
}

} // namespace

int main()
{
    // Regression: 10 existing native_crash_* files must NOT cause a newer
    // crash_report_* or java_crash_* file to be deleted (alphabetical 'c' < 'j' < 'n' bug).
    std::vector<CrashArchiveCandidate> mixed;
    for (int i = 0; i < 10; i++) {
        mixed.push_back({ "native_crash_170000000" + std::to_string(i) + ".log", 1000 + i, 0 });
    }
    mixed.push_back({ "crash_report_20261208-030000.log", 2000, 0 });
    mixed.push_back({ "java_crash_20261208-030100.log", 2001, 0 });
    mixed.push_back({ "native_crash_last.log", 500, 0 });
    mixed.push_back({ "crash_latest.log", 500, 0 });
    mixed.push_back({ "session_latest.log", 500, 0 });

    std::vector<std::string> prunedMixed = selectCrashArchivesToPrune(mixed, 10);
    CHECK(prunedMixed.empty());

    // When native_crash_* exceeds 10, the oldest mtime entries are pruned first.
    mixed.push_back({ "native_crash_1700000099.log", 3000, 0 });
    mixed.push_back({ "native_crash_1700000100.log", 3001, 0 });
    std::vector<std::string> prunedOverflow = selectCrashArchivesToPrune(mixed, 10);
    CHECK(prunedOverflow.size() == 2);
    CHECK(contains(prunedOverflow, "native_crash_1700000000.log"));
    CHECK(contains(prunedOverflow, "native_crash_1700000001.log"));
    CHECK(!contains(prunedOverflow, "crash_report_20261208-030000.log"));
    CHECK(!contains(prunedOverflow, "native_crash_last.log"));

    // Out-of-order filenames still prune strictly by mtime ascending.
    std::vector<CrashArchiveCandidate> byMtime = {
        { "crash_report_z.log", 100, 10 },
        { "crash_report_a.log", 200, 0 },
        { "crash_report_m.log", 100, 5 },
    };
    std::vector<std::string> prunedMtime = selectCrashArchivesToPrune(byMtime, 1);
    CHECK(prunedMtime.size() == 2);
    CHECK(prunedMtime[0] == "crash_report_m.log");
    CHECK(prunedMtime[1] == "crash_report_z.log");

    printf("crash_archive_policy_test: ok\n");
    return EXIT_SUCCESS;
}
