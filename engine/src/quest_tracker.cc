#include "quest_tracker.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <unordered_map>

#if !defined(QUEST_TRACKER_LOGIC_ONLY)
#include "game.h"
#include "game_sound.h"
#include "input.h"
#include "loadsave.h"
#include "map.h"
#include "message.h"
#include "pipboy.h"
#include "platform_compat.h"
#include "save_storage.h"
#include "stat.h"
#include "svga.h"
#include "worldmap.h"
#endif

namespace fallout {

namespace {

    constexpr int kMapCityMessageOffset = 1500;
    constexpr const char* kQuestMetaFileName = "handheld_meta.ini";

    int resolveQuestKey(const QuestDefInput& def)
    {
        if (def.questKey >= 0) {
            return def.questKey;
        }
        if (def.locationMsgId != 0 || def.descriptionMsgId != 0 || def.gvar != 0) {
            uint32_t h = 2166136261u;
            auto mix = [&](uint32_t v) {
                for (int b = 0; b < 4; b++) {
                    h ^= (v >> (b * 8)) & 0xFFu;
                    h *= 16777619u;
                }
            };
            mix(static_cast<uint32_t>(def.locationMsgId));
            mix(static_cast<uint32_t>(def.descriptionMsgId));
            mix(static_cast<uint32_t>(def.gvar));
            int key = static_cast<int>(h & 0x7FFFFFFFu);
            return key == 0 ? 1 : key;
        }
        return def.questIndex >= 0 ? def.questIndex : 0;
    }

    std::string trimCopy(const std::string& s)
    {
        size_t start = 0;
        while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
            ++start;
        }
        size_t end = s.size();
        while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
            --end;
        }
        return s.substr(start, end - start);
    }

    bool isValidUtf8Bytes(const char* s, size_t len)
    {
        size_t i = 0;
        while (i < len) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            if (c < 0x80) {
                ++i;
            } else if (c >= 0xC2 && c <= 0xDF) {
                if (i + 1 >= len || (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80) {
                    return false;
                }
                i += 2;
            } else if (c >= 0xE0 && c <= 0xEF) {
                if (i + 2 >= len) {
                    return false;
                }
                unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
                unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
                if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) {
                    return false;
                }
                if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 >= 0xA0)) {
                    return false;
                }
                i += 3;
            } else if (c >= 0xF0 && c <= 0xF4) {
                if (i + 3 >= len) {
                    return false;
                }
                unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
                unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
                unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
                if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) {
                    return false;
                }
                if ((c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 >= 0x90)) {
                    return false;
                }
                i += 4;
            } else {
                return false;
            }
        }
        return true;
    }

    bool equalsCityNameSafe(const std::string& a, const char* b)
    {
        if (b == nullptr) {
            return false;
        }
        size_t bLen = std::strlen(b);
        if (a.size() != bLen) {
            return false;
        }
        auto foldAscii = [](unsigned char ch) -> unsigned char {
            return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch + ('a' - 'A')) : ch;
        };
        if (isValidUtf8Bytes(a.data(), a.size()) && isValidUtf8Bytes(b, bLen)) {
            for (size_t i = 0; i < bLen; i++) {
                unsigned char ca = static_cast<unsigned char>(a[i]);
                unsigned char cb = static_cast<unsigned char>(b[i]);
                if (ca < 0x80 && cb < 0x80) {
                    if (foldAscii(ca) != foldAscii(cb)) {
                        return false;
                    }
                } else if (ca != cb) {
                    return false;
                }
            }
            return true;
        }
        // Raw DBCS (GB18030 / GBK / Big5): keep lead+trail byte pairs intact so
        // trail bytes in 0x41..0x5A / 0x61..0x7A are never case-folded.
        size_t i = 0;
        while (i < bLen) {
            unsigned char ca = static_cast<unsigned char>(a[i]);
            unsigned char cb = static_cast<unsigned char>(b[i]);
            bool aLead = (ca >= 0x81 && ca <= 0xFE && i + 1 < bLen);
            bool bLead = (cb >= 0x81 && cb <= 0xFE && i + 1 < bLen);
            if (aLead != bLead) {
                return false;
            }
            if (aLead) {
                if (ca != cb || static_cast<unsigned char>(a[i + 1]) != static_cast<unsigned char>(b[i + 1])) {
                    return false;
                }
                i += 2;
            } else {
                if (foldAscii(ca) != foldAscii(cb)) {
                    return false;
                }
                ++i;
            }
        }
        return true;
    }

    bool parseIntStrict(const std::string& s, int* out)
    {
        std::string t = trimCopy(s);
        if (t.empty() || out == nullptr) {
            return false;
        }
        char* endPtr = nullptr;
        long v = std::strtol(t.c_str(), &endPtr, 10);
        if (endPtr == t.c_str() || *endPtr != '\0') {
            return false;
        }
        *out = static_cast<int>(v);
        return true;
    }

    bool parseUint32Strict(const std::string& s, uint32_t* out)
    {
        std::string t = trimCopy(s);
        if (t.empty() || t[0] == '-' || out == nullptr) {
            return false;
        }
        char* endPtr = nullptr;
        unsigned long v = std::strtoul(t.c_str(), &endPtr, 10);
        if (endPtr == t.c_str() || *endPtr != '\0') {
            return false;
        }
        *out = static_cast<uint32_t>(v);
        return true;
    }

    void sortActiveItems(std::vector<QuestItemView>& items)
    {
        std::sort(items.begin(), items.end(), [](const QuestItemView& a, const QuestItemView& b) {
            if (a.pinned != b.pinned) {
                return a.pinned > b.pinned;
            }
            if (a.isCurrentCity != b.isCurrentCity) {
                return a.isCurrentCity > b.isCurrentCity;
            }
            if (a.acceptedSeq != b.acceptedSeq) {
                return a.acceptedSeq > b.acceptedSeq;
            }
            return a.questIndex < b.questIndex;
        });
    }

    void sortCompletedItems(std::vector<QuestItemView>& items)
    {
        std::sort(items.begin(), items.end(), [](const QuestItemView& a, const QuestItemView& b) {
            if (a.completedSeq != b.completedSeq) {
                return a.completedSeq > b.completedSeq;
            }
            return a.questIndex < b.questIndex;
        });
    }

    QuestItemView makeItemView(const QuestDefInput& def, int key, bool completed, uint32_t acceptedSeq, uint32_t completedSeq, bool pinned)
    {
        QuestItemView view;
        view.questKey = key;
        view.questIndex = def.questIndex;
        view.locationMsgId = def.locationMsgId;
        view.locationName = def.locationName;
        view.description = def.description;
        view.gvar = def.gvar;
        view.completed = completed;
        view.pinned = pinned;
        view.isCurrentCity = def.isCurrentCity;
        view.acceptedSeq = acceptedSeq;
        view.completedSeq = completedSeq;
        return view;
    }

} // namespace

void QuestTrackerState::reset()
{
    items_.clear();
    pinnedKeys_.clear();
    toastQueue_.clear();
    nextSeq_ = 1;
    baselineSynced_ = false;
}

void QuestTrackerState::syncBaseline(const std::vector<QuestDefInput>& defs)
{
    std::unordered_map<int, QuestItemView> prevByKey;
    prevByKey.reserve(items_.size());
    for (const QuestItemView& item : items_) {
        prevByKey[item.questKey] = item;
    }

    items_.clear();
    toastQueue_.clear();

    uint32_t maxSeenSeq = nextSeq_ > 0 ? (nextSeq_ - 1) : 0;
    std::vector<int> validActiveKeys;

    for (const QuestDefInput& def : defs) {
        if (def.gvarValue < def.displayThreshold) {
            continue;
        }
        int key = resolveQuestKey(def);
        bool completed = def.gvarValue >= def.completedThreshold;

        uint32_t accSeq = 0;
        uint32_t compSeq = 0;
        auto prevIt = prevByKey.find(key);
        if (prevIt != prevByKey.end()) {
            accSeq = prevIt->second.acceptedSeq;
            compSeq = completed ? prevIt->second.completedSeq : 0;
        }

        maxSeenSeq = std::max(maxSeenSeq, std::max(accSeq, compSeq));

        bool pinned = false;
        if (!completed) {
            validActiveKeys.push_back(key);
            pinned = std::find(pinnedKeys_.begin(), pinnedKeys_.end(), key) != pinnedKeys_.end();
        }

        items_.push_back(makeItemView(def, key, completed, accSeq, compSeq, pinned));
    }

    // Prune any pinned keys that are completed or no longer active.
    std::vector<int> prunedPins;
    for (int pinKey : pinnedKeys_) {
        if (std::find(validActiveKeys.begin(), validActiveKeys.end(), pinKey) != validActiveKeys.end()
            && std::find(prunedPins.begin(), prunedPins.end(), pinKey) == prunedPins.end()) {
            prunedPins.push_back(pinKey);
            if (static_cast<int>(prunedPins.size()) >= kMaxPinnedQuests) {
                break;
            }
        }
    }
    pinnedKeys_ = std::move(prunedPins);

    for (QuestItemView& item : items_) {
        item.pinned = !item.completed && (std::find(pinnedKeys_.begin(), pinnedKeys_.end(), item.questKey) != pinnedKeys_.end());
    }

    if (nextSeq_ <= maxSeenSeq) {
        nextSeq_ = maxSeenSeq + 1;
    }
    if (nextSeq_ == 0) {
        nextSeq_ = 1;
    }
    baselineSynced_ = true;
}

void QuestTrackerState::pollTransitions(const std::vector<QuestDefInput>& defs)
{
    if (!baselineSynced_) {
        syncBaseline(defs);
        return;
    }

    std::unordered_map<int, QuestItemView> prevByKey;
    prevByKey.reserve(items_.size());
    for (const QuestItemView& item : items_) {
        prevByKey[item.questKey] = item;
    }

    items_.clear();
    std::vector<int> validActiveKeys;

    for (const QuestDefInput& def : defs) {
        if (def.gvarValue < def.displayThreshold) {
            continue;
        }
        int key = resolveQuestKey(def);
        bool currCompleted = def.gvarValue >= def.completedThreshold;
        auto prevIt = prevByKey.find(key);

        uint32_t accSeq = 0;
        uint32_t compSeq = 0;

        if (prevIt == prevByKey.end()) {
            // Transition from hidden (< displayThreshold).
            if (!currCompleted) {
                accSeq = nextSeq_++;
                compSeq = 0;
                toastQueue_.push_back({ false, def.locationName, def.description });
            } else {
                // Direct jump from hidden to completed.
                accSeq = nextSeq_++;
                compSeq = nextSeq_++;
                pinnedKeys_.erase(std::remove(pinnedKeys_.begin(), pinnedKeys_.end(), key), pinnedKeys_.end());
                toastQueue_.push_back({ true, def.locationName, def.description });
            }
        } else {
            accSeq = prevIt->second.acceptedSeq;
            if (!prevIt->second.completed && currCompleted) {
                // Active -> Completed transition: auto-unpin and emit completion toast.
                compSeq = nextSeq_++;
                pinnedKeys_.erase(std::remove(pinnedKeys_.begin(), pinnedKeys_.end(), key), pinnedKeys_.end());
                toastQueue_.push_back({ true, def.locationName, def.description });
            } else {
                compSeq = currCompleted ? prevIt->second.completedSeq : 0;
            }
        }

        bool pinned = false;
        if (!currCompleted) {
            validActiveKeys.push_back(key);
            pinned = std::find(pinnedKeys_.begin(), pinnedKeys_.end(), key) != pinnedKeys_.end();
        }

        items_.push_back(makeItemView(def, key, currCompleted, accSeq, compSeq, pinned));
    }

    // Prune pinned keys if a quest disappeared below displayThreshold.
    pinnedKeys_.erase(
        std::remove_if(pinnedKeys_.begin(), pinnedKeys_.end(), [&](int k) {
            return std::find(validActiveKeys.begin(), validActiveKeys.end(), k) == validActiveKeys.end();
        }),
        pinnedKeys_.end());
}

std::string QuestTrackerState::serializeMetaIni(int playerLevel) const
{
    std::ostringstream out;
    out << "[quest_tracker]\n";
    out << "next_seq=" << nextSeq_ << "\n";
    out << "pinned=";
    for (size_t i = 0; i < pinnedKeys_.size(); i++) {
        if (i > 0) {
            out << ",";
        }
        out << pinnedKeys_[i];
    }
    out << "\n\n[quest_states]\n";
    for (const QuestItemView& item : items_) {
        out << item.questKey << "=" << item.acceptedSeq << "," << item.completedSeq << "," << (item.completed ? 1 : 0) << "\n";
    }
    if (playerLevel > 0) {
        out << "\n[handheld_save]\n";
        out << "player_level=" << playerLevel << "\n";
    }
    return out.str();
}

int QuestTrackerState::parsePlayerLevelFromMetaIni(const std::string& iniText)
{
    if (iniText.empty()) {
        return -1;
    }

    std::string section;
    size_t pos = 0;
    while (pos < iniText.size()) {
        size_t nl = iniText.find('\n', pos);
        std::string line = nl == std::string::npos ? iniText.substr(pos) : iniText.substr(pos, nl - pos);
        pos = nl == std::string::npos ? iniText.size() : nl + 1;

        line = trimCopy(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = trimCopy(line.substr(1, line.size() - 2));
            continue;
        }

        if (section != "handheld_save") {
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = trimCopy(line.substr(0, eq));
        std::string val = trimCopy(line.substr(eq + 1));
        if (key == "player_level") {
            int level = -1;
            if (parseIntStrict(val, &level) && level > 0) {
                return level;
            }
            return -1;
        }
    }
    return -1;
}

bool QuestTrackerState::deserializeMetaIni(const std::string& iniText)
{
    if (iniText.empty()) {
        return false;
    }

    bool sawTrackerSection = false;
    uint32_t parsedNextSeq = 1;
    std::vector<int> parsedPins;

    struct SavedEntry {
        int questKey = 0;
        uint32_t acceptedSeq = 0;
        uint32_t completedSeq = 0;
        bool completed = false;
    };
    std::vector<SavedEntry> parsedEntries;

    std::string section;
    size_t pos = 0;
    while (pos < iniText.size()) {
        size_t nl = iniText.find('\n', pos);
        std::string line = nl == std::string::npos ? iniText.substr(pos) : iniText.substr(pos, nl - pos);
        pos = nl == std::string::npos ? iniText.size() : nl + 1;

        line = trimCopy(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = trimCopy(line.substr(1, line.size() - 2));
            if (section == "quest_tracker") {
                sawTrackerSection = true;
            }
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = trimCopy(line.substr(0, eq));
        std::string val = trimCopy(line.substr(eq + 1));

        if (section == "quest_tracker") {
            if (key == "next_seq") {
                uint32_t v = 1;
                if (parseUint32Strict(val, &v) && v > 0) {
                    parsedNextSeq = v;
                }
            } else if (key == "pinned") {
                size_t p = 0;
                while (p < val.size()) {
                    size_t comma = val.find(',', p);
                    std::string tok = comma == std::string::npos ? val.substr(p) : val.substr(p, comma - p);
                    int qk = 0;
                    if (parseIntStrict(tok, &qk) && std::find(parsedPins.begin(), parsedPins.end(), qk) == parsedPins.end()) {
                        if (static_cast<int>(parsedPins.size()) < kMaxPinnedQuests) {
                            parsedPins.push_back(qk);
                        }
                    }
                    if (comma == std::string::npos) {
                        break;
                    }
                    p = comma + 1;
                }
            }
        } else if (section == "quest_states") {
            int qk = 0;
            if (!parseIntStrict(key, &qk)) {
                continue;
            }
            size_t c1 = val.find(',');
            size_t c2 = c1 == std::string::npos ? std::string::npos : val.find(',', c1 + 1);
            if (c1 == std::string::npos || c2 == std::string::npos) {
                continue;
            }
            uint32_t accSeq = 0;
            uint32_t compSeq = 0;
            int doneFlag = 0;
            if (!parseUint32Strict(val.substr(0, c1), &accSeq)
                || !parseUint32Strict(val.substr(c1 + 1, c2 - c1 - 1), &compSeq)
                || !parseIntStrict(val.substr(c2 + 1), &doneFlag)) {
                continue;
            }
            parsedEntries.push_back({ qk, accSeq, compSeq, doneFlag != 0 });
        }
    }

    if (!sawTrackerSection) {
        return false;
    }

    nextSeq_ = parsedNextSeq;
    pinnedKeys_ = std::move(parsedPins);

    if (baselineSynced_) {
        std::unordered_map<int, SavedEntry> savedMap;
        savedMap.reserve(parsedEntries.size());
        for (const SavedEntry& se : parsedEntries) {
            savedMap[se.questKey] = se;
        }
        uint32_t maxSeq = nextSeq_ > 0 ? (nextSeq_ - 1) : 0;
        std::vector<int> validActiveKeys;
        for (QuestItemView& item : items_) {
            auto it = savedMap.find(item.questKey);
            if (it != savedMap.end()) {
                item.acceptedSeq = it->second.acceptedSeq;
                item.completedSeq = item.completed ? it->second.completedSeq : 0;
                maxSeq = std::max(maxSeq, std::max(item.acceptedSeq, item.completedSeq));
            }
            if (!item.completed) {
                validActiveKeys.push_back(item.questKey);
            }
        }
        pinnedKeys_.erase(
            std::remove_if(pinnedKeys_.begin(), pinnedKeys_.end(), [&](int k) {
                return std::find(validActiveKeys.begin(), validActiveKeys.end(), k) == validActiveKeys.end();
            }),
            pinnedKeys_.end());
        for (QuestItemView& item : items_) {
            item.pinned = !item.completed && (std::find(pinnedKeys_.begin(), pinnedKeys_.end(), item.questKey) != pinnedKeys_.end());
        }
        if (nextSeq_ <= maxSeq) {
            nextSeq_ = maxSeq + 1;
        }
    } else {
        // Store placeholder items so the subsequent syncBaseline(defs) merges saved sequences.
        items_.clear();
        for (const SavedEntry& se : parsedEntries) {
            QuestItemView view;
            view.questKey = se.questKey;
            view.acceptedSeq = se.acceptedSeq;
            view.completedSeq = se.completedSeq;
            view.completed = se.completed;
            view.pinned = !se.completed && (std::find(pinnedKeys_.begin(), pinnedKeys_.end(), se.questKey) != pinnedKeys_.end());
            items_.push_back(std::move(view));
        }
    }

    return true;
}

std::vector<QuestItemView> QuestTrackerState::getItems(QuestFilterTab tab) const
{
    std::vector<QuestItemView> active;
    std::vector<QuestItemView> completed;

    for (const QuestItemView& item : items_) {
        if (item.completed) {
            completed.push_back(item);
        } else {
            active.push_back(item);
        }
    }

    if (tab == QuestFilterTab::Active) {
        sortActiveItems(active);
        return active;
    }

    if (tab == QuestFilterTab::Completed) {
        sortCompletedItems(completed);
        return completed;
    }

    if (tab == QuestFilterTab::All) {
        sortActiveItems(active);
        sortCompletedItems(completed);
        active.insert(active.end(), completed.begin(), completed.end());
        return active;
    }

    // QuestFilterTab::ByArea
    std::vector<QuestItemView> byArea = items_;
    std::sort(byArea.begin(), byArea.end(), [](const QuestItemView& a, const QuestItemView& b) {
        if (a.isCurrentCity != b.isCurrentCity) {
            return a.isCurrentCity > b.isCurrentCity;
        }
        if (a.locationMsgId != b.locationMsgId) {
            return a.locationMsgId < b.locationMsgId;
        }
        if (a.completed != b.completed) {
            return a.completed < b.completed;
        }
        if (a.pinned != b.pinned) {
            return a.pinned > b.pinned;
        }
        return a.questIndex < b.questIndex;
    });
    return byArea;
}

void QuestTrackerState::getCounts(int* outActive, int* outCompleted, int* outTotal) const
{
    int active = 0;
    int completed = 0;
    for (const QuestItemView& item : items_) {
        if (item.completed) {
            ++completed;
        } else {
            ++active;
        }
    }
    if (outActive != nullptr) {
        *outActive = active;
    }
    if (outCompleted != nullptr) {
        *outCompleted = completed;
    }
    if (outTotal != nullptr) {
        *outTotal = active + completed;
    }
}

QuestPinToggleResult QuestTrackerState::togglePin(int questKey)
{
    QuestItemView* target = nullptr;
    for (QuestItemView& item : items_) {
        if (item.questKey == questKey) {
            target = &item;
            break;
        }
    }
    if (target == nullptr || target->completed) {
        return QuestPinToggleResult::InvalidOrCompleted;
    }

    auto pinIt = std::find(pinnedKeys_.begin(), pinnedKeys_.end(), questKey);
    if (pinIt != pinnedKeys_.end()) {
        pinnedKeys_.erase(pinIt);
        target->pinned = false;
        return QuestPinToggleResult::Unpinned;
    }

    if (static_cast<int>(pinnedKeys_.size()) >= kMaxPinnedQuests) {
        return QuestPinToggleResult::LimitReached;
    }

    pinnedKeys_.push_back(questKey);
    target->pinned = true;
    return QuestPinToggleResult::Pinned;
}

bool QuestTrackerState::isPinned(int questKey) const
{
    return std::find(pinnedKeys_.begin(), pinnedKeys_.end(), questKey) != pinnedKeys_.end();
}

bool QuestTrackerState::cityHasPinnedQuest(int worldAreaIdOrLocationMsgId) const
{
    if (worldAreaIdOrLocationMsgId < 0) {
        return false;
    }
    for (const QuestItemView& item : items_) {
        if (!item.pinned || item.completed) {
            continue;
        }
        if (item.locationMsgId == worldAreaIdOrLocationMsgId) {
            return true;
        }
        if (worldAreaIdOrLocationMsgId < kMapCityMessageOffset && item.locationMsgId == kMapCityMessageOffset + worldAreaIdOrLocationMsgId) {
            return true;
        }
        if (worldAreaIdOrLocationMsgId >= kMapCityMessageOffset && item.locationMsgId == worldAreaIdOrLocationMsgId - kMapCityMessageOffset) {
            return true;
        }
    }
    return false;
}

bool QuestTrackerState::cityNameHasPinnedQuest(const char* cityName) const
{
    if (cityName == nullptr || cityName[0] == '\0') {
        return false;
    }
    for (const QuestItemView& item : items_) {
        if (item.pinned && !item.completed && equalsCityNameSafe(item.locationName, cityName)) {
            return true;
        }
    }
    return false;
}

bool QuestTrackerState::popToast(QuestTransitionToast* outToast)
{
    if (toastQueue_.empty()) {
        return false;
    }
    if (outToast != nullptr) {
        *outToast = toastQueue_.front();
    }
    toastQueue_.erase(toastQueue_.begin());
    return true;
}

#if !defined(QUEST_TRACKER_LOGIC_ONLY)

namespace {

    constexpr unsigned int kQuestPollIntervalMs = 400u;

    QuestTrackerState gTrackerState;
    unsigned int gLastQuestPollMs = 0;

    std::string resolveSlotDirFromIndex(int slotIndex)
    {
        if (slotIndex < 0) {
            return std::string();
        }
        std::string saveDat = lsgMobileSaveDatPath(slotIndex);
        size_t sep = saveDat.find_last_of("/\\");
        if (sep == std::string::npos) {
            return std::string();
        }
        return saveDat.substr(0, sep);
    }

    void resolveCurrentCity(int* outAreaId, std::string* outCityName)
    {
        int currentArea = mapGetLoadedAreaId();
        if (currentArea < 0) {
            City area = CITY_INVALID;
            if (wmGetPartyCurArea(&area) == 0 && area >= 0) {
                currentArea = static_cast<int>(area);
            }
        }
        if (outAreaId != nullptr) {
            *outAreaId = currentArea;
        }
        if (outCityName != nullptr) {
            outCityName->clear();
            if (currentArea >= 0) {
                MessageListItem item;
                item.num = kMapCityMessageOffset + currentArea;
                if (messageListGetItem(&gMapMessageList, &item) && item.text != nullptr) {
                    *outCityName = item.text;
                }
            }
        }
    }

    std::vector<QuestDefInput> buildRuntimeQuestDefs()
    {
        std::vector<PipboyQuestDef> rawDefs = pipboyGetQuestDefs();
        std::vector<QuestDefInput> inputs;
        if (rawDefs.empty() || gGameGlobalVars == nullptr) {
            return inputs;
        }

        int currentArea = -1;
        std::string currentCityName;
        resolveCurrentCity(&currentArea, &currentCityName);

        inputs.reserve(rawDefs.size());
        MessageListItem mapMsgItem;
        for (const PipboyQuestDef& raw : rawDefs) {
            if (raw.gvar < 0 || raw.gvar >= gGameGlobalVarsLength) {
                continue;
            }
            QuestDefInput in;
            in.questKey = -1;
            in.questIndex = raw.index;
            in.locationMsgId = raw.location;
            in.descriptionMsgId = raw.description;
            in.gvar = raw.gvar;
            in.displayThreshold = raw.displayThreshold;
            in.completedThreshold = raw.completedThreshold;
            in.gvarValue = gGameGlobalVars[raw.gvar];

            const char* locText = getmsg(&gMapMessageList, &mapMsgItem, raw.location);
            if (locText != nullptr) {
                in.locationName = locText;
            }
            const char* descText = messageListRepositoryGetMsg(STANDARD_MESSAGE_LIST_QUESTS, raw.description);
            if (descText != nullptr) {
                in.description = descText;
            }
            in.isCurrentCity = (currentArea >= 0 && raw.location == kMapCityMessageOffset + currentArea)
                || (!currentCityName.empty() && !in.locationName.empty() && equalsCityNameSafe(in.locationName, currentCityName.c_str()));
            inputs.push_back(std::move(in));
        }
        return inputs;
    }

    void refreshCurrentCityFlags(std::vector<QuestItemView>* items)
    {
        if (items == nullptr || !gGameLoaded) {
            return;
        }
        int currentArea = -1;
        std::string currentCityName;
        resolveCurrentCity(&currentArea, &currentCityName);
        for (QuestItemView& item : *items) {
            item.isCurrentCity = (currentArea >= 0 && item.locationMsgId == kMapCityMessageOffset + currentArea)
                || (!currentCityName.empty() && !item.locationName.empty() && equalsCityNameSafe(item.locationName, currentCityName.c_str()));
        }
    }

} // namespace

void questTrackerInit()
{
    gTrackerState.reset();
    gLastQuestPollMs = 0;
}

void questTrackerReset()
{
    gTrackerState.reset();
    gLastQuestPollMs = 0;
}

void questTrackerSyncBaseline(int slotIndex)
{
    if (!gGameLoaded) {
        return;
    }

    if (slotIndex >= 0) {
        gTrackerState.reset();
        std::string slotDir = resolveSlotDirFromIndex(slotIndex);
        if (!slotDir.empty()) {
            questTrackerLoadSlotMeta(slotDir);
        }
    }

    std::vector<QuestDefInput> defs = buildRuntimeQuestDefs();
    gTrackerState.syncBaseline(defs);
    gLastQuestPollMs = getTicks();
}

void questTrackerPollTransitions(bool forceImmediate)
{
    if (!gGameLoaded) {
        return;
    }

    if (!gTrackerState.isBaselineSynced()) {
        questTrackerSyncBaseline(-1);
        return;
    }

    unsigned int now = getTicks();
    if (!forceImmediate && (now - gLastQuestPollMs < kQuestPollIntervalMs)) {
        return;
    }
    gLastQuestPollMs = now;

    std::vector<QuestItemView> prevActive = gTrackerState.getItems(QuestFilterTab::Active);
    std::vector<QuestItemView> prevDone = gTrackerState.getItems(QuestFilterTab::Completed);
    std::vector<int> prevActiveKeys;
    std::vector<int> prevDoneKeys;
    prevActiveKeys.reserve(prevActive.size());
    prevDoneKeys.reserve(prevDone.size());
    for (const QuestItemView& item : prevActive) {
        prevActiveKeys.push_back(item.questKey);
    }
    for (const QuestItemView& item : prevDone) {
        prevDoneKeys.push_back(item.questKey);
    }

    std::vector<QuestDefInput> defs = buildRuntimeQuestDefs();
    gTrackerState.pollTransitions(defs);

    std::vector<QuestItemView> currDone = gTrackerState.getItems(QuestFilterTab::Completed);
    bool questCompleted = false;
    for (const QuestItemView& item : currDone) {
        if (std::find(prevDoneKeys.begin(), prevDoneKeys.end(), item.questKey) == prevDoneKeys.end()) {
            questCompleted = true;
            break;
        }
    }

    std::vector<QuestItemView> currActive = gTrackerState.getItems(QuestFilterTab::Active);
    bool newQuestAdded = false;
    for (const QuestItemView& item : currActive) {
        if (std::find(prevActiveKeys.begin(), prevActiveKeys.end(), item.questKey) == prevActiveKeys.end()) {
            newQuestAdded = true;
            break;
        }
    }
    if (questCompleted) {
        soundPlayFile("ib1p1xx1");
    } else if (newQuestAdded) {
        soundPlayFile("pipon");
    }
}

namespace {

    bool readSlotMetaFile(const std::string& slotDirPath, std::string* outContent)
    {
        if (slotDirPath.empty() || outContent == nullptr) {
            return false;
        }
        std::string metaPath = slotDirPath + "/" + kQuestMetaFileName;
        FILE* f = std::fopen(metaPath.c_str(), "rb");
        if (f == nullptr) {
            return false;
        }
        if (std::fseek(f, 0, SEEK_END) != 0) {
            std::fclose(f);
            return false;
        }
        long sz = std::ftell(f);
        if (sz <= 0 || sz > 1024 * 1024) {
            std::fclose(f);
            return false;
        }
        std::rewind(f);
        std::string content(static_cast<size_t>(sz), '\0');
        size_t readBytes = std::fread(&content[0], 1, static_cast<size_t>(sz), f);
        std::fclose(f);
        content.resize(readBytes);
        *outContent = std::move(content);
        return true;
    }

} // namespace

bool questTrackerLoadSlotMeta(const std::string& slotDirPath)
{
    std::string content;
    if (!readSlotMetaFile(slotDirPath, &content)) {
        return false;
    }
    return gTrackerState.deserializeMetaIni(content);
}

bool questTrackerSaveSlotMeta(const std::string& slotDirPath)
{
    if (slotDirPath.empty()) {
        return false;
    }
    std::string metaPath = slotDirPath + "/" + kQuestMetaFileName;
    int playerLevel = (gGameLoaded && gDude != nullptr) ? pcGetStat(PC_STAT_LEVEL) : -1;
    return saveStorage::writeFile(metaPath, gTrackerState.serializeMetaIni(playerLevel));
}

int questTrackerReadSlotPlayerLevel(int slotIndex)
{
    std::string slotDir = resolveSlotDirFromIndex(slotIndex);
    std::string content;
    if (!readSlotMetaFile(slotDir, &content)) {
        return -1;
    }
    return QuestTrackerState::parsePlayerLevelFromMetaIni(content);
}

std::string questTrackerSerializeMetaIni()
{
    int playerLevel = (gGameLoaded && gDude != nullptr) ? pcGetStat(PC_STAT_LEVEL) : -1;
    return gTrackerState.serializeMetaIni(playerLevel);
}

bool questTrackerDeserializeMetaIni(const std::string& iniText)
{
    return gTrackerState.deserializeMetaIni(iniText);
}

std::vector<QuestItemView> questTrackerGetItems(QuestFilterTab tab)
{
    if (gGameLoaded && !gTrackerState.isBaselineSynced()) {
        questTrackerSyncBaseline(-1);
    }
    std::vector<QuestItemView> items = gTrackerState.getItems(tab);
    refreshCurrentCityFlags(&items);
    if (tab == QuestFilterTab::Active) {
        sortActiveItems(items);
    } else if (tab == QuestFilterTab::All) {
        std::vector<QuestItemView> active;
        std::vector<QuestItemView> completed;
        for (QuestItemView& item : items) {
            if (item.completed) {
                completed.push_back(std::move(item));
            } else {
                active.push_back(std::move(item));
            }
        }
        sortActiveItems(active);
        sortCompletedItems(completed);
        active.insert(active.end(), completed.begin(), completed.end());
        items = std::move(active);
    } else if (tab == QuestFilterTab::ByArea) {
        std::sort(items.begin(), items.end(), [](const QuestItemView& a, const QuestItemView& b) {
            if (a.isCurrentCity != b.isCurrentCity) {
                return a.isCurrentCity > b.isCurrentCity;
            }
            if (a.locationMsgId != b.locationMsgId) {
                return a.locationMsgId < b.locationMsgId;
            }
            if (a.completed != b.completed) {
                return a.completed < b.completed;
            }
            if (a.pinned != b.pinned) {
                return a.pinned > b.pinned;
            }
            return a.questIndex < b.questIndex;
        });
    }
    return items;
}

void questTrackerGetCounts(int* outActive, int* outCompleted, int* outTotal)
{
    if (gGameLoaded && !gTrackerState.isBaselineSynced()) {
        questTrackerSyncBaseline(-1);
    }
    gTrackerState.getCounts(outActive, outCompleted, outTotal);
}

QuestPinToggleResult questTrackerTogglePin(int questKey)
{
    if (gGameLoaded && !gTrackerState.isBaselineSynced()) {
        questTrackerSyncBaseline(-1);
    }
    return gTrackerState.togglePin(questKey);
}

bool questTrackerIsPinned(int questKey)
{
    return gTrackerState.isPinned(questKey);
}

bool questTrackerCityHasPinnedQuest(int worldAreaIdOrLocationMsgId)
{
    if (!gGameLoaded) {
        return false;
    }
    if (!gTrackerState.isBaselineSynced()) {
        questTrackerSyncBaseline(-1);
    }
    if (gTrackerState.cityHasPinnedQuest(worldAreaIdOrLocationMsgId)) {
        return true;
    }
    if (cityIsValid(worldAreaIdOrLocationMsgId)) {
        MessageListItem item;
        item.num = kMapCityMessageOffset + worldAreaIdOrLocationMsgId;
        if (messageListGetItem(&gMapMessageList, &item) && item.text != nullptr) {
            return gTrackerState.cityNameHasPinnedQuest(item.text);
        }
    }
    return false;
}

bool questTrackerCityNameHasPinnedQuest(const char* cityName)
{
    if (!gGameLoaded) {
        return false;
    }
    if (!gTrackerState.isBaselineSynced()) {
        questTrackerSyncBaseline(-1);
    }
    return gTrackerState.cityNameHasPinnedQuest(cityName);
}

bool questTrackerPopToast(QuestTransitionToast* outToast)
{
    return gTrackerState.popToast(outToast);
}

#endif // !defined(QUEST_TRACKER_LOGIC_ONLY)

} // namespace fallout
