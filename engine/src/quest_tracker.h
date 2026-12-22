#ifndef FALLOUT_QUEST_TRACKER_H_
#define FALLOUT_QUEST_TRACKER_H_

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fallout {

enum class QuestFilterTab : int {
    Active = 0,
    Completed = 1,
    All = 2,
    ByArea = 3,
};

struct QuestItemView {
    int questKey = 0;
    int questIndex = 0;
    int locationMsgId = 0;
    std::string locationName;
    std::string description;
    int gvar = 0;
    bool completed = false;
    bool pinned = false;
    bool isCurrentCity = false;
    uint32_t acceptedSeq = 0;
    uint32_t completedSeq = 0;
};

struct QuestTransitionToast {
    bool isCompleted = false;
    std::string locationName;
    std::string description;
};

struct QuestPollResult {
    bool anyAccepted = false;
    bool anyCompleted = false;
};

// Pure-logic quest description tuple used to repair stale vanilla Den (1501)
// quests.txt IDs when paired with an RPU quests.msg containing quest {212}.
struct QuestShiftEntry {
    int location = 0;
    int description = 0;
    int gvar = 0;
};

// Repairs the verified vanilla-vs-RPU Den (location 1501) description ID +1
// shift (e.g., GVAR 550: 202->203, GVAR 551 Anna's locket: 203->204).
// Idempotent: returns false if [hasRpuDenQuest212] is false or already aligned.
bool questTrackerRepairVanillaDenShiftIfRpuMsg(std::vector<QuestShiftEntry>* entries, bool hasRpuDenQuest212);

enum class QuestPinToggleResult : int {
    Unpinned = 0,
    Pinned = 1,
    LimitReached = 2,
    InvalidOrCompleted = 3,
};

// Pure-logic input descriptor for QuestTrackerState (mirrors PipboyQuestDef + runtime strings/GVAR).
struct QuestDefInput {
    int questKey = -1; // < 0 lets QuestTrackerState derive a stable key from location/description/index.
    int questIndex = 0;
    int locationMsgId = 0;
    int descriptionMsgId = 0;
    int gvar = 0;
    int displayThreshold = 0;
    int completedThreshold = 0;
    int gvarValue = 0;
    std::string locationName;
    std::string description;
    bool isCurrentCity = false;
};

// Pure in-memory quest tracker state machine (usable standalone in unit tests without engine globals).
class QuestTrackerState {
public:
    static constexpr int kMaxPinnedQuests = 3;

    void reset();

    // Establishes initial baseline without emitting transition toasts.
    void syncBaseline(const std::vector<QuestDefInput>& defs);

    // Evaluates [defs] against known quest states, updates acceptedSeq/completedSeq,
    // auto-unpins completed quests, and queues coalesced at-most-once transition toasts.
    QuestPollResult pollTransitions(const std::vector<QuestDefInput>& defs);

    std::string serializeMetaIni(int playerLevel = -1) const;
    bool deserializeMetaIni(const std::string& iniText);
    static int parsePlayerLevelFromMetaIni(const std::string& iniText);

    std::vector<QuestItemView> getItems(QuestFilterTab tab) const;
    void getCounts(int* outActive, int* outCompleted, int* outTotal) const;

    QuestPinToggleResult togglePin(int questKey);
    bool isPinned(int questKey) const;
    bool cityHasPinnedQuest(int worldAreaIdOrLocationMsgId) const;
    bool cityNameHasPinnedQuest(const char* cityName) const;

    bool popToast(QuestTransitionToast* outToast);

    bool isBaselineSynced() const { return baselineSynced_; }
    const std::vector<int>& pinnedQuestKeys() const { return pinnedKeys_; }
    uint32_t nextSeq() const { return nextSeq_; }

private:
    struct KnownQuestRecord {
        uint32_t acceptedSeq = 0;
        uint32_t completedSeq = 0;
        bool everAccepted = false;
        bool everCompleted = false;
    };

    std::vector<QuestItemView> items_;
    std::unordered_map<int, KnownQuestRecord> knownRecords_;
    std::vector<int> pinnedKeys_;
    std::vector<QuestTransitionToast> toastQueue_;
    uint32_t nextSeq_ = 1;
    bool baselineSynced_ = false;
};

// Runtime global Quest Tracker lifecycle & query APIs.
void questTrackerInit();
void questTrackerReset();
void questTrackerSyncBaseline(int slotIndex = -1);
void questTrackerPollTransitions(bool forceImmediate = false);

bool questTrackerLoadSlotMeta(const std::string& slotDirPath);
bool questTrackerSaveSlotMeta(const std::string& slotDirPath);
int questTrackerReadSlotPlayerLevel(int slotIndex);
std::string questTrackerSerializeMetaIni();
bool questTrackerDeserializeMetaIni(const std::string& iniText);

std::vector<QuestItemView> questTrackerGetItems(QuestFilterTab tab);
void questTrackerGetCounts(int* outActive, int* outCompleted, int* outTotal);

QuestPinToggleResult questTrackerTogglePin(int questKey);
bool questTrackerIsPinned(int questKey);
bool questTrackerCityHasPinnedQuest(int worldAreaIdOrLocationMsgId);
bool questTrackerCityNameHasPinnedQuest(const char* cityName);

bool questTrackerPopToast(QuestTransitionToast* outToast);

} // namespace fallout

#endif /* FALLOUT_QUEST_TRACKER_H_ */
