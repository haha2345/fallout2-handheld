#ifndef FALLOUT_EXPLORATION_UX_POLICY_H_
#define FALLOUT_EXPLORATION_UX_POLICY_H_

#include <cstdint>
#include <string>
#include <vector>

namespace fallout {

// Resolves the writable path for `handheld_pins.ini` next to the active
// game config directory (desktop/portable), falling back to Android's
// internal app storage directory when gameConfigPath has no directory prefix.
std::string explorationUxResolvePinsPath(const char* gameConfigPath, const char* internalStorageDir);

enum class TapRejectReason : int {
    None = 0,
    NoLoot = 1492,
    EmptyCorpse = 1493,
    EmptyContainer = 1494,
    CannotPickUp = 1495,
};

// Evaluates whether a primary tap on an OBJ_TYPE_ITEM should immediately show
// world-space rejection/empty feedback instead of dispatching actionPickUp.
TapRejectReason explorationUxEvaluateItemTap(
    bool isContainer,
    bool canPickUp,
    bool isLocked,
    bool hasScript,
    bool isCarTrunk,
    bool hasVisibleLoot,
    bool hasNearbyAreaLoot);

// Evaluates whether a primary tap on a non-talkable OBJ_TYPE_CRITTER should
// immediately show world-space rejection/empty feedback instead of looting.
TapRejectReason explorationUxEvaluateCorpseTap(
    bool hasNoStealFlag,
    bool isDead,
    bool hasVisibleLoot,
    bool hasNearbyAreaLoot);

// Pure CSV helpers for Item Lock & Junk PID sets:
std::vector<int> handheldParsePidCsv(const std::string& csv);
std::string handheldSerializePidCsv(const std::vector<int>& pids);
bool handheldCsvContainsPid(const std::string& csv, int pid);

// Toggles [pid] in [*lockedCsv]. Locking automatically removes [pid] from [*junkCsv].
// Returns true when [pid] is now locked, false when unlocked.
bool handheldToggleItemLockLists(int pid, std::string* lockedCsv, std::string* junkCsv);

enum class JunkToggleResult : int {
    Unmarked = 0,
    Marked = 1,
    RejectedMoney = 2,
};

// Toggles [pid] in [*junkCsv]. Marking junk automatically removes [pid] from [*lockedCsv].
// Rejects [bottleCapsPid] (currency) or non-positive PIDs.
JunkToggleResult handheldToggleItemJunkLists(int pid, int bottleCapsPid, std::string* lockedCsv, std::string* junkCsv);

// Guarded Item Lock policy: protects equipped instances + at least 1 copy of
// any locked PID, while allowing excess unequipped copies to be dropped or sold.
int handheldAllowedLockedSaleCount(bool isLockedPid, int totalCarried, int equippedCount);

// Pure 3-slot Equipment Loadout Preset encoding ("armor0,left0,right0|armor1,left1,right1|armor2,left2,right2").
// Parser also accepts legacy ';' slot separators for migration, while serializer emits '|' so INI comments never truncate it.
struct HandheldLoadoutSlot {
    int armorPid = 0;
    int leftPid = 0;
    int rightPid = 0;

    bool isEmpty() const
    {
        return armorPid <= 0 && leftPid <= 0 && rightPid <= 0;
    }
};

void handheldParseLoadoutPresets(const std::string& raw, HandheldLoadoutSlot outSlots[3]);
std::string handheldSerializeLoadoutPresets(const HandheldLoadoutSlot slots[3]);

// Encodes an ASCII/UTF-8 string (up to 106 bytes) into an ISO/IEC 18004 QR Code matrix
// (Byte mode, ECC Level L, Versions 1..5). Outputs [outSize] (21..37) and [outModules]
// of size outSize*outSize (1 = dark module, 0 = light module).
bool handheldEncodeQrMatrix(const std::string& text, int* outSize, std::vector<std::uint8_t>* outModules);

} // namespace fallout

#endif /* FALLOUT_EXPLORATION_UX_POLICY_H_ */
