#include "exploration_ux_policy.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fallout {

std::string explorationUxResolvePinsPath(const char* gameConfigPath, const char* internalStorageDir)
{
    constexpr const char* kPinsFileName = "handheld_pins.ini";

    if (gameConfigPath != nullptr && gameConfigPath[0] != '\0') {
        const char* lastSlash = std::strrchr(gameConfigPath, '/');
        const char* lastBackslash = std::strrchr(gameConfigPath, '\\');
        const char* sep = lastSlash;
        if (lastBackslash != nullptr && (sep == nullptr || lastBackslash > sep)) {
            sep = lastBackslash;
        }
        if (sep != nullptr && sep > gameConfigPath) {
            return std::string(gameConfigPath, static_cast<size_t>(sep - gameConfigPath + 1)) + kPinsFileName;
        }
    }

    if (internalStorageDir != nullptr && internalStorageDir[0] != '\0') {
        std::string dir(internalStorageDir);
        char back = dir.back();
        if (back != '/' && back != '\\') {
            dir.push_back('/');
        }
        return dir + kPinsFileName;
    }

    return std::string(kPinsFileName);
}

TapRejectReason explorationUxEvaluateItemTap(
    bool isContainer,
    bool canPickUp,
    bool isLocked,
    bool hasScript,
    bool isCarTrunk,
    bool hasVisibleLoot,
    bool hasNearbyAreaLoot)
{
    if (!isContainer) {
        return canPickUp ? TapRejectReason::None : TapRejectReason::CannotPickUp;
    }
    if (!isLocked && !hasScript && !isCarTrunk && !hasVisibleLoot && !hasNearbyAreaLoot) {
        return TapRejectReason::EmptyContainer;
    }
    return TapRejectReason::None;
}

TapRejectReason explorationUxEvaluateCorpseTap(
    bool hasNoStealFlag,
    bool isDead,
    bool hasVisibleLoot,
    bool hasNearbyAreaLoot)
{
    if (hasNoStealFlag) {
        return TapRejectReason::NoLoot;
    }
    if (isDead && !hasVisibleLoot && !hasNearbyAreaLoot) {
        return TapRejectReason::EmptyCorpse;
    }
    return TapRejectReason::None;
}

std::vector<int> handheldParsePidCsv(const std::string& csv)
{
    std::vector<int> out;
    size_t pos = 0;
    while (pos < csv.size()) {
        size_t comma = csv.find(',', pos);
        std::string tok = comma == std::string::npos ? csv.substr(pos) : csv.substr(pos, comma - pos);
        char* endPtr = nullptr;
        long val = std::strtol(tok.c_str(), &endPtr, 10);
        if (endPtr != tok.c_str() && val > 0 && val <= 0xFFFFFF) {
            int pid = static_cast<int>(val);
            if (std::find(out.begin(), out.end(), pid) == out.end()) {
                out.push_back(pid);
            }
        }
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string handheldSerializePidCsv(const std::vector<int>& pids)
{
    std::vector<int> clean;
    clean.reserve(pids.size());
    for (int pid : pids) {
        if (pid > 0 && pid <= 0xFFFFFF && std::find(clean.begin(), clean.end(), pid) == clean.end()) {
            clean.push_back(pid);
        }
    }
    std::sort(clean.begin(), clean.end());
    std::string out;
    for (size_t i = 0; i < clean.size(); i++) {
        if (i > 0) {
            out.push_back(',');
        }
        out += std::to_string(clean[i]);
    }
    return out;
}

bool handheldCsvContainsPid(const std::string& csv, int pid)
{
    if (pid <= 0) {
        return false;
    }
    std::vector<int> parsed = handheldParsePidCsv(csv);
    return std::binary_search(parsed.begin(), parsed.end(), pid);
}

bool handheldToggleItemLockLists(int pid, std::string* lockedCsv, std::string* junkCsv)
{
    if (pid <= 0 || lockedCsv == nullptr) {
        return false;
    }
    std::vector<int> locked = handheldParsePidCsv(*lockedCsv);
    auto it = std::find(locked.begin(), locked.end(), pid);
    bool nowLocked = false;
    if (it != locked.end()) {
        locked.erase(it);
        nowLocked = false;
    } else {
        locked.push_back(pid);
        nowLocked = true;
        if (junkCsv != nullptr) {
            std::vector<int> junk = handheldParsePidCsv(*junkCsv);
            auto jit = std::find(junk.begin(), junk.end(), pid);
            if (jit != junk.end()) {
                junk.erase(jit);
                *junkCsv = handheldSerializePidCsv(junk);
            }
        }
    }
    *lockedCsv = handheldSerializePidCsv(locked);
    return nowLocked;
}

JunkToggleResult handheldToggleItemJunkLists(int pid, int bottleCapsPid, std::string* lockedCsv, std::string* junkCsv)
{
    if (pid <= 0 || pid == bottleCapsPid || junkCsv == nullptr) {
        return JunkToggleResult::RejectedMoney;
    }
    std::vector<int> junk = handheldParsePidCsv(*junkCsv);
    auto it = std::find(junk.begin(), junk.end(), pid);
    bool nowJunk = false;
    if (it != junk.end()) {
        junk.erase(it);
        nowJunk = false;
    } else {
        junk.push_back(pid);
        nowJunk = true;
        if (lockedCsv != nullptr) {
            std::vector<int> locked = handheldParsePidCsv(*lockedCsv);
            auto lit = std::find(locked.begin(), locked.end(), pid);
            if (lit != locked.end()) {
                locked.erase(lit);
                *lockedCsv = handheldSerializePidCsv(locked);
            }
        }
    }
    *junkCsv = handheldSerializePidCsv(junk);
    return nowJunk ? JunkToggleResult::Marked : JunkToggleResult::Unmarked;
}

int handheldAllowedLockedSaleCount(bool isLockedPid, int totalCarried, int equippedCount)
{
    int carried = std::max(0, totalCarried);
    if (!isLockedPid) {
        return carried;
    }
    int protectedCount = std::max(1, equippedCount);
    return std::max(0, carried - protectedCount);
}

void handheldParseLoadoutPresets(const std::string& raw, HandheldLoadoutSlot outSlots[3])
{
    for (int i = 0; i < 3; i++) {
        outSlots[i] = HandheldLoadoutSlot {};
    }
    size_t pos = 0;
    int slotIdx = 0;
    while (pos < raw.size() && slotIdx < 3) {
        // Accept both '|' (canonical, INI-safe) and legacy ';' slot separators.
        size_t sep = raw.find_first_of("|;", pos);
        std::string chunk = sep == std::string::npos ? raw.substr(pos) : raw.substr(pos, sep - pos);
        int a = 0;
        int l = 0;
        int r = 0;
        if (std::sscanf(chunk.c_str(), "%d,%d,%d", &a, &l, &r) >= 1) {
            outSlots[slotIdx].armorPid = a > 0 ? (a & 0xFFFFFF) : 0;
            outSlots[slotIdx].leftPid = l > 0 ? (l & 0xFFFFFF) : 0;
            outSlots[slotIdx].rightPid = r > 0 ? (r & 0xFFFFFF) : 0;
        }
        ++slotIdx;
        if (sep == std::string::npos) {
            break;
        }
        pos = sep + 1;
    }
}

std::string handheldSerializeLoadoutPresets(const HandheldLoadoutSlot slots[3])
{
    char buf[192];
    std::snprintf(buf, sizeof(buf), "%d,%d,%d|%d,%d,%d|%d,%d,%d",
        std::max(0, slots[0].armorPid), std::max(0, slots[0].leftPid), std::max(0, slots[0].rightPid),
        std::max(0, slots[1].armorPid), std::max(0, slots[1].leftPid), std::max(0, slots[1].rightPid),
        std::max(0, slots[2].armorPid), std::max(0, slots[2].leftPid), std::max(0, slots[2].rightPid));
    return std::string(buf);
}

namespace {

    struct QrVersionSpec {
        int version;
        int size;
        int dataCodewords;
        int eccCodewords;
        int alignCenter;
    };

    constexpr QrVersionSpec kQrSpecs[5] = {
        { 1, 21, 19, 7, -1 },
        { 2, 25, 34, 10, 18 },
        { 3, 29, 55, 15, 22 },
        { 4, 33, 80, 20, 26 },
        { 5, 37, 108, 26, 30 },
    };

    std::uint8_t qrGfMul(std::uint8_t x, std::uint8_t y)
    {
        std::uint8_t z = 0;
        for (int i = 7; i >= 0; i--) {
            z = static_cast<std::uint8_t>((z << 1) ^ ((z >> 7) * 0x1D));
            z ^= static_cast<std::uint8_t>(((y >> i) & 1) * x);
        }
        return z;
    }

    void qrReedSolomonRemainder(const std::vector<std::uint8_t>& data, int eccLen, std::vector<std::uint8_t>* outEcc)
    {
        std::vector<std::uint8_t> gen(static_cast<size_t>(eccLen), 0);
        gen[static_cast<size_t>(eccLen - 1)] = 1;
        std::uint8_t root = 1;
        for (int i = 0; i < eccLen; i++) {
            for (int j = 0; j < eccLen; j++) {
                gen[static_cast<size_t>(j)] = qrGfMul(gen[static_cast<size_t>(j)], root);
                if (j + 1 < eccLen) {
                    gen[static_cast<size_t>(j)] ^= gen[static_cast<size_t>(j + 1)];
                }
            }
            root = qrGfMul(root, 0x02);
        }

        outEcc->assign(static_cast<size_t>(eccLen), 0);
        for (std::uint8_t b : data) {
            std::uint8_t factor = b ^ (*outEcc)[0];
            for (int j = 0; j + 1 < eccLen; j++) {
                (*outEcc)[static_cast<size_t>(j)] = (*outEcc)[static_cast<size_t>(j + 1)] ^ qrGfMul(gen[static_cast<size_t>(j)], factor);
            }
            (*outEcc)[static_cast<size_t>(eccLen - 1)] = qrGfMul(gen[static_cast<size_t>(eccLen - 1)], factor);
        }
    }

    bool qrMaskBit(int mask, int x, int y)
    {
        switch (mask) {
        case 0:
            return (x + y) % 2 == 0;
        case 1:
            return y % 2 == 0;
        case 2:
            return x % 3 == 0;
        case 3:
            return (x + y) % 3 == 0;
        case 4:
            return (y / 2 + x / 3) % 2 == 0;
        case 5:
            return (x * y) % 2 + (x * y) % 3 == 0;
        case 6:
            return ((x * y) % 2 + (x * y) % 3) % 2 == 0;
        default:
            return (((x + y) % 2) + ((x * y) % 3)) % 2 == 0;
        }
    }

    void qrDrawFormatBits(int size, int mask, std::vector<std::uint8_t>* modules, std::vector<std::uint8_t>* isFunc)
    {
        int data = (1 << 3) | (mask & 7); // ECC Level L = 01
        int rem = data;
        for (int i = 0; i < 10; i++) {
            rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        }
        int bits = ((data << 10) | rem) ^ 0x5412;

        auto setFunc = [&](int x, int y, bool dark) {
            (*modules)[static_cast<size_t>(y * size + x)] = dark ? 1 : 0;
            if (isFunc != nullptr) {
                (*isFunc)[static_cast<size_t>(y * size + x)] = 1;
            }
        };

        for (int i = 0; i <= 5; i++) {
            setFunc(8, i, ((bits >> i) & 1) != 0);
        }
        setFunc(8, 7, ((bits >> 6) & 1) != 0);
        setFunc(8, 8, ((bits >> 7) & 1) != 0);
        setFunc(7, 8, ((bits >> 8) & 1) != 0);
        for (int i = 9; i < 15; i++) {
            setFunc(14 - i, 8, ((bits >> i) & 1) != 0);
        }

        for (int i = 0; i < 8; i++) {
            setFunc(size - 1 - i, 8, ((bits >> i) & 1) != 0);
        }
        for (int i = 8; i < 15; i++) {
            setFunc(8, size - 15 + i, ((bits >> i) & 1) != 0);
        }
        setFunc(8, size - 8, true);
    }

    int qrPenaltyScore(int size, const std::vector<std::uint8_t>& m)
    {
        int penalty = 0;
        auto at = [&](int x, int y) -> int {
            return m[static_cast<size_t>(y * size + x)] != 0 ? 1 : 0;
        };

        // 1. Consecutive runs >= 5 in rows and cols
        for (int y = 0; y < size; y++) {
            int runColor = at(0, y);
            int runLen = 1;
            for (int x = 1; x < size; x++) {
                int c = at(x, y);
                if (c == runColor) {
                    ++runLen;
                    if (runLen == 5) {
                        penalty += 3;
                    } else if (runLen > 5) {
                        penalty += 1;
                    }
                } else {
                    runColor = c;
                    runLen = 1;
                }
            }
        }
        for (int x = 0; x < size; x++) {
            int runColor = at(x, 0);
            int runLen = 1;
            for (int y = 1; y < size; y++) {
                int c = at(x, y);
                if (c == runColor) {
                    ++runLen;
                    if (runLen == 5) {
                        penalty += 3;
                    } else if (runLen > 5) {
                        penalty += 1;
                    }
                } else {
                    runColor = c;
                    runLen = 1;
                }
            }
        }

        // 2. 2x2 blocks of identical color
        for (int y = 0; y + 1 < size; y++) {
            for (int x = 0; x + 1 < size; x++) {
                int c = at(x, y);
                if (c == at(x + 1, y) && c == at(x, y + 1) && c == at(x + 1, y + 1)) {
                    penalty += 3;
                }
            }
        }

        // 3. Dark balance
        int dark = 0;
        for (std::uint8_t v : m) {
            if (v != 0) {
                ++dark;
            }
        }
        int total = size * size;
        int k = std::abs(dark * 20 - total * 10) / total;
        penalty += k * 10;
        return penalty;
    }

} // namespace

bool handheldEncodeQrMatrix(const std::string& text, int* outSize, std::vector<std::uint8_t>* outModules)
{
    if (outSize == nullptr || outModules == nullptr || text.empty()) {
        return false;
    }

    const QrVersionSpec* spec = nullptr;
    for (const QrVersionSpec& s : kQrSpecs) {
        if (static_cast<int>(text.size()) <= s.dataCodewords - 2) {
            spec = &s;
            break;
        }
    }
    if (spec == nullptr) {
        return false;
    }

    // Build bit stream: Byte mode (0100) + 8-bit length + bytes + terminator + pad bytes.
    std::vector<std::uint8_t> bits;
    bits.reserve(static_cast<size_t>(spec->dataCodewords * 8));
    auto pushBits = [&](unsigned int val, int count) {
        for (int i = count - 1; i >= 0; i--) {
            bits.push_back(static_cast<std::uint8_t>((val >> i) & 1u));
        }
    };

    pushBits(0x4u, 4); // Byte mode
    pushBits(static_cast<unsigned int>(text.size()), 8);
    for (unsigned char ch : text) {
        pushBits(ch, 8);
    }
    int capacityBits = spec->dataCodewords * 8;
    int term = std::min(4, capacityBits - static_cast<int>(bits.size()));
    pushBits(0u, term);
    while (bits.size() % 8 != 0) {
        bits.push_back(0);
    }

    std::vector<std::uint8_t> dataWords;
    dataWords.reserve(static_cast<size_t>(spec->dataCodewords));
    for (size_t i = 0; i < bits.size(); i += 8) {
        std::uint8_t b = 0;
        for (size_t j = 0; j < 8; j++) {
            b = static_cast<std::uint8_t>((b << 1) | bits[i + j]);
        }
        dataWords.push_back(b);
    }
    for (std::uint8_t pad = 0xEC; static_cast<int>(dataWords.size()) < spec->dataCodewords; pad ^= (0xEC ^ 0x11)) {
        dataWords.push_back(pad);
    }

    std::vector<std::uint8_t> eccWords;
    qrReedSolomonRemainder(dataWords, spec->eccCodewords, &eccWords);

    std::vector<std::uint8_t> allWords = dataWords;
    allWords.insert(allWords.end(), eccWords.begin(), eccWords.end());

    int size = spec->size;
    std::vector<std::uint8_t> base(static_cast<size_t>(size * size), 0);
    std::vector<std::uint8_t> isFunc(static_cast<size_t>(size * size), 0);

    auto setFunc = [&](int x, int y, bool dark) {
        if (x >= 0 && x < size && y >= 0 && y < size) {
            base[static_cast<size_t>(y * size + x)] = dark ? 1 : 0;
            isFunc[static_cast<size_t>(y * size + x)] = 1;
        }
    };

    auto drawFinder = [&](int cx, int cy) {
        for (int dy = -4; dy <= 4; dy++) {
            for (int dx = -4; dx <= 4; dx++) {
                int dist = std::max(std::abs(dx), std::abs(dy));
                setFunc(cx + dx, cy + dy, dist != 2 && dist != 4);
            }
        }
    };

    // 1. Finder patterns & timing lines & alignment pattern
    for (int i = 0; i < size; i++) {
        setFunc(6, i, i % 2 == 0);
        setFunc(i, 6, i % 2 == 0);
    }
    drawFinder(3, 3);
    drawFinder(size - 4, 3);
    drawFinder(3, size - 4);

    if (spec->alignCenter > 0) {
        int ac = spec->alignCenter;
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                setFunc(ac + dx, ac + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
            }
        }
    }

    // Reserve format bit slots
    qrDrawFormatBits(size, 0, &base, &isFunc);

    // 2. Zig-zag data bit placement
    size_t bitIdx = 0;
    size_t totalDataBits = allWords.size() * 8;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) {
            right = 5;
        }
        bool upward = ((right + 1) & 2) == 0;
        for (int vert = 0; vert < size; vert++) {
            int y = upward ? (size - 1 - vert) : vert;
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                if (isFunc[static_cast<size_t>(y * size + x)] == 0) {
                    bool dark = false;
                    if (bitIdx < totalDataBits) {
                        dark = ((allWords[bitIdx / 8] >> (7 - (bitIdx % 8))) & 1) != 0;
                        ++bitIdx;
                    }
                    base[static_cast<size_t>(y * size + x)] = dark ? 1 : 0;
                }
            }
        }
    }

    // 3. Choose lowest-penalty mask among 0..7
    int bestMask = 0;
    int bestScore = 0x7FFFFFFF;
    std::vector<std::uint8_t> bestGrid;
    for (int mask = 0; mask < 8; mask++) {
        std::vector<std::uint8_t> cand = base;
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                size_t idx = static_cast<size_t>(y * size + x);
                if (isFunc[idx] == 0 && qrMaskBit(mask, x, y)) {
                    cand[idx] ^= 1;
                }
            }
        }
        qrDrawFormatBits(size, mask, &cand, nullptr);
        int score = qrPenaltyScore(size, cand);
        if (score < bestScore) {
            bestScore = score;
            bestMask = mask;
            bestGrid = std::move(cand);
        }
    }
    (void)bestMask;

    *outSize = size;
    *outModules = std::move(bestGrid);
    return true;
}

} // namespace fallout
