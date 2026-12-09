#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fallout {

struct CrashArchiveCandidate {
    std::string name;
    int64_t mtimeSec = 0;
    int64_t mtimeNsec = 0;
};

// Selects excess archived crash log filenames to delete so that each prefix
// ("native_crash_", "java_crash_", "crash_report_") retains at most
// `keepPerPrefix` newest `.log` files ordered by (mtimeSec, mtimeNsec, name).
// Active/pending markers ("*_latest.log", "native_crash_last.log") and
// unrelated files are never selected.
std::vector<std::string> selectCrashArchivesToPrune(
    const std::vector<CrashArchiveCandidate>& entries,
    int keepPerPrefix);

} // namespace fallout
