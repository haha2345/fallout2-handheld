#include "crash_archive_policy.h"

#include <algorithm>
#include <cstring>

namespace fallout {

namespace {

    constexpr const char* kPrefixes[] = {
        "native_crash_",
        "java_crash_",
        "crash_report_",
    };

    bool endsWith(const std::string& str, const char* suffix)
    {
        size_t slen = std::strlen(suffix);
        return str.size() >= slen && str.compare(str.size() - slen, slen, suffix) == 0;
    }

    int matchArchivePrefix(const std::string& name)
    {
        if (name.size() <= 4 || !endsWith(name, ".log")) {
            return -1;
        }
        if (endsWith(name, "_latest.log") || name == "native_crash_last.log") {
            return -1;
        }
        for (int i = 0; i < static_cast<int>(sizeof(kPrefixes) / sizeof(kPrefixes[0])); i++) {
            size_t plen = std::strlen(kPrefixes[i]);
            if (name.size() > plen + 4 && name.compare(0, plen, kPrefixes[i]) == 0) {
                return i;
            }
        }
        return -1;
    }

} // namespace

std::vector<std::string> selectCrashArchivesToPrune(
    const std::vector<CrashArchiveCandidate>& entries,
    int keepPerPrefix)
{
    size_t keep = keepPerPrefix > 0 ? static_cast<size_t>(keepPerPrefix) : 0;
    constexpr int kBucketCount = static_cast<int>(sizeof(kPrefixes) / sizeof(kPrefixes[0]));
    std::vector<CrashArchiveCandidate> buckets[kBucketCount];

    for (const CrashArchiveCandidate& entry : entries) {
        int bucket = matchArchivePrefix(entry.name);
        if (bucket >= 0) {
            buckets[bucket].push_back(entry);
        }
    }

    std::vector<std::string> toRemove;
    for (int b = 0; b < kBucketCount; b++) {
        auto& list = buckets[b];
        if (list.size() <= keep) {
            continue;
        }
        std::sort(list.begin(), list.end(), [](const CrashArchiveCandidate& a, const CrashArchiveCandidate& rhs) {
            if (a.mtimeSec != rhs.mtimeSec) {
                return a.mtimeSec < rhs.mtimeSec;
            }
            if (a.mtimeNsec != rhs.mtimeNsec) {
                return a.mtimeNsec < rhs.mtimeNsec;
            }
            return a.name < rhs.name;
        });
        size_t removeCount = list.size() - keep;
        for (size_t i = 0; i < removeCount; i++) {
            toRemove.push_back(list[i].name);
        }
    }

    return toRemove;
}

} // namespace fallout
