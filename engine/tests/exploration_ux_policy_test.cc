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

    // Corpse tap feedback policy:
    // 1. NoSteal critters (ants, scorpions, rats, robots) immediately report NoLoot (1492).
    CHECK(explorationUxEvaluateCorpseTap(true, true, false, false) == TapRejectReason::NoLoot);
    CHECK(explorationUxEvaluateCorpseTap(true, true, true, true) == TapRejectReason::NoLoot);
    // 2. Empty dead corpse with no nearby Area Loot immediately reports EmptyCorpse (1493).
    CHECK(explorationUxEvaluateCorpseTap(false, true, false, false) == TapRejectReason::EmptyCorpse);
    // 3. Empty dead corpse WITH nearby Area Loot proceeds to walk & open Area Loot.
    CHECK(explorationUxEvaluateCorpseTap(false, true, false, true) == TapRejectReason::None);
    // 4. Loot-bearing corpse proceeds normally.
    CHECK(explorationUxEvaluateCorpseTap(false, true, true, false) == TapRejectReason::None);

    // Item & container tap feedback policy:
    // 1. Non-container item that cannot be picked up reports CannotPickUp (1495).
    CHECK(explorationUxEvaluateItemTap(false, false, false, false, false, false, false) == TapRejectReason::CannotPickUp);
    CHECK(explorationUxEvaluateItemTap(false, true, false, false, false, false, false) == TapRejectReason::None);
    // 2. Unscripted unlocked empty non-CarTrunk container without nearby Area Loot reports EmptyContainer (1494).
    CHECK(explorationUxEvaluateItemTap(true, false, false, false, false, false, false) == TapRejectReason::EmptyContainer);
    // 3. Locked, scripted, CarTrunk, loot-bearing, or Area-Loot-adjacent containers proceed to engine handler.
    CHECK(explorationUxEvaluateItemTap(true, false, true, false, false, false, false) == TapRejectReason::None);
    CHECK(explorationUxEvaluateItemTap(true, false, false, true, false, false, false) == TapRejectReason::None);
    CHECK(explorationUxEvaluateItemTap(true, false, false, false, true, false, false) == TapRejectReason::None);
    CHECK(explorationUxEvaluateItemTap(true, false, false, false, false, true, false) == TapRejectReason::None);
    CHECK(explorationUxEvaluateItemTap(true, false, false, false, false, false, true) == TapRejectReason::None);

    // Phase-2 Feature 1: Item Lock & Junk PID CSV mutual exclusion and Bottle Caps protection:
    {
        std::string locked;
        std::string junk;
        CHECK(handheldToggleItemLockLists(74, &locked, &junk) == true);
        CHECK(handheldCsvContainsPid(locked, 74));
        CHECK(!handheldCsvContainsPid(junk, 74));

        // Marking PID 74 as junk automatically unlocks it:
        CHECK(handheldToggleItemJunkLists(74, 41, &locked, &junk) == JunkToggleResult::Marked);
        CHECK(!handheldCsvContainsPid(locked, 74));
        CHECK(handheldCsvContainsPid(junk, 74));

        // Locking PID 74 again removes it from junk:
        CHECK(handheldToggleItemLockLists(74, &locked, &junk) == true);
        CHECK(handheldCsvContainsPid(locked, 74));
        CHECK(!handheldCsvContainsPid(junk, 74));

        // Bottle caps (PID 41) cannot be marked as junk:
        CHECK(handheldToggleItemJunkLists(41, 41, &locked, &junk) == JunkToggleResult::RejectedMoney);
        CHECK(!handheldCsvContainsPid(junk, 41));
    }

    // Phase-3 Guarded Item Lock sale/drop allowance policy:
    {
        // Unlocked PIDs allow all carried copies (and clamp negative counts to 0):
        CHECK(handheldAllowedLockedSaleCount(false, 5, 1) == 5);
        CHECK(handheldAllowedLockedSaleCount(false, 1, 0) == 1);
        CHECK(handheldAllowedLockedSaleCount(false, 0, 0) == 0);
        CHECK(handheldAllowedLockedSaleCount(false, -3, 0) == 0);

        // Locked 1 unequipped -> 0 (last copy protected):
        CHECK(handheldAllowedLockedSaleCount(true, 1, 0) == 0);
        // Locked 3 with 1 equipped -> 2 excess unequipped copies allowed:
        CHECK(handheldAllowedLockedSaleCount(true, 3, 1) == 2);
        // Locked 1 equipped -> 0:
        CHECK(handheldAllowedLockedSaleCount(true, 1, 1) == 0);
        // Locked 2 both hands equipped -> 0:
        CHECK(handheldAllowedLockedSaleCount(true, 2, 2) == 0);
        // Locked 3 both hands equipped -> 1 excess unequipped copy allowed:
        CHECK(handheldAllowedLockedSaleCount(true, 3, 2) == 1);
        // Locked 0 carried -> 0:
        CHECK(handheldAllowedLockedSaleCount(true, 0, 0) == 0);
    }

    // Phase-2 Feature 4: 3-Slot Loadout Presets serialization & parsing:
    {
        HandheldLoadoutSlot slots[3];
        handheldParseLoadoutPresets("", slots);
        CHECK(slots[0].isEmpty() && slots[1].isEmpty() && slots[2].isEmpty());

        slots[0] = { 232, 396, 40 };
        slots[1] = { 74, 0, 0 };
        slots[2] = { 17, 75, 308 };
        std::string encoded = handheldSerializeLoadoutPresets(slots);
        CHECK(encoded == "232,396,40|74,0,0|17,75,308");
        // Must contain no INI comment/control characters rejected by settingsValidateValue() or truncated by configParseLine().
        CHECK(encoded.find_first_of("#;\r\n") == std::string::npos);
        CHECK(encoded.find('\0') == std::string::npos);

        // Simulate configParseLine() truncation at first ';' / '#' followed by re-parsing.
        std::string iniLine = "loadout_presets=" + encoded + " ; trailing comment";
        size_t commentPos = iniLine.find(';');
        if (commentPos != std::string::npos) {
            iniLine.erase(commentPos);
        }
        size_t eqPos = iniLine.find('=');
        CHECK(eqPos != std::string::npos);
        std::string iniValue = iniLine.substr(eqPos + 1);
        while (!iniValue.empty() && iniValue.back() == ' ') {
            iniValue.pop_back();
        }
        CHECK(iniValue == encoded);

        HandheldLoadoutSlot parsed[3];
        handheldParseLoadoutPresets(iniValue, parsed);
        CHECK(parsed[0].armorPid == 232 && parsed[0].leftPid == 396 && parsed[0].rightPid == 40);
        CHECK(parsed[1].armorPid == 74 && parsed[1].leftPid == 0 && parsed[1].rightPid == 0);
        CHECK(parsed[2].armorPid == 17 && parsed[2].leftPid == 75 && parsed[2].rightPid == 308);

        // Legacy ';' separator and mixed ';'/'|' migration compatibility:
        HandheldLoadoutSlot legacyParsed[3];
        handheldParseLoadoutPresets("232,396,40;74,0,0;17,75,308", legacyParsed);
        CHECK(legacyParsed[0].armorPid == 232 && legacyParsed[0].leftPid == 396 && legacyParsed[0].rightPid == 40);
        CHECK(legacyParsed[1].armorPid == 74 && legacyParsed[1].leftPid == 0 && legacyParsed[1].rightPid == 0);
        CHECK(legacyParsed[2].armorPid == 17 && legacyParsed[2].leftPid == 75 && legacyParsed[2].rightPid == 308);
        CHECK(handheldSerializeLoadoutPresets(legacyParsed) == "232,396,40|74,0,0|17,75,308");

        HandheldLoadoutSlot mixedParsed[3];
        handheldParseLoadoutPresets("232,396,40;74,0,0|17,75,308", mixedParsed);
        CHECK(mixedParsed[0].armorPid == 232 && mixedParsed[1].armorPid == 74 && mixedParsed[2].armorPid == 17);

        // Negative PID values must clamp to 0 rather than wrapping via bitmask:
        HandheldLoadoutSlot negParsed[3];
        handheldParseLoadoutPresets("-1,10,-5|0,0,0|0,0,0", negParsed);
        CHECK(negParsed[0].armorPid == 0 && negParsed[0].leftPid == 10 && negParsed[0].rightPid == 0);
    }

    // Phase-2 Feature 5: Built-in ISO/IEC 18004 QR Code matrix generator:
    {
        int qrSize = 0;
        std::vector<std::uint8_t> qrModules;
        CHECK(handheldEncodeQrMatrix("http://192.168.1.108:18220/?k=654321", &qrSize, &qrModules));
        CHECK(qrSize == 29); // 36 bytes fits in Version 3 (29x29) ECC-L
        CHECK(qrModules.size() == static_cast<size_t>(qrSize * qrSize));
        // Verify 7x7 finder corners at top-left (0,0), top-right (size-7,0), bottom-left (0,size-7):
        auto at = [&](int x, int y) { return qrModules[static_cast<size_t>(y * qrSize + x)]; };
        CHECK(at(0, 0) == 1 && at(6, 0) == 1 && at(3, 3) == 1 && at(1, 1) == 0);
        CHECK(at(qrSize - 7, 0) == 1 && at(qrSize - 1, 0) == 1 && at(qrSize - 4, 3) == 1);
        CHECK(at(0, qrSize - 7) == 1 && at(0, qrSize - 1) == 1 && at(3, qrSize - 4) == 1);
        // Dark module at (8, size - 8):
        CHECK(at(8, qrSize - 8) == 1);
    }

    printf("exploration_ux_policy_test: ok\n");
    return EXIT_SUCCESS;
}
