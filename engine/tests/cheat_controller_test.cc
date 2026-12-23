#include "cheat_controller.h"

#include <cstdio>
#include <cstdlib>

namespace {

using namespace fallout;

#define CHECK(expr)                                                                             \
    do {                                                                                        \
        if (!(expr)) {                                                                          \
            std::fprintf(stderr, "cheat_controller_test:%d: FAILED: %s\n", __LINE__, #expr);    \
            return EXIT_FAILURE;                                                                \
        }                                                                                       \
    } while (0)

CheatWorldContext validWorldContext()
{
    CheatWorldContext ctx;
    ctx.gameLoaded = true;
    ctx.hasDude = true;
    ctx.dudeIsCritter = true;
    ctx.dudeDeadOrKo = false;
    ctx.loadingGame = false;
    ctx.moviePlaying = false;
    ctx.quitting = false;
    ctx.modalBlocking = false;
    ctx.inventoryOrDialogBlocking = false;
    return ctx;
}

} // namespace

int main()
{
    // 1. SPECIAL clamping [1, 10].
    {
        CHECK(cheatClampPrimaryStat(0) == 1);
        CHECK(cheatClampPrimaryStat(-5) == 1);
        CHECK(cheatClampPrimaryStat(1) == 1);
        CHECK(cheatClampPrimaryStat(7) == 7);
        CHECK(cheatClampPrimaryStat(10) == 10);
        CHECK(cheatClampPrimaryStat(15) == 10);

        CHECK(cheatStepPrimaryStat(1, -1) == 1);
        CHECK(cheatStepPrimaryStat(1, 1) == 2);
        CHECK(cheatStepPrimaryStat(10, 1) == 10);
        CHECK(cheatStepPrimaryStat(10, -1) == 9);
    }

    // 2. World mutation invariant guards.
    {
        CheatWorldContext base = validWorldContext();
        CHECK(cheatEvaluateCanMutateWorld(base));

        CheatWorldContext bad = base;
        bad.gameLoaded = false;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.hasDude = false;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.dudeIsCritter = false;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.dudeDeadOrKo = true;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.loadingGame = true;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.moviePlaying = true;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.quitting = true;
        CHECK(!cheatEvaluateCanMutateWorld(bad));

        bad = base;
        bad.modalBlocking = true;
        CHECK(!cheatEvaluateCanMutateWorld(bad));
    }

    // 3. Mid-barter / mid-dialog / mid-inventory guard vs config-only toggles.
    {
        CheatWorldContext ctx = validWorldContext();
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AddCaps, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::SpawnItemPack, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::FullHealUncripple, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::SetSustainToggle, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ResetAllSustain, ctx));

        ctx.inventoryOrDialogBlocking = true;
        CHECK(cheatEvaluateCanMutateWorld(ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::AddCaps, ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::SpawnItemPack, ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::AdjustSpecial, ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::FullHealUncripple, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::SetSustainToggle, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ResetAllSustain, ctx));

        ctx.gameLoaded = false;
        ctx.hasDude = false;
        ctx.inventoryOrDialogBlocking = false;
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::AddExperience, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::SetSustainToggle, ctx));

        ctx.quitting = true;
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::SetSustainToggle, ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::None, validWorldContext()));
    }

    // 4. Deferred CheatCommand queue FIFO ordering & bounds.
    {
        cheatControllerClearPending();
        CHECK(cheatControllerQueueSize() == 0);
        CHECK(!cheatControllerEnqueue({ CheatCommandType::None, 0, 0 }));
        CHECK(cheatControllerQueueSize() == 0);

        CHECK(cheatControllerEnqueue({ CheatCommandType::AddCaps, 1000, 0 }));
        CHECK(cheatControllerEnqueue({ CheatCommandType::AdjustSpecial, 5, 1 }));
        CHECK(cheatControllerEnqueue({ CheatCommandType::SetSustainToggle, 2, 1 }));
        CHECK(cheatControllerQueueSize() == 3);

        CheatCommand out;
        CHECK(cheatControllerPopPending(&out));
        CHECK(out.type == CheatCommandType::AddCaps && out.paramA == 1000);
        CHECK(cheatControllerPopPending(&out));
        CHECK(out.type == CheatCommandType::AdjustSpecial && out.paramA == 5 && out.paramB == 1);
        CHECK(cheatControllerPopPending(&out));
        CHECK(out.type == CheatCommandType::SetSustainToggle && out.paramA == 2 && out.paramB == 1);
        CHECK(!cheatControllerPopPending(&out));
        CHECK(cheatControllerQueueSize() == 0);

        for (size_t i = 0; i < kCheatMaxQueueSize; i++) {
            CHECK(cheatControllerEnqueue({ CheatCommandType::AddCaps, 1000, 0 }));
        }
        CHECK(cheatControllerQueueSize() == kCheatMaxQueueSize);
        CHECK(!cheatControllerEnqueue({ CheatCommandType::AddCaps, 1000, 0 }));

        cheatControllerClearPending();
        CHECK(cheatControllerQueueSize() == 0);
    }

    // 5. Curated item pack PIDs and quantities.
    {
        for (int p = 0; p < static_cast<int>(CheatItemPack::Count); p++) {
            size_t count = 0;
            const CheatItemSpec* specs = cheatGetItemPackSpecs(static_cast<CheatItemPack>(p), &count);
            CHECK(specs != nullptr);
            CHECK(count > 0);
            for (size_t i = 0; i < count; i++) {
                CHECK(specs[i].pid > 0);
                CHECK(specs[i].quantity > 0);
            }
        }
        size_t badCount = 99;
        CHECK(cheatGetItemPackSpecs(CheatItemPack::Count, &badCount) == nullptr);
        CHECK(badCount == 0);
    }

    // 6. New Project 1 pure commands, single items, derived stats, and perk isolation.
    {
        CheatWorldContext ctx = validWorldContext();
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::CureAllAddictions, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustPerkOwed, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustAge, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ToggleGender, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::RechargeCarFuel, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::MaxAllSpecial, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustDerivedBonus, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ResetDerivedBonuses, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustSkillValue, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ApplySkillPreset, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ToggleTagSkill, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustPerkRank, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ToggleTrait, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustKarma, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::ClearInfamy, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::AdjustCurrentTownRep, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::RefillHeldWeaponAndSpawnAmmo, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::SpawnSingleItem, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::RevertSessionSnapshot, ctx));

        ctx.inventoryOrDialogBlocking = true;
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::AdjustDerivedBonus, ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::AdjustPerkRank, ctx));
        CHECK(!cheatEvaluateCommandAllowed(CheatCommandType::RevertSessionSnapshot, ctx));
        CHECK(cheatEvaluateCommandAllowed(CheatCommandType::SetSustainToggle, ctx));

        size_t singleCount = 0;
        const CheatSingleItemSpec* singles = cheatGetEndgameSingleItems(&singleCount);
        CHECK(singles != nullptr && singleCount == 8);
        for (size_t i = 0; i < singleCount; i++) {
            CHECK(singles[i].pid > 0);
            CHECK(singles[i].fallbackName != nullptr && singles[i].fallbackName[0] != '\0');
        }

        size_t derivedCount = 0;
        const CheatDerivedStatSpec* derived = cheatGetEditableDerivedStats(&derivedCount);
        CHECK(derived != nullptr && derivedCount == 11);
        for (size_t i = 0; i < derivedCount; i++) {
            CHECK(derived[i].statId >= 0 && derived[i].statId < 35);
            CHECK(derived[i].stepSmall > 0 && derived[i].stepLarge >= derived[i].stepSmall);
            CHECK(derived[i].minEffective < derived[i].maxEffective);
        }

        // Perk safety isolation: equipment, addiction, debuff, and F1 stubs must be non-editable.
        CHECK(cheatIsEquipmentOrAddictionPerk(53)); // Nuka Cola Addiction
        CHECK(cheatIsEquipmentOrAddictionPerk(62)); // Powered Armor
        CHECK(cheatIsEquipmentOrAddictionPerk(70)); // Jet Addiction
        CHECK(cheatIsEquipmentOrAddictionPerk(72)); // Armor Charisma
        CHECK(cheatIsEquipmentOrAddictionPerk(117)); // Weapon Enhanced Knockout
        CHECK(cheatGetEffectiveMaxPerkRank(62, -1, 0) == 0);
        CHECK(cheatGetEffectiveMaxPerkRank(70, -1, 0) == 0);
        CHECK(cheatGetEffectiveMaxPerkRank(27, 1, 310) == 0); // Mental Block F1 stub
        CHECK(cheatGetEffectiveMaxPerkRank(74, -1, 0) == 1);  // Dermal Impact Armor (curated)
        CHECK(cheatGetEffectiveMaxPerkRank(26, 2, 12) == 2);  // Action Boy (standard)

        // Default caliber ammo resolver sanity.
        CHECK(cheatResolveDefaultAmmoPidForCaliber(0) == -1);
        CHECK(cheatResolveDefaultAmmoPidForCaliber(15) == 359); // 2mm EC
        CHECK(cheatResolveDefaultAmmoPidForCaliber(5) == 34);   // .223 FMJ
        CHECK(cheatResolveDefaultAmmoPidForCaliber(3) == 38);   // SEC
        CHECK(cheatResolveDefaultAmmoPidForCaliber(4) == 39);   // MFC
        CHECK(cheatResolveDefaultAmmoPidForCaliber(999) == -1);
    }

    std::printf("cheat_controller_test: all checks passed\n");
    return EXIT_SUCCESS;
}
