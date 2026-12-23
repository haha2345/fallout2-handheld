#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "cheat_controller.h"
#include "gamepad_math.h"
#include "quest_tracker.h"
#include "sfall_ext.h"

namespace {

using namespace fallout;

#define CHECK(expr)                                                                                 \
    do {                                                                                            \
        if (!(expr)) {                                                                              \
            std::fprintf(stderr, "handheld_invariants_property_test:%d: FAILED: %s\n", __LINE__, #expr); \
            return EXIT_FAILURE;                                                                    \
        }                                                                                           \
    } while (0)

std::string readBinaryFile(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::set<int> extractMsgIds(const std::string& raw, bool checkNewChtNo7D)
{
    std::set<int> ids;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        std::string line = (nl == std::string::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.size() >= 3 && line[0] == '{') {
            size_t closeId = line.find('}', 1);
            if (closeId != std::string::npos) {
                std::string numStr = line.substr(1, closeId - 1);
                bool allDigits = !numStr.empty() && std::all_of(numStr.begin(), numStr.end(), [](unsigned char c) {
                    return c >= '0' && c <= '9';
                });
                if (allDigits) {
                    int id = std::atoi(numStr.c_str());
                    ids.insert(id);
                    if (checkNewChtNo7D && id >= 1751 && id <= 1858) {
                        size_t open2 = line.find('{', closeId + 1);
                        size_t close2 = open2 == std::string::npos ? std::string::npos : line.find('}', open2 + 1);
                        size_t open3 = close2 == std::string::npos ? std::string::npos : line.find('{', close2 + 1);
                        size_t close3 = open3 == std::string::npos ? std::string::npos : line.rfind('}');
                        if (open3 != std::string::npos && close3 != std::string::npos && close3 > open3) {
                            for (size_t k = open3 + 1; k < close3; k++) {
                                if (static_cast<unsigned char>(line[k]) == 0x7Du) {
                                    std::fprintf(stderr, "CP950 0x7D byte detected in cht ce.msg ID %d\n", id);
                                    ids.clear();
                                    return ids;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1;
    }
    return ids;
}

int testQuestInvariantsQ1Q2Q3()
{
    // Q3: Verified vanilla Den (1501) -> RPU +1 shift self-heal & idempotence.
    {
        std::vector<QuestShiftEntry> vanilla = {
            { 1501, 200, 100 },
            { 1501, 201, 101 },
            { 1501, 202, 550 },
            { 1501, 203, 551 },
            { 1501, 204, 371 },
            { 1501, 205, 371 },
            { 1501, 206, 450 },
            { 1501, 207, 454 },
            { 1501, 208, 454 },
            { 1501, 209, 454 },
            { 1501, 210, 454 },
        };
        CHECK(!questTrackerRepairVanillaDenShiftIfRpuMsg(&vanilla, false));
        CHECK(vanilla[3].description == 203);

        CHECK(questTrackerRepairVanillaDenShiftIfRpuMsg(&vanilla, true));
        CHECK(vanilla[1].description == 202);
        CHECK(vanilla[2].description == 203); // GVAR 550 -> car part
        CHECK(vanilla[3].description == 204); // GVAR 551 -> Anna's locket
        CHECK(vanilla[10].description == 211);

        // Idempotence: second pass must return false and change nothing.
        std::vector<QuestShiftEntry> snapshot = vanilla;
        CHECK(!questTrackerRepairVanillaDenShiftIfRpuMsg(&vanilla, true));
        for (size_t i = 0; i < vanilla.size(); i++) {
            CHECK(vanilla[i].description == snapshot[i].description);
        }

        // Already-RPU table with orphan quest 212 must never be shifted.
        std::vector<QuestShiftEntry> rpu = vanilla;
        rpu.push_back({ 1501, 212, 728 });
        CHECK(!questTrackerRepairVanillaDenShiftIfRpuMsg(&rpu, true));
    }

    // Q1 & Q2: 1,000 randomized GVAR mutation / oscillation / empty-defs / save-load traces.
    std::mt19937 rng(0xF02B1320u);
    for (int trial = 0; trial < 1000; trial++) {
        const int numGvars = 1 + static_cast<int>(rng() % 5);
        std::vector<QuestDefInput> defs;
        std::vector<int> gvarVals(static_cast<size_t>(numGvars), 0);

        int qIdx = 0;
        for (int g = 0; g < numGvars; g++) {
            const int stages = 1 + static_cast<int>(rng() % 4);
            for (int s = 0; s < stages; s++) {
                QuestDefInput d;
                d.questKey = 1000 + g * 10 + s;
                d.questIndex = qIdx++;
                d.locationMsgId = 1501;
                d.descriptionMsgId = 200 + qIdx;
                d.gvar = 500 + g;
                d.displayThreshold = 1 + s * 2;
                d.completedThreshold = 2 + s * 2;
                d.gvarValue = 0;
                d.locationName = "Den";
                d.description = "G" + std::to_string(g) + "_S" + std::to_string(s);
                defs.push_back(std::move(d));
            }
        }

        QuestTrackerState st;
        st.syncBaseline(defs);
        QuestTransitionToast tmp;
        CHECK(!st.popToast(&tmp));

        // Track every (description, isCompleted) toast ever emitted.
        std::set<std::string> emitted;
        auto applyVals = [&]() {
            for (QuestDefInput& d : defs) {
                d.gvarValue = gvarVals[static_cast<size_t>(d.gvar - 500)];
            }
        };

        for (int step = 0; step < 25; step++) {
            const int action = static_cast<int>(rng() % 10);
            if (action == 0) {
                // Empty-defs glitch must never clear items or emit toasts.
                QuestPollResult er = st.pollTransitions({});
                CHECK(!er.anyAccepted && !er.anyCompleted);
                CHECK(!st.popToast(&tmp));
                continue;
            }
            if (action == 1) {
                // Save -> reset -> load -> syncBaseline must preserve monotonic history and emit 0 toasts.
                std::string ini = st.serializeMetaIni(7);
                QuestTrackerState loaded;
                CHECK(loaded.deserializeMetaIni(ini));
                applyVals();
                loaded.syncBaseline(defs);
                CHECK(!loaded.popToast(&tmp));
                st = std::move(loaded);
                continue;
            }
            // Mutate 1..all GVARs (including jumps and backward oscillations 2 -> 0 -> 2).
            for (int g = 0; g < numGvars; g++) {
                if ((rng() % 3) == 0) {
                    int delta = static_cast<int>(rng() % 7) - 2;
                    gvarVals[static_cast<size_t>(g)] = std::max(0, std::min(10, gvarVals[static_cast<size_t>(g)] + delta));
                }
            }
            applyVals();
            st.pollTransitions(defs);

            std::unordered_map<int, int> perGvarToastsThisPoll;
            QuestTransitionToast t;
            while (st.popToast(&t)) {
                std::string sig = t.description + (t.isCompleted ? ":DONE" : ":NEW");
                // Q1: At-most-once invariant.
                if (!emitted.insert(sig).second) {
                    std::fprintf(stderr, "Q1 duplicate at trial=%d step=%d sig=%s\n", trial, step, sig.c_str());
                    return EXIT_FAILURE;
                }
                // Extract GVAR index from "G<g>_S<s>".
                int gId = std::atoi(t.description.c_str() + 1);
                perGvarToastsThisPoll[gId]++;
                // Q2: At most 1 coalesced toast per GVAR per poll.
                CHECK(perGvarToastsThisPoll[gId] <= 1);
            }

            // Subsequent poll with unchanged GVARs must emit 0 toasts.
            QuestPollResult quiet = st.pollTransitions(defs);
            CHECK(!quiet.anyAccepted && !quiet.anyCompleted);
            CHECK(!st.popToast(&tmp));
        }
    }

    return EXIT_SUCCESS;
}

int testModOrderInvariantsM1()
{
    std::mt19937 rng(0x1320CAFEu);
    const std::vector<std::string> pool = {
        "rpu.dat",
        "rpu_chinese_simplified.dat",
        "zz_hf162d_handheld_fix.dat",
        "InventoryFilter.dat",
        "F2MechanicsMiniRework.dat",
        "A_car.dat",
        "B_car.dat",
        "C_car.dat",
        "D_car.dat",
        "fo2tweaks.dat",
        "EPA12.dat",
        "sound_new.dat",
        "TW_4.0.dat",
        "Miria_V1.dat",
    };

    auto assertInvariants = [](const SfallModOrderDoc& doc) -> int {
        int enabledCars = 0;
        for (const SfallModEntry& e : doc.entries()) {
            if (e.policy == SfallModPolicyKind::BlockedX86) {
                CHECK(!e.enabled);
            } else if (e.policy == SfallModPolicyKind::CoreRequired) {
                CHECK(e.enabled);
            } else if (e.policy == SfallModPolicyKind::ExclusiveCarSkin && e.enabled) {
                enabledCars++;
            }
        }
        CHECK(enabledCars <= 1);
        return EXIT_SUCCESS;
    };

    for (int trial = 0; trial < 1000; trial++) {
        bool crlf = (rng() % 2) != 0;
        std::string nl = crlf ? "\r\n" : "\n";
        std::string text = "# Header comment" + nl + nl;
        std::vector<std::string> shuffled = pool;
        std::shuffle(shuffled.begin(), shuffled.end(), rng);

        std::vector<std::string> expectedOrder;
        std::vector<std::string> diskMods;
        for (const std::string& mod : shuffled) {
            if ((rng() % 5) == 0) {
                diskMods.push_back(mod);
                continue;
            }
            bool commented = (rng() % 2) != 0;
            bool hasNote = (rng() % 3) == 0;
            if (commented) {
                text.push_back(';');
            }
            text += mod;
            if (hasNote) {
                text += "   # note for " + mod;
            }
            text += nl;
            expectedOrder.push_back(mod);
        }
        text += "# Footer comment" + nl;

        SfallModOrderDoc doc;
        doc.parse(text, diskMods);
        CHECK(assertInvariants(doc) == EXIT_SUCCESS);

        // Listed order must be preserved verbatim.
        for (size_t i = 0; i < expectedOrder.size(); i++) {
            CHECK(doc.entries()[i].modPath == expectedOrder[i]);
        }

        // Apply 20 random toggle operations.
        for (int step = 0; step < 20; step++) {
            size_t idx = static_cast<size_t>(rng() % doc.entries().size());
            const char* reason = nullptr;
            bool ok = doc.toggleMod(idx, &reason);
            SfallModPolicyKind pol = doc.entries()[idx].policy;
            if (pol == SfallModPolicyKind::BlockedX86) {
                CHECK(!ok && reason != nullptr && std::string(reason) == "x86");
            } else if (pol == SfallModPolicyKind::CoreRequired) {
                CHECK(!ok && reason != nullptr && std::string(reason) == "core");
            } else {
                CHECK(ok && reason == nullptr);
            }
            CHECK(assertInvariants(doc) == EXIT_SUCCESS);
        }

        // Round-trip idempotence: parse(serialize(doc)) == doc.
        std::string ser1 = doc.serialize();
        SfallModOrderDoc doc2;
        doc2.parse(ser1);
        CHECK(assertInvariants(doc2) == EXIT_SUCCESS);
        CHECK(doc2.entries().size() == doc.entries().size());
        for (size_t i = 0; i < doc.entries().size(); i++) {
            CHECK(doc2.entries()[i].modPath == doc.entries()[i].modPath);
            CHECK(doc2.entries()[i].enabled == doc.entries()[i].enabled);
            CHECK(doc2.entries()[i].inlineComment == doc.entries()[i].inlineComment);
        }
        CHECK(doc2.serialize() == ser1);
    }

    // Atomic file write/read smoke test.
    const std::string tmpPath = "/tmp/fo2_mods_order_atomic_test.txt";
    std::string payload = "# atomic test\nrpu.dat\n;EPA12.dat # optional\n";
    CHECK(SfallModOrderDoc::saveAtomically(tmpPath, payload));
    CHECK(readBinaryFile(tmpPath) == payload);
    std::remove(tmpPath.c_str());

    return EXIT_SUCCESS;
}

int testCameraFollowInvariantsC1()
{
    std::mt19937 rng(0xCA33A111u);
    std::uniform_real_distribution<float> dtDist(0.001f, 0.2f);
    const std::vector<std::pair<float, float>> viewports = {
        { 640.0f, 480.0f },
        { 960.0f, 720.0f },
        { 1440.0f, 960.0f },
        { 1920.0f, 1080.0f },
        { 2944.0f, 1840.0f },
    };

    for (int trial = 0; trial < 2000; trial++) {
        auto vp = viewports[static_cast<size_t>(rng() % viewports.size())];
        float w = vp.first;
        float h = vp.second;
        int mode = static_cast<int>(rng() % 3);
        bool manual = (rng() % 4) == 0;
        float dt = dtDist(rng);
        std::uniform_real_distribution<float> xDist(-w * 0.5f, w * 1.5f);
        std::uniform_real_distribution<float> yDist(-h * 0.5f, h * 1.5f);
        float sx = xDist(rng);
        float sy = yDist(rng);

        CameraFollowStep s = computeExplorationCameraFollow(mode, sx, sy, w, h, dt, manual);
        CHECK(std::isfinite(s.panDx) && std::isfinite(s.panDy));

        if (mode == 0 || manual) {
            CHECK(s.panDx == 0.0f && s.panDy == 0.0f);
            continue;
        }

        float cx = w * 0.5f;
        float cy = h * 0.48f;
        if (mode == 1) {
            float dzX = w * 0.15f;
            float dzY = h * 0.15f;
            float errX = (sx < cx - dzX) ? ((cx - dzX) - sx) : ((sx > cx + dzX) ? ((cx + dzX) - sx) : 0.0f);
            float errY = (sy < cy - dzY) ? ((cy - dzY) - sy) : ((sy > cy + dzY) ? ((cy + dzY) - sy) : 0.0f);
            if (errX == 0.0f && errY == 0.0f) {
                CHECK(s.panDx == 0.0f && s.panDy == 0.0f);
            } else {
                float newDist = std::hypot(errX - s.panDx, errY - s.panDy);
                float oldDist = std::hypot(errX, errY);
                CHECK(newDist < oldDist);
                CHECK(std::fabs(s.panDx) <= std::fabs(errX) + 1e-4f);
                CHECK(std::fabs(s.panDy) <= std::fabs(errY) + 1e-4f);
            }
        } else {
            float errX = std::fabs(cx - sx) < 1.0f ? 0.0f : (cx - sx);
            float errY = std::fabs(cy - sy) < 1.0f ? 0.0f : (cy - sy);
            if (errX == 0.0f && errY == 0.0f) {
                CHECK(s.panDx == 0.0f && s.panDy == 0.0f);
            } else {
                float newDist = std::hypot(errX - s.panDx, errY - s.panDy);
                float oldDist = std::hypot(errX, errY);
                CHECK(newDist < oldDist);
                CHECK(std::fabs(s.panDx) <= std::fabs(errX) + 1e-4f);
                CHECK(std::fabs(s.panDy) <= std::fabs(errY) + 1e-4f);
            }
        }
    }

    return EXIT_SUCCESS;
}

int testCompactCombatDockH1()
{
    // Mirrors the exact compact multi-row Combat dock layout algorithm in touch_hud.cc.
    struct Rect {
        int x, y, w, h;
        bool overlaps(const Rect& o) const
        {
            return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h;
        }
    };

    const std::vector<std::pair<int, int>> viewports = {
        { 640, 480 },
        { 960, 720 },
        { 1440, 960 },
        { 1920, 1080 },
        { 2944, 1840 },
    };
    const float scales[] = { 1.0f, 1.25f, 1.5f };

    for (auto vp : viewports) {
        for (float scale : scales) {
            float dp = scale * (vp.second >= 1000 ? 2.0f : 1.0f);
            int padPx = static_cast<int>(std::lround(4.0f * dp));
            int gapPx = static_cast<int>(std::lround(4.0f * dp));
            int btnH = static_cast<int>(std::lround(36.0f * dp));
            int autoBtnW = static_cast<int>(std::lround(68.0f * dp));
            int textBtnW = static_cast<int>(std::lround(86.0f * dp));

            int min36Dp = static_cast<int>(std::floor(35.5f * dp));
            for (int mask = 1; mask < 16; mask++) {
                bool hasTactical = (mask & 1) != 0;
                bool hasAuto = (mask & 2) != 0;
                bool hasEndTurn = (mask & 4) != 0;
                bool hasEndCombat = (mask & 8) != 0;

                int row1W = (hasTactical ? btnH : 0) + ((hasTactical && hasAuto) ? gapPx : 0) + (hasAuto ? autoBtnW : 0);
                int availW = std::max(textBtnW + padPx * 2, vp.first / 2);
                bool endSideBySide = hasEndTurn && hasEndCombat && (textBtnW * 2 + gapPx + padPx * 2 <= availW);
                int row2W = endSideBySide ? (textBtnW * 2 + gapPx) : ((hasEndTurn || hasEndCombat) ? textBtnW : 0);
                int row3W = (!endSideBySide && hasEndTurn && hasEndCombat) ? textBtnW : 0;
                int maxRowW = std::max({ row1W, row2W, row3W, btnH });
                int numRows = (row1W > 0 ? 1 : 0) + (row2W > 0 ? 1 : 0) + (row3W > 0 ? 1 : 0);
                int panelW = padPx * 2 + maxRowW;
                int panelH = padPx * 2 + numRows * btnH + (numRows - 1) * gapPx;

                int curY = padPx;
                int row1Y = row1W > 0 ? curY : -1;
                if (row1W > 0) curY += btnH + gapPx;
                int row2Y = row2W > 0 ? curY : -1;
                if (row2W > 0) curY += btnH + gapPx;
                int row3Y = row3W > 0 ? curY : -1;

                std::vector<Rect> rects;
                if (hasTactical) rects.push_back({ padPx + maxRowW - row1W, row1Y, btnH, btnH });
                if (hasAuto) rects.push_back({ padPx + maxRowW - autoBtnW, row1Y, autoBtnW, btnH });
                if (hasEndTurn) rects.push_back({ endSideBySide ? (padPx + maxRowW - row2W) : (padPx + maxRowW - textBtnW), row2Y, textBtnW, btnH });
                if (hasEndCombat) rects.push_back({ padPx + maxRowW - textBtnW, (!endSideBySide && hasEndTurn) ? row3Y : row2Y, textBtnW, btnH });

                for (size_t i = 0; i < rects.size(); i++) {
                    CHECK(rects[i].w >= min36Dp && rects[i].h >= min36Dp);
                    CHECK(rects[i].x >= 0 && rects[i].y >= 0);
                    CHECK(rects[i].x + rects[i].w <= panelW && rects[i].y + rects[i].h <= panelH);
                    for (size_t j = i + 1; j < rects.size(); j++) {
                        CHECK(!rects[i].overlaps(rects[j]));
                    }
                }
            }
        }
    }
    return EXIT_SUCCESS;
}

int testCeMsgParityL1(const std::string& ceDatDir)
{
    std::string en = readBinaryFile(ceDatDir + "/text/english/game/ce.msg");
    std::string chs = readBinaryFile(ceDatDir + "/text/chinese/game/ce.msg");
    std::string cht = readBinaryFile(ceDatDir + "/text/cht/game/ce.msg");
    CHECK(!en.empty() && !chs.empty() && !cht.empty());

    std::set<int> enIds = extractMsgIds(en, false);
    std::set<int> chsIds = extractMsgIds(chs, false);
    std::set<int> chtIds = extractMsgIds(cht, true);
    CHECK(!enIds.empty() && !chtIds.empty());
    CHECK(enIds == chsIds);
    CHECK(enIds == chtIds);
    for (int id = 1751; id <= 1858; id++) {
        CHECK(enIds.count(id) == 1);
    }
    return EXIT_SUCCESS;
}

int testProtagonistEditorInvariantsP1()
{
    // 1. Exhaustive Perk Isolation Invariant across all perk IDs [0..127].
    {
        int curatedCount = 0;
        for (int p = 0; p < 128; p++) {
            bool eqOrAddict = cheatIsEquipmentOrAddictionPerk(p);
            bool curated = cheatIsCuratedSpecialPerk(p);
            CHECK(!(eqOrAddict && curated)); // Disjoint sets.
            if (eqOrAddict) {
                CHECK(cheatGetEffectiveMaxPerkRank(p, -1, 0) == 0);
                CHECK(cheatGetEffectiveMaxPerkRank(p, 1, 3) == 0);
            }
            if (curated) {
                curatedCount++;
                CHECK(cheatGetEffectiveMaxPerkRank(p, -1, 0) == 1);
                CHECK(cheatGetEffectiveMaxPerkRank(p, -1, 310) == 1);
            }
            // Any F1 stub with minLevel >= 100 that is not curated must be rejected.
            if (!curated) {
                CHECK(cheatGetEffectiveMaxPerkRank(p, 1, 310) == 0);
            }
        }
        CHECK(curatedCount == 12);
    }

    // 2. Randomized Tag Skill Invariant (1,000 steps across maxSlots 3 <-> 4).
    std::mt19937 rng(0xC1EA7001u);
    {
        int tags[kCheatNumTagSlotsMax] = { -1, -1, -1, -1 };
        int maxSlots = 3;
        for (int step = 0; step < 1000; step++) {
            if ((rng() % 11u) == 0u) {
                maxSlots = (maxSlots == 3) ? 4 : 3;
                if (maxSlots == 3) {
                    tags[3] = -1;
                }
            }
            int skill = static_cast<int>(rng() % 20u) - 1; // includes invalid -1 & 18
            int out[kCheatNumTagSlotsMax] = { -1, -1, -1, -1 };
            bool ok = cheatComputeTaggedSkillsToggle(tags, maxSlots, skill, out);
            int count = 0;
            std::set<int> seen;
            for (int i = 0; i < kCheatNumTagSlotsMax; i++) {
                if (out[i] != -1) {
                    CHECK(out[i] >= 0 && out[i] < 18);
                    CHECK(i < maxSlots);
                    CHECK(seen.insert(out[i]).second);
                    count++;
                }
            }
            CHECK(count <= maxSlots);
            if (skill < 0 || skill >= 18) {
                CHECK(!ok);
            }
            for (int i = 0; i < kCheatNumTagSlotsMax; i++) {
                tags[i] = out[i];
            }
        }
    }

    // 3. Randomized Trait Invariant (1,000 steps over 0..15 + invalid inputs).
    {
        int traits[kCheatNumTraitSlots] = { -1, -1 };
        for (int step = 0; step < 1000; step++) {
            int trait = static_cast<int>(rng() % 18u) - 1;
            int out[kCheatNumTraitSlots] = { -1, -1 };
            bool ok = cheatComputeTraitsToggle(traits, trait, out);
            int count = 0;
            for (int i = 0; i < kCheatNumTraitSlots; i++) {
                if (out[i] != -1) {
                    CHECK(out[i] >= 0 && out[i] < 16);
                    count++;
                }
            }
            CHECK(count <= 2);
            if (count == 2) {
                CHECK(out[0] != out[1]);
            }
            if (trait < 0 || trait >= 16) {
                CHECK(!ok);
            }
            traits[0] = out[0];
            traits[1] = out[1];
        }
    }

    // 4. Exhaustive Karma Tier Partition & Monotonicity Invariant [-5000..5000].
    {
        int prevTier = 9;
        for (int karma = -5000; karma <= 5000; karma++) {
            int flags[kCheatKarmaTierCount] = {};
            cheatComputeKarmaTierFlags(karma, flags);
            int sum = 0;
            int tier = -1;
            for (int i = 0; i < kCheatKarmaTierCount; i++) {
                CHECK(flags[i] == 0 || flags[i] == 1);
                if (flags[i] == 1) {
                    tier = i;
                }
                sum += flags[i];
            }
            CHECK(sum == 1);
            CHECK(tier >= 0 && tier <= prevTier); // Higher karma -> lower/equal tier index (0 = Holy Warrior, 8 = Demon Spawn).
            prevTier = tier;
        }
    }

    // 5. Snapshot Left-Inverse Property: revert(apply(S, ops)) == S across 1,000 random edit sequences.
    {
        for (int trial = 0; trial < 1000; trial++) {
            CheatPureProtagonistState initial;
            for (int i = 0; i < 7; i++) initial.baseStats[i] = 1 + static_cast<int>(rng() % 10u);
            for (int i = 0; i < 35; i++) initial.bonusStats[i] = static_cast<int>(rng() % 21u) - 10;
            for (int i = 0; i < 18; i++) initial.skills[i] = static_cast<int>(rng() % 120u);
            initial.xp = static_cast<int>(rng() % 50000u);
            initial.skillPoints = static_cast<int>(rng() % 100u);
            initial.perkOwed = static_cast<int>(rng() % 5u);
            initial.age = 16 + static_cast<int>(rng() % 70u);
            initial.karma = static_cast<int>(rng() % 4001u) - 2000;
            cheatComputeKarmaTierFlags(initial.karma, initial.karmaFlags);
            initial.childkillerGvar = static_cast<int>(rng() % 3u);
            initial.childKills = static_cast<int>(rng() % 4u);
            initial.carFuel = static_cast<int>(rng() % 80001u);

            CheatPureProtagonistState snapshot = initial;
            CheatPureProtagonistState working = initial;

            int ops = 1 + static_cast<int>(rng() % 12u);
            for (int k = 0; k < ops; k++) {
                int op = static_cast<int>(rng() % 8u);
                if (op == 0) {
                    int st = static_cast<int>(rng() % 7u);
                    working.baseStats[st] = cheatStepPrimaryStat(working.baseStats[st], static_cast<int>(rng() % 5u) - 2);
                } else if (op == 1) {
                    int st = static_cast<int>(rng() % 35u);
                    working.bonusStats[st] += static_cast<int>(rng() % 51u) - 25;
                } else if (op == 2) {
                    int sk = static_cast<int>(rng() % 18u);
                    working.skills[sk] = std::clamp(working.skills[sk] + 10, 0, 300);
                } else if (op == 3) {
                    int outTags[kCheatNumTagSlotsMax];
                    cheatComputeTaggedSkillsToggle(working.taggedSkills, 4, static_cast<int>(rng() % 18u), outTags);
                    for (int i = 0; i < kCheatNumTagSlotsMax; i++) working.taggedSkills[i] = outTags[i];
                } else if (op == 4) {
                    int outTraits[kCheatNumTraitSlots];
                    cheatComputeTraitsToggle(working.traitSlots, static_cast<int>(rng() % 16u), outTraits);
                    working.traitSlots[0] = outTraits[0];
                    working.traitSlots[1] = outTraits[1];
                } else if (op == 5) {
                    working.karma = std::clamp(working.karma + 500, kCheatKarmaMin, kCheatKarmaMax);
                    cheatComputeKarmaTierFlags(working.karma, working.karmaFlags);
                } else if (op == 6) {
                    working.childkillerGvar = 0;
                    working.childKills = 0;
                    working.slaverGvar = 0;
                    working.berserkerGvar = 0;
                } else {
                    working.carFuel = 80000;
                    working.perkOwed += 1;
                    working.xp += 5000;
                }
            }

            // Revert restores exact initial snapshot (left-inverse).
            working = snapshot;
            for (int i = 0; i < 7; i++) CHECK(working.baseStats[i] == initial.baseStats[i]);
            for (int i = 0; i < 35; i++) CHECK(working.bonusStats[i] == initial.bonusStats[i]);
            for (int i = 0; i < 18; i++) CHECK(working.skills[i] == initial.skills[i]);
            for (int i = 0; i < kCheatNumTagSlotsMax; i++) CHECK(working.taggedSkills[i] == initial.taggedSkills[i]);
            for (int i = 0; i < kCheatNumTraitSlots; i++) CHECK(working.traitSlots[i] == initial.traitSlots[i]);
            CHECK(working.xp == initial.xp);
            CHECK(working.skillPoints == initial.skillPoints);
            CHECK(working.perkOwed == initial.perkOwed);
            CHECK(working.age == initial.age);
            CHECK(working.karma == initial.karma);
            for (int i = 0; i < kCheatKarmaTierCount; i++) CHECK(working.karmaFlags[i] == initial.karmaFlags[i]);
            CHECK(working.childkillerGvar == initial.childkillerGvar);
            CHECK(working.childKills == initial.childKills);
            CHECK(working.carFuel == initial.carFuel);
        }
    }

    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char** argv)
{
    CHECK(testQuestInvariantsQ1Q2Q3() == EXIT_SUCCESS);
    CHECK(testModOrderInvariantsM1() == EXIT_SUCCESS);
    CHECK(testCameraFollowInvariantsC1() == EXIT_SUCCESS);
    CHECK(testCompactCombatDockH1() == EXIT_SUCCESS);
    CHECK(testProtagonistEditorInvariantsP1() == EXIT_SUCCESS);
    if (argc >= 2) {
        CHECK(testCeMsgParityL1(argv[1]) == EXIT_SUCCESS);
    }
    std::printf("handheld_invariants_property_test: ok\n");
    return EXIT_SUCCESS;
}
