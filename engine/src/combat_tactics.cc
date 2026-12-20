#include "combat_tactics.h"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "actions.h"
#include "animation.h"
#include "art.h"
#include "cheat_controller.h"
#include "combat.h"
#include "combat_tactics_logic.h"
#include "critter.h"
#include "game.h"
#include "game_commands.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "ground_lines.h"
#include "input.h"
#include "interface.h"
#include "inventory.h"
#include "item.h"
#include "map.h"
#include "map_hints.h"
#include "mui_draw.h"
#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_radial.h"
#include "mui_screens.h"
#include "mui_skin.h"
#include "object.h"
#include "party_member.h"
#include "player_commands.h"
#include "proto_types.h"
#include "settings.h"
#include "stat.h"
#include "svga.h"
#include "tile.h"
#include "touch.h"
#include "touch_controls.h"
#include "touch_hud.h"
#include "window_manager.h"
#include "world_view.h"

namespace fallout {

namespace {

    constexpr std::uint32_t kEndTurnHoldMs = 350u;
    constexpr std::uint32_t kCombatRadialHoldMs = 300u;
    constexpr std::uint32_t kAutoStepCooldownMs = 180u;
    constexpr int kMaxPathRotations = 2000;
    constexpr int kBfsFallbackMaxSteps = 12;

    int quickMedApCost()
    {
        return isInCombat() ? inventoryGetInvenApCost() : 0;
    }

    // Medical item proto IDs supported in the Quick Meds Belt (REQ-CMB-08).
    constexpr ItemProtoTypeId kProtoAntidote = static_cast<ItemProtoTypeId>(49);
    constexpr ItemProtoTypeId kProtoRadX = static_cast<ItemProtoTypeId>(109);

    // Approach & Attack state machine.
    struct ApproachState {
        bool active = false;
        Object* target = nullptr;
        int destTile = -1;
        bool uncalled = false;
    };

    ApproachState gApproach;

    // Phase-2 Feature 2: Combat Pure-Movement Undo state snapshot.
    struct MoveUndoSnapshot {
        bool valid = false;
        int originTile = -1;
        Rotation originRot = ROTATION_NW;
        int originAp = 0;
        int originFreeMove = 0;
        int originHp = 0;
        int originPoison = 0;
        int originRad = 0;
        int originDamageFlags = 0;
        Map mapId = MAP_INVALID;
        MapElevation elevation = static_cast<MapElevation>(0);
        Object* originArmor = nullptr;
        Object* originLeft = nullptr;
        Object* originRight = nullptr;
        int originLeftAmmo = -1;
        int originRightAmmo = -1;
        int originInvLen = 0;
        int originInvWeight = 0;
        int originInvQty = 0;
        size_t originCombatantCount = 0;
    };

    MoveUndoSnapshot gMoveUndo;
    bool gMoveUndoRequested = false;

    // Active combatants and verified hostile teams synced from combat.cc.
    std::unordered_set<Object*> gActiveCombatants;
    std::unordered_set<int> gHostileTeams;

    // Gamepad edge / combo tracking inside _combat_input().
    bool gPrevRtDown = false;
    bool gLbRbComboActive = false;
    bool gLbRbEndTurnFired = false;
    bool gLbHoldRadialFired = false;
    bool gRbHoldRadialFired = false;
    bool gHasLastAutoStep = false;
    std::uint32_t gLastAutoStepMs = 0;
    int gAutoConsecutiveAttackFailures = 0;

    int countInventoryTotalQuantity(const Object* obj, int depth = 0)
    {
        if (obj == nullptr || depth > 4) {
            return 0;
        }
        int total = 0;
        const Inventory& inv = obj->data.inventory;
        for (int i = 0; i < inv.length; i++) {
            const InventoryItem& entry = inv.items[i];
            if (entry.item == nullptr || entry.quantity <= 0) {
                continue;
            }
            total += entry.quantity;
            if (itemGetType(entry.item) == ITEM_TYPE_CONTAINER) {
                total += countInventoryTotalQuantity(entry.item, depth + 1);
            }
        }
        return total;
    }

    bool objectExistsAtElevation(Object* object)
    {
        if (object == nullptr) {
            return false;
        }
        for (Object* cand = objectFindFirstAtElevation(gElevation); cand != nullptr; cand = objectFindNextAtElevation()) {
            if (cand == object) {
                return true;
            }
        }
        return false;
    }

    bool isLivingCritter(Object* object)
    {
        return object != nullptr
            && FrmId(object).objectType() == OBJ_TYPE_CRITTER
            && object->elevation == gElevation
            && (object->flags & OBJECT_HIDDEN) == OBJECT_NONE
            && !critterIsDead(object)
            && (object->data.critter.combat.results & DAM_DEAD) == DAM_NONE;
    }

    bool isFriendlyUnit(Object* critter)
    {
        if (critter == nullptr || gDude == nullptr) {
            return false;
        }
        if (critter == gDude || objectIsPartyMember(critter)) {
            return true;
        }
        return critter->data.critter.combat.team == gDude->data.critter.combat.team;
    }

    bool isVisibleEnemy(Object* critter)
    {
        if (!combatTacticsIsEnemy(critter)) {
            return false;
        }

        int perceptionRange = std::max(critterGetStat(gDude, STAT_PERCEPTION) * 5, 22);
        if (objectGetDistanceBetween(gDude, critter) <= perceptionRange) {
            return true;
        }

        if ((critter->outline & OUTLINE_TYPE_MAX) != OUTLINE_TYPE_NONE) {
            return true;
        }

        return !_combat_is_shot_blocked(gDude, gDude->tile, critter->tile, critter, nullptr);
    }

    bool tileHasClearShot(int fromTile, Object* target, int weaponRange, bool needsClearLof)
    {
        if (!tileIsValid(fromTile) || target == nullptr || fromTile == target->tile) {
            return false;
        }
        if (_obj_blocking_at(gDude, fromTile, gDude->elevation) != nullptr) {
            return false;
        }
        if (objectGetDistanceBetweenTiles(gDude, fromTile, target, target->tile) > weaponRange) {
            return false;
        }
        if (needsClearLof && _combat_is_shot_blocked(gDude, fromTile, target->tile, target, nullptr)) {
            return false;
        }
        return true;
    }

    bool findShootingTile(Object* target, int weaponRange, bool needsClearLof, int maxSteps, int* outTile, int* outSteps)
    {
        if (gDude == nullptr || target == nullptr || maxSteps <= 0) {
            return false;
        }

        // 1. Walk along the shortest A* path toward target first.
        std::vector<unsigned char> rotations(kMaxPathRotations, 0);
        int pathLen = _make_path(gDude, gDude->tile, target->tile, rotations.data(), 0);
        if (pathLen > 0) {
            int curTile = gDude->tile;
            int limit = std::min(pathLen, maxSteps);
            for (int step = 1; step <= limit; step++) {
                curTile = tileGetTileInDirection(curTile, static_cast<Rotation>(rotations[step - 1]), 1);
                if (!tileIsValid(curTile) || curTile == target->tile) {
                    break;
                }
                if (tileHasClearShot(curTile, target, weaponRange, needsClearLof)) {
                    int verifiedSteps = _make_path(gDude, gDude->tile, curTile, nullptr, 1);
                    if (verifiedSteps > 0 && verifiedSteps <= maxSteps) {
                        *outTile = curTile;
                        *outSteps = verifiedSteps;
                        return true;
                    }
                }
            }
        }

        // 2. BFS fallback for sidestepping pillars, doorways, or teammates blocking LOF.
        int bfsLimit = std::min(maxSteps, kBfsFallbackMaxSteps);
        std::unordered_map<int, int> distances;
        std::deque<int> queue;
        distances[gDude->tile] = 0;
        queue.push_back(gDude->tile);

        while (!queue.empty()) {
            int tile = queue.front();
            queue.pop_front();
            int dist = distances[tile];
            if (dist >= bfsLimit) {
                continue;
            }

            for (int r = 0; r < ROTATION_COUNT; r++) {
                int next = tileGetTileInDirection(tile, static_cast<Rotation>(r), 1);
                if (!tileIsValid(next) || distances.count(next) != 0) {
                    continue;
                }
                if (_obj_blocking_at(gDude, next, gDude->elevation) != nullptr) {
                    continue;
                }
                distances[next] = dist + 1;
                if (tileHasClearShot(next, target, weaponRange, needsClearLof)) {
                    int verifiedSteps = _make_path(gDude, gDude->tile, next, nullptr, 1);
                    if (verifiedSteps > 0 && verifiedSteps <= maxSteps) {
                        *outTile = next;
                        *outSteps = verifiedSteps;
                        return true;
                    }
                }
                queue.push_back(next);
            }
        }

        return false;
    }

    // Cached read-only preview state to avoid re-running A*/BFS every frame when nothing moved.
    struct ApproachPreviewCache {
        Object* target = nullptr;
        int mapId = -1;
        int elevation = -1;
        int dudeTile = -1;
        int targetTile = -1;
        int ap = -1;
        int freeMove = -1;
        HitMode hitMode = HIT_MODE_INVALID;
        bool aiming = false;
        Object* weapon = nullptr;
        int weaponPid = -1;
        AttackType attackType = ATTACK_TYPE_INVALID;
        int weaponRange = -1;
        bool valid = false;
        ApproachPreview preview;
        std::vector<int> pathTiles;
    };

    ApproachPreviewCache gApproachPreviewCache;

    bool computeApproachPlan(Object* target, ApproachPreview* outPreview, std::vector<int>* outPathTiles, CombatBadShot* outBadShot)
    {
        if (outPreview != nullptr) {
            *outPreview = ApproachPreview {};
        }
        if (outPathTiles != nullptr) {
            outPathTiles->clear();
        }
        if (outBadShot != nullptr) {
            *outBadShot = COMBAT_BAD_SHOT_OK;
        }
        if (target == nullptr || gDude == nullptr || !isInCombat() || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0) {
            return false;
        }

        HitMode hitMode;
        bool aiming;
        if (interfaceGetCurrentHitMode(&hitMode, &aiming) == -1) {
            return false;
        }

        CombatBadShot rc = _combat_check_bad_shot(gDude, target, hitMode, aiming);
        if (outBadShot != nullptr) {
            *outBadShot = rc;
        }
        if (rc != COMBAT_BAD_SHOT_OUT_OF_RANGE && rc != COMBAT_BAD_SHOT_AIM_BLOCKED) {
            return false;
        }

        int attackAp = weaponGetActionPointCost(gDude, hitMode, aiming);
        if (gDude->data.critter.combat.ap < attackAp) {
            return false;
        }

        int stepCost = critterGetMovementPointCostAdjustedForCrippledLegs(gDude, 1);
        int maxSteps = combatTacticsCalcMaxApproachSteps(gDude->data.critter.combat.ap, attackAp, _combat_free_move, stepCost);
        if (maxSteps <= 0) {
            return false;
        }

        int weaponRange = weaponGetRange(gDude, hitMode);
        Object* weapon = critterGetWeaponForHitMode(gDude, hitMode);
        AttackType attackType = weaponGetAttackTypeForHitMode(weapon, hitMode);
        bool needsClearLof = (attackType == ATTACK_TYPE_RANGED || attackType == ATTACK_TYPE_THROW || weaponRange > 1);

        int shootTile = -1;
        int shootSteps = 0;
        if (!findShootingTile(target, weaponRange, needsClearLof, maxSteps, &shootTile, &shootSteps)) {
            return false;
        }

        if (outPathTiles != nullptr) {
            std::vector<unsigned char> rotations(kMaxPathRotations, 0);
            int pathLen = _make_path(gDude, gDude->tile, shootTile, rotations.data(), 1);
            outPathTiles->push_back(gDude->tile);
            if (pathLen > 0) {
                int cur = gDude->tile;
                for (int i = 0; i < pathLen; i++) {
                    cur = tileGetTileInDirection(cur, static_cast<Rotation>(rotations[i]), 1);
                    if (!tileIsValid(cur)) {
                        break;
                    }
                    outPathTiles->push_back(cur);
                }
            } else {
                outPathTiles->push_back(shootTile);
            }
        }

        if (outPreview != nullptr) {
            int moveAp = std::max(0, critterGetMovementPointCostAdjustedForCrippledLegs(gDude, shootSteps) - _combat_free_move);
            outPreview->valid = true;
            outPreview->moveTile = shootTile;
            outPreview->moveAp = moveAp;
            outPreview->attackAp = attackAp;
            outPreview->totalAp = moveAp + attackAp;
            HitLocation hitLoc = aiming ? HIT_LOCATION_TORSO : HIT_LOCATION_UNCALLED;
            outPreview->hitChance = std::clamp(_determine_to_hit_from_tile(gDude, shootTile, target, hitLoc, hitMode), 0, 95);
        }
        return true;
    }

    const ApproachPreviewCache& getCachedApproachPreview(Object* target)
    {
        HitMode hitMode = HIT_MODE_INVALID;
        bool aiming = false;
        bool hasHitMode = (interfaceGetCurrentHitMode(&hitMode, &aiming) != -1);
        int mapId = mapGetCurrentMap();
        int elevation = gElevation;
        int ap = gDude != nullptr ? gDude->data.critter.combat.ap : -1;
        int dudeTile = gDude != nullptr ? gDude->tile : -1;
        int targetTile = target != nullptr ? target->tile : -1;
        Object* weapon = (gDude != nullptr && hasHitMode) ? critterGetWeaponForHitMode(gDude, hitMode) : nullptr;
        int weaponPid = weapon != nullptr ? weapon->pid : -1;
        AttackType attackType = hasHitMode ? weaponGetAttackTypeForHitMode(weapon, hitMode) : ATTACK_TYPE_INVALID;
        int weaponRange = (gDude != nullptr && hasHitMode) ? weaponGetRange(gDude, hitMode) : -1;

        if (gApproachPreviewCache.target == target
            && gApproachPreviewCache.mapId == mapId
            && gApproachPreviewCache.elevation == elevation
            && gApproachPreviewCache.dudeTile == dudeTile
            && gApproachPreviewCache.targetTile == targetTile
            && gApproachPreviewCache.ap == ap
            && gApproachPreviewCache.freeMove == _combat_free_move
            && gApproachPreviewCache.hitMode == hitMode
            && gApproachPreviewCache.aiming == aiming
            && gApproachPreviewCache.weapon == weapon
            && gApproachPreviewCache.weaponPid == weaponPid
            && gApproachPreviewCache.attackType == attackType
            && gApproachPreviewCache.weaponRange == weaponRange) {
            return gApproachPreviewCache;
        }

        gApproachPreviewCache = ApproachPreviewCache {};
        gApproachPreviewCache.target = target;
        gApproachPreviewCache.mapId = mapId;
        gApproachPreviewCache.elevation = elevation;
        gApproachPreviewCache.dudeTile = dudeTile;
        gApproachPreviewCache.targetTile = targetTile;
        gApproachPreviewCache.ap = ap;
        gApproachPreviewCache.freeMove = _combat_free_move;
        gApproachPreviewCache.hitMode = hitMode;
        gApproachPreviewCache.aiming = aiming;
        gApproachPreviewCache.weapon = weapon;
        gApproachPreviewCache.weaponPid = weaponPid;
        gApproachPreviewCache.attackType = attackType;
        gApproachPreviewCache.weaponRange = weaponRange;
        gApproachPreviewCache.valid = computeApproachPlan(target, &gApproachPreviewCache.preview, &gApproachPreviewCache.pathTiles, nullptr);
        return gApproachPreviewCache;
    }

    // Attempts approach-and-attack. Returns true if an attack or approach move started.
    bool startApproachAndAttack(Object* target, bool quietOnFailure, bool* outAttackFailed = nullptr)
    {
        if (outAttackFailed != nullptr) {
            *outAttackFailed = false;
        }
        if (target == nullptr || gDude == nullptr) {
            return false;
        }

        if (!isInCombat()) {
            combatTacticsCancel();
            if (!quietOnFailure) {
                _combat_attack_this(target);
            }
            return true;
        }

        if ((gCombatState & COMBAT_STATE_PLAYER_TURN) == 0) {
            return false;
        }

        if (gApproach.active && gApproach.target == target && animationIsBusy(gDude) != 0) {
            return true;
        }

        ApproachPreview preview;
        CombatBadShot rc = COMBAT_BAD_SHOT_OK;
        if (computeApproachPlan(target, &preview, nullptr, &rc)) {
            int shootSteps = _make_path(gDude, gDude->tile, preview.moveTile, nullptr, 1);
            if (shootSteps > 0) {
                combatTacticsCancel();
                reg_anim_clear(gDude);
                reg_anim_begin(ANIMATION_REQUEST_RESERVED);
                if (animationRegisterRunToTile(gDude, preview.moveTile, gDude->elevation, shootSteps, 0) == -1 || reg_anim_end() == -1) {
                    return false;
                }

                gApproach.active = true;
                gApproach.target = target;
                gApproach.destTile = preview.moveTile;
                gApproach.uncalled = quietOnFailure;
                mapHintsSetAttackTarget(target);
                mapHintsSetDestination(preview.moveTile);
                return true;
            }
        }

        if (rc == COMBAT_BAD_SHOT_OK) {
            combatTacticsCancel();
            if (quietOnFailure) {
                HitMode hitMode = HIT_MODE_INVALID;
                bool aiming = false;
                if (interfaceGetCurrentHitMode(&hitMode, &aiming) == -1) {
                    if (outAttackFailed != nullptr) {
                        *outAttackFailed = true;
                    }
                    return false;
                }
                int apBefore = gDude->data.critter.combat.ap;
                int freeBefore = _combat_free_move;
                int attackRc = _combat_attack(gDude, target, hitMode, HIT_LOCATION_UNCALLED);
                bool progressed = (attackRc != -1)
                    && (gDude->data.critter.combat.ap < apBefore
                        || _combat_free_move < freeBefore
                        || animationIsBusy(gDude) != 0
                        || !isInCombat()
                        || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0);
                if (!progressed) {
                    if (outAttackFailed != nullptr) {
                        *outAttackFailed = true;
                    }
                    return false;
                }
            } else {
                _combat_attack_this(target);
            }
            return true;
        }

        combatTacticsCancel();
        if (!quietOnFailure) {
            _combat_attack_this(target);
        }
        return false;
    }

    Object* findBestEnemyForStyle(int style)
    {
        if (gDude == nullptr) {
            return nullptr;
        }

        Object* best = nullptr;
        int bestScore = 999999;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (!combatTacticsIsEnemy(obj)) {
                continue;
            }
            int dist = objectGetDistanceBetween(gDude, obj);
            int score = dist * 10;
            if (style == 1) { // Aggressive: prioritize finishable low-HP targets close by
                int enemyHp = std::max(critterGetHitPoints(obj), 0);
                score = dist * 6 + std::min(enemyHp, 120);
            }
            if (score < bestScore) {
                bestScore = score;
                best = obj;
            }
        }
        return best;
    }

    Object* findNearestLivingEnemy()
    {
        return findBestEnemyForStyle(0);
    }

    struct SprayRayTrace {
        std::vector<int> tiles;
        int stopTile = -1;
        bool hitsFriendly = false;
    };
    SprayRayTrace traceSprayRayFrom(int startTile, int endTile, Object* lockedTarget, std::vector<Object*>* outFriendlyCritters);
    SprayRayTrace traceSprayRay(int endTile, Object* lockedTarget, std::vector<Object*>* outFriendlyCritters);

    void collectBlastTiles(int blastCenterTile, int blastRadius, std::unordered_set<int>* outTiles)
    {
        if (outTiles == nullptr) {
            return;
        }
        outTiles->clear();
        if (gDude == nullptr || !tileIsValid(blastCenterTile) || blastRadius <= 0) {
            return;
        }
        std::unordered_map<int, int> dists;
        std::deque<int> queue;
        dists[blastCenterTile] = 0;
        queue.push_back(blastCenterTile);
        outTiles->insert(blastCenterTile);

        while (!queue.empty()) {
            int t = queue.front();
            queue.pop_front();
            int d = dists[t];
            if (d >= blastRadius) {
                continue;
            }
            for (int r = 0; r < ROTATION_COUNT; r++) {
                int n = tileGetTileInDirection(t, static_cast<Rotation>(r), 1);
                if (!tileIsValid(n) || dists.count(n) != 0) {
                    continue;
                }
                dists[n] = d + 1;
                queue.push_back(n);
                if (!_combat_is_shot_blocked(gDude, n, blastCenterTile, nullptr, nullptr)) {
                    outTiles->insert(n);
                }
            }
        }
    }

    bool burstHitsFriendlyFromTile(int fromTile, Object* target, HitMode burstMode)
    {
        if (gDude == nullptr || target == nullptr || target->elevation != gElevation || !tileIsValid(fromTile)) {
            return false;
        }
        int range = weaponGetRange(gDude, burstMode);
        int centerEnd = _tile_num_beyond(fromTile, target->tile, range);
        int centerRefTile = objectGetDistanceBetweenTiles(gDude, fromTile, target, target->tile) <= 3
            ? _tile_num_beyond(fromTile, target->tile, 3)
            : target->tile;
        Rotation backRot = tileGetRotationTo(centerRefTile, fromTile);
        int leftRef = tileGetTileInDirection(centerRefTile, (backRot + 1) % ROTATION_COUNT, 1);
        int rightRef = tileGetTileInDirection(centerRefTile, (backRot + 5) % ROTATION_COUNT, 1);
        std::vector<Object*> friendlyRisks;
        traceSprayRayFrom(fromTile, centerEnd, target, &friendlyRisks);
        traceSprayRayFrom(fromTile, _tile_num_beyond(fromTile, leftRef, range), target, &friendlyRisks);
        traceSprayRayFrom(fromTile, _tile_num_beyond(fromTile, rightRef, range), target, &friendlyRisks);
        return !friendlyRisks.empty();
    }

    bool blastHitsFriendlyFromTile(int shooterTile, Object* target, HitMode mode)
    {
        if (gDude == nullptr || target == nullptr || target->elevation != gElevation || !tileIsValid(target->tile)) {
            return false;
        }
        Object* weapon = critterGetWeaponForHitMode(gDude, mode);
        if (weapon == nullptr) {
            return false;
        }
        int blastRadius = weaponGetDamageRadius(weapon, mode);
        if (blastRadius <= 0) {
            return false;
        }

        std::unordered_set<int> blastTiles;
        collectBlastTiles(target->tile, blastRadius, &blastTiles);
        if (blastTiles.count(gDude->tile) != 0 || (tileIsValid(shooterTile) && blastTiles.count(shooterTile) != 0)) {
            return true;
        }

        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (obj == target || !isLivingCritter(obj) || combatTacticsIsEnemy(obj)) {
                continue;
            }
            if (blastTiles.count(obj->tile) != 0) {
                return true;
            }
        }
        return false;
    }

    bool attackModeHasFriendlyFireRisk(int fromTile, Object* target, HitMode mode)
    {
        if (gDude == nullptr || target == nullptr || mode == HIT_MODE_INVALID) {
            return false;
        }
        Object* weapon = critterGetWeaponForHitMode(gDude, mode);
        if (weapon == nullptr) {
            return false;
        }
        AnimationType anim = weaponGetAnimationForHitMode(weapon, mode);
        if ((anim == ANIM_FIRE_BURST || anim == ANIM_FIRE_CONTINUOUS)
            && burstHitsFriendlyFromTile(fromTile, target, mode)) {
            return true;
        }
        if (weaponGetDamageRadius(weapon, mode) > 0
            && blastHitsFriendlyFromTile(fromTile, target, mode)) {
            return true;
        }
        return false;
    }

    bool tryAutoUseHealingItem()
    {
        if (gDude == nullptr || !isInCombat()) {
            return false;
        }
        int medApCost = quickMedApCost();
        if (gDude->data.critter.combat.ap < medApCost) {
            return false;
        }
        static const std::array<ProtoId, 3> kHealPids = {
            ProtoId(ItemProtoTypeId::Stimpak),
            ProtoId(ItemProtoTypeId::SuperStimpak),
            ProtoId(ItemProtoTypeId::HealingPowder),
        };
        for (const ProtoId& pid : kHealPids) {
            Object* item = objectGetCarriedObjectByProtoId(gDude, pid);
            if (item != nullptr && objectGetCarriedQuantityByProtoId(gDude, pid) > 0) {
                if (_action_use_an_item_on_object(gDude, gDude, item) != -1) {
                    combatTacticsInvalidateMoveUndo();
                    gDude->data.critter.combat.ap = std::max(gDude->data.critter.combat.ap - medApCost, 0);
                    interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
                    muiNotify(muiText(1565, "Auto-Combat used Stimpak"), MuiNoticeKind::Log);
                    return true;
                }
            }
        }
        return false;
    }

    // Hex geometry helpers for world-space tactical overlays.
    bool tileCenter3(int tile, int* x, int* y)
    {
        int worldX;
        int worldY;
        if (!tileIsValid(tile) || tileToScreenXY(tile, &worldX, &worldY) != 0) {
            return false;
        }
        *x = (worldX + 16) * 3;
        *y = (worldY + 8) * 3;
        return true;
    }

    bool tileCorners3(int tile, std::array<SDL_Point, ROTATION_COUNT>* corners)
    {
        int centerX;
        int centerY;
        if (!tileCenter3(tile, &centerX, &centerY)) {
            return false;
        }

        std::array<SDL_Point, ROTATION_COUNT> neighbours;
        for (int r = 0; r < ROTATION_COUNT; r++) {
            int nt = tileGetTileInDirection(tile, static_cast<Rotation>(r), 1);
            if (!tileCenter3(nt, &(neighbours[r].x), &(neighbours[r].y))) {
                return false;
            }
        }

        for (int r = 0; r < ROTATION_COUNT; r++) {
            const SDL_Point& next = neighbours[(r + 1) % ROTATION_COUNT];
            (*corners)[r] = {
                (centerX + neighbours[r].x + next.x) / 3,
                (centerY + neighbours[r].y + next.y) / 3,
            };
        }
        return true;
    }

    SDL_FPoint cornerPoint(const SDL_Point& corner)
    {
        return { corner.x / 3.0f + 0.5f, corner.y / 3.0f + 0.5f };
    }

    SDL_FPoint tileWorldCenter(int tile)
    {
        int wx = 0;
        int wy = 0;
        tileToScreenXY(tile, &wx, &wy);
        return { static_cast<float>(wx + 16), static_cast<float>(wy + 8) };
    }

    long long cornerKey(const SDL_Point& corner)
    {
        return (static_cast<long long>(corner.x) << 32) ^ static_cast<unsigned int>(corner.y);
    }

    void addHexTileHighlight(int tile, MuiColor fillColor, MuiColor strokeColor, float strokeWidth)
    {
        std::array<SDL_Point, ROTATION_COUNT> corners;
        if (!tileCorners3(tile, &corners)) {
            return;
        }
        std::vector<SDL_FPoint> poly;
        poly.reserve(ROTATION_COUNT);
        for (const SDL_Point& c : corners) {
            poly.push_back(cornerPoint(c));
        }
        if (fillColor.a > 0) {
            groundLinesAddFill(poly, fillColor);
        }
        if (strokeColor.a > 0 && strokeWidth > 0.0f) {
            groundLinesAddPath(poly, true, strokeWidth, strokeColor);
        }
    }

    void addAreaPerimeterLoops(const std::unordered_set<int>& tiles, float width, MuiColor color)
    {
        struct DirectedEdge {
            SDL_Point from;
            SDL_Point to;
            long long toKey;
            bool used = false;
        };

        std::vector<DirectedEdge> edges;
        std::unordered_map<long long, std::vector<size_t>> outgoing;
        std::array<SDL_Point, ROTATION_COUNT> corners;

        for (int tile : tiles) {
            if (!tileCorners3(tile, &corners)) {
                continue;
            }
            for (int r = 0; r < ROTATION_COUNT; r++) {
                const SDL_Point& from = corners[(r + ROTATION_COUNT - 1) % ROTATION_COUNT];
                const SDL_Point& to = corners[r];
                int neighbour = tileGetTileInDirection(tile, static_cast<Rotation>(r), 1);
                if (tiles.count(neighbour) == 0) {
                    long long fromKey = cornerKey(from);
                    long long toKey = cornerKey(to);
                    size_t edgeIdx = edges.size();
                    edges.push_back({ from, to, toKey, false });
                    outgoing[fromKey].push_back(edgeIdx);
                }
            }
        }

        for (size_t startIdx = 0; startIdx < edges.size(); startIdx++) {
            if (edges[startIdx].used) {
                continue;
            }

            std::vector<SDL_FPoint> loop;
            long long startKey = cornerKey(edges[startIdx].from);
            size_t curEdgeIdx = startIdx;
            bool closed = false;

            while (true) {
                DirectedEdge& e = edges[curEdgeIdx];
                e.used = true;
                loop.push_back(cornerPoint(e.from));
                if (e.toKey == startKey) {
                    closed = true;
                    break;
                }

                auto it = outgoing.find(e.toKey);
                if (it == outgoing.end()) {
                    loop.push_back(cornerPoint(e.to));
                    break;
                }

                size_t nextEdgeIdx = edges.size();
                const auto& candidates = it->second;
                if (candidates.size() == 1) {
                    if (!edges[candidates[0]].used) {
                        nextEdgeIdx = candidates[0];
                    }
                } else {
                    // Pinched vertex with multiple outgoing edges: keep the sharpest clockwise
                    // turn (largest atan2 in screen-space Y-down coords) to separate touching
                    // loops without dropping edges or drawing spurious closing diagonals.
                    int inDx = e.to.x - e.from.x;
                    int inDy = e.to.y - e.from.y;
                    double bestAngle = -1e9;
                    for (size_t candIdx : candidates) {
                        if (edges[candIdx].used) {
                            continue;
                        }
                        const DirectedEdge& cand = edges[candIdx];
                        int outDx = cand.to.x - cand.from.x;
                        int outDy = cand.to.y - cand.from.y;
                        double cross = static_cast<double>(inDx) * outDy - static_cast<double>(inDy) * outDx;
                        double dot = static_cast<double>(inDx) * outDx + static_cast<double>(inDy) * outDy;
                        double angle = std::atan2(cross, dot);
                        if (angle > bestAngle) {
                            bestAngle = angle;
                            nextEdgeIdx = candIdx;
                        }
                    }
                }

                if (nextEdgeIdx == edges.size()) {
                    loop.push_back(cornerPoint(e.to));
                    break;
                }
                curEdgeIdx = nextEdgeIdx;
            }

            if ((closed && loop.size() >= 3) || (!closed && loop.size() >= 2)) {
                groundLinesAddPath(loop, closed, width, color);
            }
        }
    }

    // Traces a single spray ray from [startTile] toward [endTile], recording
    // traversed tiles, stop tile, and any non-hostile critters in the line of fire.
    SprayRayTrace traceSprayRayFrom(int startTile, int endTile, Object* lockedTarget, std::vector<Object*>* outFriendlyCritters)
    {
        SprayRayTrace trace;
        if (gDude == nullptr || !tileIsValid(startTile) || !tileIsValid(endTile)) {
            return trace;
        }

        // Collect geometric tiles along the ray up to the first non-critter blocker.
        StraightPathNode nodes[200];
        int nodeCount = _make_straight_path_func(gDude, startTile, endTile, nodes, nullptr, 16, _obj_shoot_blocking_at);
        std::unordered_set<int> seenTiles;

        // First scan obstacles along the straight ray using the exact combat LOF function.
        int currTile = startTile;
        Object* obstacle = gDude;
        int hardStopTile = endTile;
        int stepsGuard = 0;
        while (obstacle != nullptr && tileIsValid(currTile) && currTile != endTile && ++stepsGuard <= 32) {
            _make_straight_path_func(gDude, currTile, endTile, nullptr, &obstacle, 32, _obj_shoot_blocking_at);
            if (obstacle == nullptr) {
                break;
            }
            if (FrmId(obstacle).objectType() != OBJ_TYPE_CRITTER) {
                hardStopTile = obstacle->tile;
                break;
            }
            if (obstacle != lockedTarget && isLivingCritter(obstacle) && !combatTacticsIsEnemy(obstacle)) {
                trace.hitsFriendly = true;
                if (outFriendlyCritters != nullptr
                    && std::find(outFriendlyCritters->begin(), outFriendlyCritters->end(), obstacle) == outFriendlyCritters->end()) {
                    outFriendlyCritters->push_back(obstacle);
                }
            }
            int nextTile = obstacle->tile;
            if ((obstacle->flags & OBJECT_MULTIHEX) != OBJECT_NONE && obstacle->tile != endTile) {
                Rotation rot = tileGetRotationTo(obstacle->tile, endTile);
                int candidate = tileGetTileInDirection(obstacle->tile, rot, 1);
                if (tileIsValid(candidate)) {
                    nextTile = candidate;
                }
            }
            if (!tileIsValid(nextTile) || nextTile == currTile) {
                break;
            }
            currTile = nextTile;
        }

        trace.stopTile = hardStopTile;
        int maxDist = tileDistanceBetween(startTile, hardStopTile);
        for (int i = 0; i < nodeCount; i++) {
            int t = nodes[i].tile;
            if (!tileIsValid(t) || t == startTile) {
                continue;
            }
            if (tileDistanceBetween(startTile, t) > maxDist) {
                break;
            }
            if (seenTiles.insert(t).second) {
                trace.tiles.push_back(t);
            }
            if (t == hardStopTile) {
                break;
            }
        }
        return trace;
    }

    SprayRayTrace traceSprayRay(int endTile, Object* lockedTarget, std::vector<Object*>* outFriendlyCritters)
    {
        if (gDude == nullptr) {
            return SprayRayTrace {};
        }
        return traceSprayRayFrom(gDude->tile, endTile, lockedTarget, outFriendlyCritters);
    }

    // Floating industrial-metal Quick Meds Belt modal (REQ-CMB-08).
    struct QuickMedEntry {
        Object* item = nullptr;
        int quantity = 0;
    };

    class QuickMedsScreen : public MuiScreen {
    public:
        std::vector<QuickMedEntry> entries;
        Object* chosenItem = nullptr;

        QuickMedsScreen()
        {
            modal = true;
        }

        void back() override
        {
            chosenItem = nullptr;
            finished = true;
        }

        void build(MuiContext& ui) override;
    };

    void QuickMedsScreen::build(MuiContext& ui)
    {
        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE || gDude == nullptr) {
            back();
            return;
        }

        if (ui.interactive() && muiFocusPollUiButton(MuiFocusAction::Back)) {
            back();
            return;
        }

        const MuiRect safe = ui.safeRect().inset(ui.dp(10.0f));
        const float dp = ui.pixelsPerDp;
        const float rowHeight = ui.dp(46.0f);
        const float rowGap = ui.dp(6.0f);
        const float headerHeight = ui.dp(30.0f);
        const float pad = ui.dp(12.0f);

        int visibleRows = std::min(static_cast<int>(entries.size()), 6);
        float panelW = std::min(safe.w, ui.dp(320.0f));
        float listH = visibleRows * rowHeight + std::max(visibleRows - 1, 0) * rowGap;
        float panelH = std::min(safe.h, pad + headerHeight + ui.dp(10.0f) + listH + pad);
        MuiRect panel = { safe.centerX() - panelW * 0.5f, safe.centerY() - panelH * 0.5f, panelW, panelH };

        if (ui.tappedOutside(panel)) {
            back();
            return;
        }

        ui.dim(false);
        std::u32string title = muiDecodeGameText(muiText(1329, "Quick Meds"));
        muiSkinDrawMetalPanel(panel, dp, true, true, title);
        ui.region(panel);

        MuiRect listArea = {
            panel.x + pad,
            panel.y + headerHeight + ui.dp(8.0f),
            panel.w - pad * 2.0f,
            panel.bottom() - pad - (panel.y + headerHeight + ui.dp(8.0f)),
        };

        float contentH = entries.size() * rowHeight + std::max(static_cast<int>(entries.size()) - 1, 0) * rowGap;
        float scrollOffset = ui.scroll("quickmeds.list", listArea, contentH);
        bool scrolling = ui.isScrolling("quickmeds.list");

        int medApCost = quickMedApCost();
        bool hasEnoughAp = !isInCombat() || gDude->data.critter.combat.ap >= medApCost;
        char apBuf[32];
        std::snprintf(apBuf, sizeof(apBuf), "%d AP", medApCost);
        std::u32string apText(apBuf, apBuf + std::strlen(apBuf));

        muiPushClip(listArea);
        for (size_t i = 0; i < entries.size(); i++) {
            float y = listArea.y - scrollOffset + static_cast<float>(i) * (rowHeight + rowGap);
            MuiRect row = { listArea.x, y, listArea.w, rowHeight };
            if (row.bottom() < listArea.y || row.y > listArea.bottom()) {
                continue;
            }

            std::string id = "quickmeds.list." + std::to_string(i);
            bool pressed = false;
            bool tapped = ui.touchable(id, row, &pressed);
            bool focused = muiFocusIsFocused(id);

            MuiButtonStyle style = hasEnoughAp ? MuiButtonStyle::AccentBorder : MuiButtonStyle::Danger;
            muiSkinDrawIndustrialButton(row, dp, U"", 0.0f, style, pressed, focused);

            Object* item = entries[i].item;
            MuiRect iconBox = { row.x + ui.dp(8.0f), row.y + ui.dp(5.0f), row.h - ui.dp(10.0f), row.h - ui.dp(10.0f) };
            int artW = 0;
            int artH = 0;
            SDL_Texture* tex = muiArtTexture(itemGetInventoryFrmId(item), 0, &artW, &artH);
            if (tex != nullptr && artW > 0 && artH > 0) {
                muiDrawTexture(tex, muiFitRect(iconBox, static_cast<float>(artW), static_cast<float>(artH)));
            }

            std::string qtyStr = std::to_string(entries[i].quantity);
            std::u32string countText = U"x" + std::u32string(qtyStr.begin(), qtyStr.end());
            float countW = muiTextWidth(countText, ui.dp(12.0f)) + ui.dp(8.0f);
            float apW = isInCombat() ? (muiTextWidth(apText, ui.dp(11.0f)) + ui.dp(12.0f)) : 0.0f;

            MuiRect apRect = { row.right() - ui.dp(8.0f) - apW, row.centerY() - ui.dp(10.0f), apW, ui.dp(20.0f) };
            MuiRect countRect = { (isInCombat() ? apRect.x : row.right()) - ui.dp(6.0f) - countW, row.y, countW, row.h };
            MuiRect nameRect = { iconBox.right() + ui.dp(8.0f), row.y, std::max(countRect.x - iconBox.right() - ui.dp(12.0f), ui.dp(40.0f)), row.h };

            std::u32string name = muiDecodeGameText(objectGetName(item));
            float nameSize = muiFitTextSize(name, nameRect.w, ui.dp(13.5f), ui.dp(10.0f));
            muiDrawTextAligned(name, nameRect, nameSize, focused ? kSkinAmber : muiRgb(0xE8ECD8), MuiAlign::Start, MuiAlign::Center);
            muiDrawTextAligned(countText, countRect, ui.dp(12.0f), kSkinCrtGreenBright, MuiAlign::End, MuiAlign::Center);

            if (isInCombat()) {
                muiFillRoundRect(apRect, ui.dp(3.0f), kSkinCrtBg);
                muiStrokeRoundRect(apRect, ui.dp(3.0f), ui.dp(1.0f), hasEnoughAp ? kSkinCrtGreen : kSkinDangerRed);
                muiDrawTextAligned(apText, apRect, ui.dp(10.5f), hasEnoughAp ? kSkinCrtGreenBright : kSkinDangerRed, MuiAlign::Center, MuiAlign::Center);
            }

            if (tapped && !scrolling) {
                if (!hasEnoughAp) {
                    muiSkinPlayButtonSound(false);
                    muiNotify(muiEncodeGameText(title + U": " + apText).c_str(), MuiNoticeKind::Warning);
                } else {
                    muiSkinPlayButtonSound(true);
                    chosenItem = item;
                    finished = true;
                }
            }
        }
        muiPopClip();

        // Register close dome button after the list so gamepad focus lands on the first med item.
        float closeSize = ui.dp(22.0f);
        MuiRect closeRect = { panel.right() - closeSize - ui.dp(8.0f), panel.y + ui.dp(5.0f), closeSize, closeSize };
        bool closePressed = false;
        if (ui.touchable("quickmeds.close", closeRect, &closePressed)) {
            muiSkinPlayButtonSound(false);
            back();
            return;
        }
        muiSkinDrawRedButton(closeRect, dp, U"X", ui.dp(10.0f), closePressed, false, muiFocusIsFocused("quickmeds.close"));
    }

} // namespace

void combatTacticsReset()
{
    gApproach = ApproachState {};
    gApproachPreviewCache = ApproachPreviewCache {};
    combatTacticsInvalidateMoveUndo();
    gActiveCombatants.clear();
    gHostileTeams.clear();
    settings.handheld.combat_auto = false;
    gPrevRtDown = false;
    gLbRbComboActive = false;
    gLbRbEndTurnFired = false;
    gLbHoldRadialFired = false;
    gRbHoldRadialFired = false;
    gHasLastAutoStep = false;
    gLastAutoStepMs = 0;
    gAutoConsecutiveAttackFailures = 0;
}

void combatTacticsSetCombatants(Object* const* combatants, int activeCount, int totalCount)
{
    gActiveCombatants.clear();
    gHostileTeams.clear();
    if (combatants == nullptr || activeCount <= 0) {
        return;
    }
    int limit = std::min(activeCount, totalCount);
    for (int i = 0; i < limit; i++) {
        Object* c = combatants[i];
        if (c == nullptr) {
            continue;
        }
        gActiveCombatants.insert(c);
        if (gDude == nullptr || FrmId(c).objectType() != OBJ_TYPE_CRITTER) {
            continue;
        }
        if (critterIsDead(c) || (c->data.critter.combat.results & DAM_DEAD) != DAM_NONE) {
            continue;
        }
        Object* who = c->data.critter.combat.whoHitMe;
        if (isFriendlyUnit(c)) {
            if (who != nullptr && FrmId(who).objectType() == OBJ_TYPE_CRITTER && !isFriendlyUnit(who)) {
                gHostileTeams.insert(who->data.critter.combat.team);
            }
        } else if (who != nullptr && isFriendlyUnit(who)) {
            gHostileTeams.insert(c->data.critter.combat.team);
        }
    }
}

bool combatTacticsIsEnemy(Object* critter)
{
    if (!isLivingCritter(critter) || gDude == nullptr) {
        return false;
    }
    if (isFriendlyUnit(critter)) {
        return false;
    }
    // Match combat.cc:3740 hostility rules: a different team alone (such as friendly
    // town guards or third-party patrols in the combatant list) is not hostile.
    Object* who = critter->data.critter.combat.whoHitMe;
    if (who != nullptr && isFriendlyUnit(who)) {
        return true;
    }
    if (gDude->data.critter.combat.whoHitMe == critter) {
        return true;
    }
    if (!gActiveCombatants.empty()) {
        return gActiveCombatants.count(critter) != 0
            && gHostileTeams.count(critter->data.critter.combat.team) != 0;
    }
    return false;
}

void combatTacticsAttack(Object* target)
{
    combatTacticsInvalidateMoveUndo();
    startApproachAndAttack(target, false);
}

bool combatTacticsPreviewApproach(Object* target, ApproachPreview* outPreview)
{
    return computeApproachPlan(target, outPreview, nullptr, nullptr);
}

void combatTacticsCancel()
{
    if (gApproach.active) {
        if (gDude != nullptr && animationIsBusy(gDude) != 0) {
            reg_anim_clear(gDude);
        }
        mapHintsSetDestination(-1);
    }
    gApproach.active = false;
    gApproach.target = nullptr;
    gApproach.destTile = -1;
    gApproach.uncalled = false;
}

void combatTacticsRecordMoveUndoSnapshot()
{
    if (!settings.handheld.combat_move_undo
        || settings.handheld.combat_auto
        || !isInCombat()
        || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0
        || gDude == nullptr
        || gApproach.active) {
        return;
    }

    // Keep the origin of the current consecutive pure-movement chain if still valid.
    if (gMoveUndo.valid && combatTacticsCanUndoMove()) {
        return;
    }

    if (gMoveUndo.valid && gDude->tile != gMoveUndo.originTile) {
        return;
    }

    gMoveUndo.valid = true;
    gMoveUndo.originTile = gDude->tile;
    gMoveUndo.originRot = static_cast<Rotation>(gDude->rotation);
    gMoveUndo.originAp = gDude->data.critter.combat.ap;
    gMoveUndo.originFreeMove = _combat_free_move;
    gMoveUndo.originHp = critterGetHitPoints(gDude);
    gMoveUndo.originPoison = critterGetPoison(gDude);
    gMoveUndo.originRad = critterGetRadiation(gDude);
    gMoveUndo.originDamageFlags = gDude->data.critter.combat.results;
    gMoveUndo.mapId = mapGetCurrentMap();
    gMoveUndo.elevation = gDude->elevation;
    gMoveUndo.originArmor = critterGetArmor(gDude);
    gMoveUndo.originLeft = critterGetItem1(gDude);
    gMoveUndo.originRight = critterGetItem2(gDude);
    gMoveUndo.originLeftAmmo = (gMoveUndo.originLeft != nullptr && itemGetType(gMoveUndo.originLeft) == ITEM_TYPE_WEAPON) ? ammoGetQuantity(gMoveUndo.originLeft) : -1;
    gMoveUndo.originRightAmmo = (gMoveUndo.originRight != nullptr && itemGetType(gMoveUndo.originRight) == ITEM_TYPE_WEAPON) ? ammoGetQuantity(gMoveUndo.originRight) : -1;
    gMoveUndo.originInvLen = gDude->data.inventory.length;
    gMoveUndo.originInvWeight = objectGetInventoryWeight(gDude);
    gMoveUndo.originInvQty = countInventoryTotalQuantity(gDude);
    gMoveUndo.originCombatantCount = gActiveCombatants.size();
    gMoveUndoRequested = false;
}

void combatTacticsInvalidateMoveUndo()
{
    gMoveUndo = MoveUndoSnapshot {};
    gMoveUndoRequested = false;
}

bool combatTacticsCanUndoMove()
{
    if (!settings.handheld.combat_move_undo
        || settings.handheld.combat_auto
        || !gMoveUndo.valid
        || !isInCombat()
        || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0
        || gDude == nullptr
        || gApproach.active) {
        return false;
    }

    Object* curLeft = critterGetItem1(gDude);
    Object* curRight = critterGetItem2(gDude);
    int curLeftAmmo = (curLeft != nullptr && itemGetType(curLeft) == ITEM_TYPE_WEAPON) ? ammoGetQuantity(curLeft) : -1;
    int curRightAmmo = (curRight != nullptr && itemGetType(curRight) == ITEM_TYPE_WEAPON) ? ammoGetQuantity(curRight) : -1;

    if (mapGetCurrentMap() != gMoveUndo.mapId
        || gDude->elevation != gMoveUndo.elevation
        || critterGetHitPoints(gDude) != gMoveUndo.originHp
        || critterGetPoison(gDude) != gMoveUndo.originPoison
        || critterGetRadiation(gDude) != gMoveUndo.originRad
        || gDude->data.critter.combat.results != gMoveUndo.originDamageFlags
        || critterGetArmor(gDude) != gMoveUndo.originArmor
        || curLeft != gMoveUndo.originLeft
        || curRight != gMoveUndo.originRight
        || curLeftAmmo != gMoveUndo.originLeftAmmo
        || curRightAmmo != gMoveUndo.originRightAmmo
        || gDude->data.inventory.length != gMoveUndo.originInvLen
        || objectGetInventoryWeight(gDude) != gMoveUndo.originInvWeight
        || countInventoryTotalQuantity(gDude) != gMoveUndo.originInvQty
        || gActiveCombatants.size() != gMoveUndo.originCombatantCount) {
        combatTacticsInvalidateMoveUndo();
        return false;
    }

    if (gDude->tile == gMoveUndo.originTile) {
        return false;
    }

    int curTotalAp = gDude->data.critter.combat.ap + _combat_free_move;
    int origTotalAp = gMoveUndo.originAp + gMoveUndo.originFreeMove;
    if (origTotalAp < curTotalAp) {
        combatTacticsInvalidateMoveUndo();
        return false;
    }
    if (origTotalAp == curTotalAp) {
        return false;
    }

    return true;
}

bool combatTacticsIsApproaching()
{
    return gApproach.active;
}

void combatTacticsUpdateInCombat()
{
    if (!isInCombat() || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0 || gDude == nullptr) {
        if (gApproach.active) {
            combatTacticsCancel();
        }
        combatTacticsInvalidateMoveUndo();
        return;
    }

    if (gMoveUndoRequested) {
        gMoveUndoRequested = false;
        if (animationIsBusy(gDude) == 0 && combatTacticsCanUndoMove()) {
            Object* blocker = _obj_blocking_at(gDude, gMoveUndo.originTile, gMoveUndo.elevation);
            if (blocker == nullptr || blocker == gDude) {
                Rect dirty1;
                Rect dirty2;
                if (objectSetLocation(gDude, gMoveUndo.originTile, gMoveUndo.elevation, &dirty1) == 0) {
                    objectSetRotation(gDude, gMoveUndo.originRot, &dirty2);
                    gDude->data.critter.combat.ap = gMoveUndo.originAp;
                    _combat_free_move = gMoveUndo.originFreeMove;
                    mapHintsSetDestination(-1);
                    _combat_highlight_change();
                    tileWindowRefresh();
                    interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
                    combatTacticsInvalidateMoveUndo();
                    _gsound_med_butt_press(-1, 0);
                    muiNotify(muiText(1592, "Movement undone"), MuiNoticeKind::Log);
                    return;
                }
            }
            combatTacticsInvalidateMoveUndo();
        }
    }

    if (gApproach.active) {
        if (gamepadJustPressed(GamepadButton::B) || touch_any_finger_down()) {
            combatTacticsCancel();
            return;
        }

        if (gApproach.target == nullptr || !objectExistsAtElevation(gApproach.target) || critterIsDead(gApproach.target)) {
            combatTacticsCancel();
            return;
        }

        if (animationIsBusy(gDude) != 0) {
            return;
        }

        Object* target = gApproach.target;
        int destTile = gApproach.destTile;
        bool uncalled = gApproach.uncalled;
        gApproach.active = false;
        gApproach.target = nullptr;
        gApproach.destTile = -1;
        gApproach.uncalled = false;
        mapHintsSetDestination(-1);

        HitMode hitMode = HIT_MODE_INVALID;
        bool aiming = false;
        if (interfaceGetCurrentHitMode(&hitMode, &aiming) == -1) {
            return;
        }

        bool reachedDest = tileIsValid(destTile) && gDude->tile == destTile;
        bool checkAiming = !uncalled && aiming;
        CombatBadShot shotRc = _combat_check_bad_shot(gDude, target, hitMode, checkAiming);
        if (shotRc != COMBAT_BAD_SHOT_OK) {
            if (uncalled) {
                ++gAutoConsecutiveAttackFailures;
            }
            return;
        }
        if (!reachedDest) {
            int weaponRange = weaponGetRange(gDude, hitMode);
            if (objectGetDistanceBetween(gDude, target) > weaponRange) {
                if (uncalled) {
                    ++gAutoConsecutiveAttackFailures;
                }
                return;
            }
        }

        if (uncalled) {
            if (attackModeHasFriendlyFireRisk(gDude->tile, target, hitMode)) {
                settings.handheld.combat_auto = false;
                muiNotify(muiText(1347, "Friendly Fire Risk!"), MuiNoticeKind::Warning);
                return;
            }
            int apBefore = gDude->data.critter.combat.ap;
            int freeBefore = _combat_free_move;
            int attackRc = _combat_attack(gDude, target, hitMode, HIT_LOCATION_UNCALLED);
            bool progressed = (attackRc != -1)
                && (gDude->data.critter.combat.ap < apBefore
                    || _combat_free_move < freeBefore
                    || animationIsBusy(gDude) != 0
                    || !isInCombat()
                    || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0);
            if (!progressed) {
                ++gAutoConsecutiveAttackFailures;
            } else {
                gAutoConsecutiveAttackFailures = 0;
            }
        } else {
            _combat_attack_this(target);
        }
        return;
    }

    if (settings.handheld.combat_auto) {
        combatTacticsAutoStep();
    }
}

void combatTacticsPollAutoInterrupt()
{
    if (!settings.handheld.combat_auto) {
        return;
    }
    if (gamepadPressed(GamepadButton::B) || gamepadJustPressed(GamepadButton::B) || touch_any_finger_down()) {
        settings.handheld.combat_auto = false;
        combatTacticsCancel();
    }
}

void combatTacticsAutoStep()
{
    if (!settings.handheld.combat_auto || !isInCombat() || (gCombatState & COMBAT_STATE_PLAYER_TURN) == 0 || gDude == nullptr) {
        return;
    }

    if (gamepadJustPressed(GamepadButton::B) || touch_any_finger_down()) {
        settings.handheld.combat_auto = false;
        combatTacticsCancel();
        return;
    }

    if (gApproach.active || muiHasModal() || windowIsModalShown() || muiRadialIsOpen() || gameUiIsDisabled()) {
        return;
    }

    if (animationIsBusy(gDude) != 0) {
        return;
    }

    int style = std::clamp(settings.handheld.combat_auto_style, 0, 3);
    int hp = critterGetHitPoints(gDude);
    int maxHp = std::max(critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS), 1);

    std::uint32_t now = static_cast<std::uint32_t>(SDL_GetTicks());
    if (gHasLastAutoStep && static_cast<std::uint32_t>(now - gLastAutoStepMs) < kAutoStepCooldownMs) {
        return;
    }

    // Style 3 (Defensive / Auto-Heal): automatically inject Stimpak when HP < 55%.
    if (style == 3 && hp * 100 < maxHp * 55) {
        if (tryAutoUseHealingItem()) {
            gHasLastAutoStep = true;
            gLastAutoStepMs = now;
            return;
        }
    }

    // Style-aware low-HP safety valve:
    // Balanced = 35%, Aggressive = 20%, Ranged = 50%, Auto-Heal (no meds left) = 30%.
    int stopPct = (style == 1) ? 20 : (style == 2 ? 50 : (style == 3 ? 30 : 35));
    if (hp * 100 < maxHp * stopPct) {
        settings.handheld.combat_auto = false;
        combatTacticsCancel();
        muiNotify(muiText(1350, "Auto combat stopped: Low HP"), MuiNoticeKind::Warning);
        return;
    }

    // Safety Valve 2: Equipped weapon ammo & smart auto-reload.
    HitMode hitMode = HIT_MODE_INVALID;
    bool aiming = false;
    if (interfaceGetCurrentHitMode(&hitMode, &aiming) != -1) {
        Object* weapon = critterGetWeaponForHitMode(gDude, hitMode);
        if (weapon != nullptr && ammoGetCapacity(weapon) > 0 && !weaponHasAmmoForAttack(weapon, hitMode)) {
            int beforeQty = ammoGetQuantity(weapon);
            int beforeAp = gDude->data.critter.combat.ap;
            interfaceReloadCurrentWeapon();
            if (interfaceGetCurrentItemAction() == INTERFACE_ITEM_ACTION_RELOAD) {
                interfaceCycleItemAction();
            }
            interfaceGetCurrentHitMode(&hitMode, &aiming);
            if (ammoGetQuantity(weapon) > beforeQty || gDude->data.critter.combat.ap < beforeAp) {
                gHasLastAutoStep = true;
                gLastAutoStepMs = now;
                return;
            }
            if (!weaponHasAmmoForAttack(weapon, hitMode)) {
                settings.handheld.combat_auto = false;
                combatTacticsCancel();
                muiNotify(muiText(1351, "Auto combat stopped: Out of ammo"), MuiNoticeKind::Warning);
                return;
            }
        }
    }

    gHasLastAutoStep = true;
    gLastAutoStepMs = now;

    Object* enemy = findBestEnemyForStyle(style);
    if (enemy == nullptr) {
        gameCommandPost(GameCommandType::EndTurn);
        return;
    }

    // Style-specific fire mode management (Burst vs Single) + universal friendly-fire/AOE safety.
    if (hitMode != HIT_MODE_INVALID) {
        Object* weapon = critterGetWeaponForHitMode(gDude, hitMode);
        if (weapon != nullptr) {
            auto cycleSkippingReload = [&]() {
                interfaceCycleItemAction();
                if (interfaceGetCurrentItemAction() == INTERFACE_ITEM_ACTION_RELOAD) {
                    interfaceCycleItemAction();
                }
            };

            AnimationType curAnim = weaponGetAnimationForHitMode(weapon, hitMode);
            bool isBurstNow = (curAnim == ANIM_FIRE_BURST || curAnim == ANIM_FIRE_CONTINUOUS);
            if (style == 2 && isBurstNow) {
                // Conservative/Ranged: prefer single-shot to conserve ammo.
                cycleSkippingReload();
                interfaceGetCurrentHitMode(&hitMode, &aiming);
            } else if (style == 1 && !isBurstNow) {
                // Check if cycling enters a safe burst mode without friendly fire.
                HitMode prevMode = hitMode;
                bool prevAim = aiming;
                cycleSkippingReload();
                HitMode candMode = HIT_MODE_INVALID;
                bool candAim = false;
                if (interfaceGetCurrentHitMode(&candMode, &candAim) != -1 && candMode != prevMode) {
                    AnimationType candAnim = weaponGetAnimationForHitMode(weapon, candMode);
                    bool candBurst = (candAnim == ANIM_FIRE_BURST || candAnim == ANIM_FIRE_CONTINUOUS);
                    if (candBurst
                        && !attackModeHasFriendlyFireRisk(gDude->tile, enemy, candMode)
                        && weaponHasAmmoForAttack(weapon, candMode)
                        && gDude->data.critter.combat.ap >= weaponGetActionPointCost(gDude, candMode, false)) {
                        hitMode = candMode;
                        aiming = candAim;
                    } else {
                        // Restore previous mode.
                        for (int guard = 0; guard < 6; guard++) {
                            HitMode curM = HIT_MODE_INVALID;
                            bool curA = false;
                            if (interfaceGetCurrentHitMode(&curM, &curA) != -1 && curM == prevMode && curA == prevAim) {
                                break;
                            }
                            interfaceCycleItemAction();
                        }
                        interfaceGetCurrentHitMode(&hitMode, &aiming);
                    }
                }
            }

            // Universal friendly-fire & self-blast guard for ALL styles (0..3):
            // protects against burst sprays, burst-only weapons (Minigun/Bozar/Flamer),
            // and explosive AOE weapons (grenades/rockets).
            int checkTile = gDude->tile;
            ApproachPreview approachCheck;
            if (computeApproachPlan(enemy, &approachCheck, nullptr, nullptr) && approachCheck.valid && tileIsValid(approachCheck.moveTile)) {
                checkTile = approachCheck.moveTile;
            }
            if (attackModeHasFriendlyFireRisk(gDude->tile, enemy, hitMode)
                || (checkTile != gDude->tile && attackModeHasFriendlyFireRisk(checkTile, enemy, hitMode))) {
                bool foundSafeMode = false;
                HitMode origMode = hitMode;
                bool origAim = aiming;
                for (int guard = 0; guard < 4; guard++) {
                    cycleSkippingReload();
                    HitMode candMode = HIT_MODE_INVALID;
                    bool candAim = false;
                    if (interfaceGetCurrentHitMode(&candMode, &candAim) == -1) {
                        break;
                    }
                    int candCheckTile = gDude->tile;
                    ApproachPreview candApproach;
                    if (computeApproachPlan(enemy, &candApproach, nullptr, nullptr) && candApproach.valid && tileIsValid(candApproach.moveTile)) {
                        candCheckTile = candApproach.moveTile;
                    }
                    if (!attackModeHasFriendlyFireRisk(gDude->tile, enemy, candMode)
                        && (candCheckTile == gDude->tile || !attackModeHasFriendlyFireRisk(candCheckTile, enemy, candMode))
                        && (ammoGetCapacity(weapon) <= 0 || weaponHasAmmoForAttack(weapon, candMode))) {
                        hitMode = candMode;
                        aiming = candAim;
                        foundSafeMode = true;
                        break;
                    }
                    if (candMode == origMode && candAim == origAim) {
                        break;
                    }
                }
                if (!foundSafeMode) {
                    settings.handheld.combat_auto = false;
                    combatTacticsCancel();
                    gAutoConsecutiveAttackFailures = 0;
                    muiNotify(muiText(1347, "Friendly Fire Risk!"), MuiNoticeKind::Warning);
                    return;
                }
            }
        }
    }

    mapHintsSetAttackTarget(enemy);

    // Style 2 (Ranged/Conservative): if wielding a ranged weapon and enemy is at <= 2 hexes, step back 2 hexes first if AP allows.
    if (style == 2 && hitMode != HIT_MODE_INVALID) {
        int wRange = weaponGetRange(gDude, hitMode);
        int attackAp = weaponGetActionPointCost(gDude, hitMode, aiming);
        int stepCost = critterGetMovementPointCostAdjustedForCrippledLegs(gDude, 1);
        int curDist = objectGetDistanceBetween(gDude, enemy);
        if (wRange > 3 && curDist <= 2 && stepCost > 0
            && gDude->data.critter.combat.ap >= attackAp
            && (gDude->data.critter.combat.ap + _combat_free_move) >= attackAp + stepCost) {
            Rotation awayRot = tileGetRotationTo(enemy->tile, gDude->tile);
            for (int dStep : { 2, 1 }) {
                if ((gDude->data.critter.combat.ap + _combat_free_move) < attackAp + dStep * stepCost) {
                    continue;
                }
                int kiteTile = tileGetTileInDirection(gDude->tile, awayRot, dStep);
                if (tileIsValid(kiteTile) && tileHasClearShot(kiteTile, enemy, wRange, true)) {
                    int actualSteps = _make_path(gDude, gDude->tile, kiteTile, nullptr, 1);
                    if (actualSteps > 0 && actualSteps <= dStep && playerMoveTo(kiteTile, false) == 0) {
                        mapHintsSetDestination(kiteTile);
                        return;
                    }
                }
            }
        }
    }

    bool attackFailed = false;
    if (startApproachAndAttack(enemy, true, &attackFailed)) {
        gAutoConsecutiveAttackFailures = 0;
        return;
    }
    if (attackFailed) {
        ++gAutoConsecutiveAttackFailures;
        if (gAutoConsecutiveAttackFailures >= 2) {
            gAutoConsecutiveAttackFailures = 0;
            gameCommandPost(GameCommandType::EndTurn);
        }
        return;
    }

    // Style 2 (Ranged/Conservative) with ranged weapon holds position when target is beyond single-turn reach.
    if (style == 2 && hitMode != HIT_MODE_INVALID && weaponGetRange(gDude, hitMode) > 3) {
        gAutoConsecutiveAttackFailures = 0;
        gameCommandPost(GameCommandType::EndTurn);
        return;
    }

    // If too far to approach + attack in the same turn, advance toward enemy with remaining AP.
    int attackAp = (hitMode != HIT_MODE_INVALID) ? weaponGetActionPointCost(gDude, hitMode, aiming) : 0;
    int totalMoveAp = gDude->data.critter.combat.ap + _combat_free_move;
    int stepCost = critterGetMovementPointCostAdjustedForCrippledLegs(gDude, 1);
    if (hitMode != HIT_MODE_INVALID && gDude->data.critter.combat.ap >= attackAp && stepCost > 0 && totalMoveAp >= stepCost) {
        std::vector<unsigned char> rotations(kMaxPathRotations, 0);
        int pathLen = _make_path(gDude, gDude->tile, enemy->tile, rotations.data(), 0);
        int maxSteps = totalMoveAp / stepCost;
        int walkSteps = std::min(std::max(pathLen - 1, 0), maxSteps);
        if (walkSteps > 0) {
            int dest = gDude->tile;
            for (int i = 0; i < walkSteps; i++) {
                dest = tileGetTileInDirection(dest, static_cast<Rotation>(rotations[i]), 1);
            }
            if (tileIsValid(dest) && dest != gDude->tile && _obj_blocking_at(gDude, dest, gDude->elevation) == nullptr) {
                if (playerMoveTo(dest, false) == 0) {
                    mapHintsSetDestination(dest);
                    gAutoConsecutiveAttackFailures = 0;
                    return;
                }
            }
        }
    }

    gAutoConsecutiveAttackFailures = 0;
    gameCommandPost(GameCommandType::EndTurn);
}

Object* combatTacticsCycleEnemy(int direction)
{
    if (gDude == nullptr) {
        return nullptr;
    }

    std::vector<Object*> candidates;
    for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
        if (isVisibleEnemy(obj)) {
            candidates.push_back(obj);
        }
    }

    if (candidates.empty()) {
        return nullptr;
    }

    std::sort(candidates.begin(), candidates.end(), [](Object* a, Object* b) {
        int da = objectGetDistanceBetween(gDude, a);
        int db = objectGetDistanceBetween(gDude, b);
        if (da != db) {
            return da < db;
        }
        return a->tile < b->tile;
    });

    Object* current = mapHintsGetAttackTarget();
    int nextIndex = 0;
    auto it = std::find(candidates.begin(), candidates.end(), current);
    if (it != candidates.end()) {
        int curIndex = static_cast<int>(it - candidates.begin());
        int count = static_cast<int>(candidates.size());
        nextIndex = (curIndex + (direction >= 0 ? 1 : -1) + count) % count;
    }

    Object* chosen = candidates[nextIndex];
    mapHintsSetAttackTarget(chosen);
    if (tileSetCenter(chosen->tile, TILE_SET_CENTER_REFRESH_WINDOW) == -1) {
        tileSetCenter(chosen->tile, TILE_SET_CENTER_REFRESH_WINDOW | TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS);
    }
    return chosen;
}

void combatTacticsOpenQuickMeds()
{
    if (gDude == nullptr) {
        return;
    }

    static const std::array<ProtoId, 7> kMedProtoIds = {
        ProtoId(ItemProtoTypeId::Stimpak),
        ProtoId(ItemProtoTypeId::SuperStimpak),
        ProtoId(ItemProtoTypeId::HealingPowder),
        ProtoId(kProtoAntidote),
        ProtoId(kProtoRadX),
        ProtoId(ItemProtoTypeId::Radaway),
        ProtoId(ItemProtoTypeId::JetAntidote),
    };

    QuickMedsScreen screen;
    for (const ProtoId& pid : kMedProtoIds) {
        Object* item = objectGetCarriedObjectByProtoId(gDude, pid);
        if (item != nullptr) {
            int qty = objectGetCarriedQuantityByProtoId(gDude, pid);
            if (qty > 0) {
                screen.entries.push_back({ item, qty });
            }
        }
    }

    if (screen.entries.empty()) {
        muiNotify(muiText(1352, "No medical items in inventory"), MuiNoticeKind::Warning);
        return;
    }

    muiRunModal(&screen);

    if (screen.chosenItem == nullptr) {
        return;
    }

    if (isInCombat()) {
        int medApCost = quickMedApCost();
        if (gDude->data.critter.combat.ap < medApCost) {
            return;
        }
        if (_action_use_an_item_on_object(gDude, gDude, screen.chosenItem) != -1) {
            combatTacticsInvalidateMoveUndo();
            gDude->data.critter.combat.ap = std::max(gDude->data.critter.combat.ap - medApCost, 0);
            interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
            cheatRestoreDudeApIfEnabled();
        }
    } else {
        _action_use_an_item_on_object(gDude, gDude, screen.chosenItem);
    }
}

bool combatTacticsHandleGamepadInput(bool* outSuppressReloadCommand)
{
    if (outSuppressReloadCommand != nullptr) {
        *outSuppressReloadCommand = false;
    }

    if (muiHasModal() || !gamepadIsActive() || muiRadialIsOpen() || gDude == nullptr
        || gameUiIsDisabled() || !gameMouseIsMapInputEnabled()
        || touchControlsIsTargetingMode(gameMouseGetMode())
        || touchControlsGamepadHandledTargetingFrame()) {
        gPrevRtDown = false;
        gLbRbComboActive = false;
        gLbRbEndTurnFired = false;
        gLbHoldRadialFired = false;
        gRbHoldRadialFired = false;
        return false;
    }

    // 1. Shoulder buttons: Hold LB+RB (>= 350ms) ends turn/combat; hold LB or RB (>= 300ms) opens radials; short tap cycles enemies.
    bool lbDown = gamepadPressed(GamepadButton::LB);
    bool rbDown = gamepadPressed(GamepadButton::RB);
    if (lbDown && rbDown) {
        gLbRbComboActive = true;
        unsigned int bothMs = std::min(gamepadHeldMs(GamepadButton::LB), gamepadHeldMs(GamepadButton::RB));
        if (bothMs >= kEndTurnHoldMs && !gLbRbEndTurnFired) {
            gLbRbEndTurnFired = true;
            combatTacticsCancel();
            soundPlayFile("ib1p1xx1");
            gamepadRumble(0.25f, 0.25f, 60);
            if (findNearestLivingEnemy() == nullptr) {
                gameCommandPost(GameCommandType::EndCombat, kGameCommandEndCombatOrTurn);
                return false;
            }
            return true;
        }
    } else {
        if (lbDown && !gLbRbComboActive && !gLbHoldRadialFired && gamepadHeldMs(GamepadButton::LB) >= kCombatRadialHoldMs) {
            gLbHoldRadialFired = true;
            combatTacticsCancel();
            touchHudOpenSystemRadial();
            return false;
        }
        if (rbDown && !gLbRbComboActive && !gRbHoldRadialFired && gamepadHeldMs(GamepadButton::RB) >= kCombatRadialHoldMs) {
            gRbHoldRadialFired = true;
            combatTacticsCancel();
            touchHudOpenTacticalRadial();
            return false;
        }
        if (gamepadJustReleased(GamepadButton::LB) && !gLbRbComboActive && !gLbHoldRadialFired) {
            combatTacticsCycleEnemy(-1);
        } else if (gamepadJustReleased(GamepadButton::RB) && !gLbRbComboActive && !gRbHoldRadialFired) {
            combatTacticsCycleEnemy(1);
        }
        if (!lbDown && !rbDown) {
            gLbRbComboActive = false;
            gLbRbEndTurnFired = false;
            gLbHoldRadialFired = false;
            gRbHoldRadialFired = false;
        }
    }

    // 2. RT opens Quick Meds Belt card.
    bool rtDown = gamepadRightTrigger() >= 0.55f;
    bool rtJustPressed = rtDown && !gPrevRtDown;
    gPrevRtDown = rtDown;
    if (rtJustPressed) {
        combatTacticsCancel();
        combatTacticsOpenQuickMeds();
        return false;
    }

    // 3. X cycles current weapon attack mode or reloads if empty/on-reload.
    if (gamepadJustPressed(GamepadButton::X)) {
        if (outSuppressReloadCommand != nullptr) {
            *outSuppressReloadCommand = true;
        }
        combatTacticsCancel();

        HitMode hitMode = HIT_MODE_INVALID;
        bool aiming = false;
        interfaceGetCurrentHitMode(&hitMode, &aiming);
        Object* weapon = (hitMode != HIT_MODE_INVALID) ? critterGetWeaponForHitMode(gDude, hitMode) : nullptr;
        bool needsReload = interfaceGetCurrentItemAction() == INTERFACE_ITEM_ACTION_RELOAD
            || (weapon != nullptr && ammoGetCapacity(weapon) > 0 && !weaponHasAmmoForAttack(weapon, hitMode));

        if (needsReload) {
            int beforeAp = gDude->data.critter.combat.ap;
            int beforeQty = weapon != nullptr ? ammoGetQuantity(weapon) : -1;
            interfaceReloadCurrentWeapon();
            if (gDude->data.critter.combat.ap != beforeAp
                || (weapon != nullptr && ammoGetQuantity(weapon) != beforeQty)) {
                combatTacticsInvalidateMoveUndo();
            }
            if (interfaceGetCurrentItemAction() == INTERFACE_ITEM_ACTION_RELOAD) {
                interfaceCycleItemAction();
            }
        } else {
            interfaceCycleItemAction();
        }
        muiSkinPlayButtonSound(false);
    }

    // 4. Strict B priority (after wheel/modal & called-shot/throw/pending target):
    //    pure-move undo -> interrupt auto-combat.
    if (gamepadJustPressed(GamepadButton::B)) {
        if (combatTacticsCanUndoMove()) {
            gMoveUndoRequested = true;
        } else if (settings.handheld.combat_auto) {
            settings.handheld.combat_auto = false;
            muiSkinPlayButtonSound(false);
        }
        combatTacticsCancel();
    }

    return false;
}

bool combatTacticsHasOverlay()
{
    if (!isInCombat() || gDude == nullptr) {
        return false;
    }
    return settings.handheld.health_bars > 0
        || settings.handheld.hit_preview
        || settings.handheld.range_preview
        || settings.handheld.combat_auto
        || combatTacticsCanUndoMove()
        || mapHintsGetAttackTarget() != nullptr;
}

void combatTacticsDrawOverlay(MuiContext& ui)
{
    if (!isInCombat() || gDude == nullptr) {
        return;
    }

    float scale = ui.screenRect().w / std::max(screenGetWidth(), 1);
    Object* lockedTarget = mapHintsGetAttackTarget();
    float pulse = 0.50f + 0.50f * std::sin(static_cast<float>(ui.now) * 0.01256f);
    Uint8 friendlyAlpha = static_cast<Uint8>(std::lround(110.0f + 145.0f * pulse));

    if (settings.handheld.combat_auto) {
        static const int kStyleIds[4] = { 1519, 1520, 1521, 1522 };
        static const char* const kStyleFallbacks[4] = { "Balanced", "Aggressive", "Ranged", "Auto-Heal" };
        int st = std::clamp(settings.handheld.combat_auto_style, 0, 3);
        std::u32string bannerText = muiDecodeGameText(muiText(1563, "Auto-Combat: "))
            + muiDecodeGameText(muiText(kStyleIds[st], kStyleFallbacks[st]))
            + muiDecodeGameText(muiText(1564, " (Tap / B to stop)"));
        MuiRect safe = ui.safeRect();
        float bFont = ui.dp(12.0f);
        float bW = std::min(safe.w - ui.dp(20.0f), muiTextWidth(bannerText, bFont) + ui.dp(22.0f));
        float bH = ui.dp(26.0f);
        MuiRect banner = { safe.centerX() - bW * 0.5f, safe.y + ui.dp(8.0f), bW, bH };
        muiFillRoundRect(banner, bH * 0.5f, muiRgb(0x0A180F, 232));
        muiStrokeRoundRect(banner, bH * 0.5f, ui.dp(1.4f), kSkinAmber);
        float fit = muiFitTextSize(bannerText, banner.w - ui.dp(12.0f), bFont, ui.dp(9.5f));
        muiDrawTextAligned(bannerText, banner, fit, kSkinAmber, MuiAlign::Center, MuiAlign::Center);
    }

    // 1. Burst LOF / Explosion Radius Ground Preview & Friendly Fire Detection.
    std::vector<Object*> friendlyRisks;
    bool hasFriendlyFire = false;

    if (settings.handheld.range_preview) {
        HitMode hitMode = HIT_MODE_INVALID;
        bool aiming = false;
        if (interfaceGetCurrentHitMode(&hitMode, &aiming) != -1) {
            Object* weapon = critterGetWeaponForHitMode(gDude, hitMode);
            AnimationType anim = weapon != nullptr ? weaponGetAnimationForHitMode(weapon, hitMode) : ANIM_THROW_PUNCH;
            int blastRadius = weapon != nullptr ? weaponGetDamageRadius(weapon, hitMode) : 0;
            bool isBurst = (anim == ANIM_FIRE_BURST || anim == ANIM_FIRE_CONTINUOUS);

            if (isBurst && lockedTarget != nullptr && lockedTarget->elevation == gElevation) {
                int range = weaponGetRange(gDude, hitMode);
                int centerEnd = _tile_num_beyond(gDude->tile, lockedTarget->tile, range);

                int centerRefTile;
                if (objectGetDistanceBetween(gDude, lockedTarget) <= 3) {
                    centerRefTile = _tile_num_beyond(gDude->tile, lockedTarget->tile, 3);
                } else {
                    centerRefTile = lockedTarget->tile;
                }
                Rotation backRot = tileGetRotationTo(centerRefTile, gDude->tile);
                int leftRef = tileGetTileInDirection(centerRefTile, (backRot + 1) % ROTATION_COUNT, 1);
                int rightRef = tileGetTileInDirection(centerRefTile, (backRot + 5) % ROTATION_COUNT, 1);
                int leftEnd = _tile_num_beyond(gDude->tile, leftRef, range);
                int rightEnd = _tile_num_beyond(gDude->tile, rightRef, range);

                std::array<SprayRayTrace, 3> rays = {
                    traceSprayRay(centerEnd, lockedTarget, &friendlyRisks),
                    traceSprayRay(leftEnd, lockedTarget, &friendlyRisks),
                    traceSprayRay(rightEnd, lockedTarget, &friendlyRisks),
                };

                hasFriendlyFire = !friendlyRisks.empty();

                groundLinesBegin(scale);
                SDL_FPoint originPt = tileWorldCenter(gDude->tile);
                for (const SprayRayTrace& ray : rays) {
                    MuiColor fillCol = ray.hitsFriendly ? kSkinDangerRed.withAlpha(78) : kSkinAmber.withAlpha(38);
                    MuiColor lineCol = ray.hitsFriendly ? kSkinDangerRed.withAlpha(friendlyAlpha) : kSkinAmber.withAlpha(145);
                    for (int tile : ray.tiles) {
                        addHexTileHighlight(tile, fillCol, ray.hitsFriendly ? kSkinDangerRed.withAlpha(friendlyAlpha) : MuiColor { 0, 0, 0, 0 }, ui.dp(1.2f));
                    }
                    if (tileIsValid(ray.stopTile)) {
                        groundLinesAddPath({ originPt, tileWorldCenter(ray.stopTile) }, false, ui.dp(ray.hitsFriendly ? 2.2f : 1.5f), lineCol);
                    }
                }
                for (Object* friendObj : friendlyRisks) {
                    addHexTileHighlight(friendObj->tile, kSkinDangerRed.withAlpha(static_cast<Uint8>(75 + 90 * pulse)), kSkinDangerRed.withAlpha(friendlyAlpha), ui.dp(2.4f));
                }
                groundLinesEnd();
            } else if (blastRadius > 0) {
                int blastCenterTile = -1;
                if (lockedTarget != nullptr && lockedTarget->elevation == gElevation) {
                    blastCenterTile = lockedTarget->tile;
                } else {
                    int pendingAction = 0;
                    int pendingTile = -1;
                    Object* pendingTarget = nullptr;
                    touchControlsGetSelection(&pendingAction, &pendingTile, &pendingTarget);
                    if (pendingTarget != nullptr && objectExistsAtElevation(pendingTarget) && pendingTarget->elevation == gElevation && tileIsValid(pendingTarget->tile)) {
                        blastCenterTile = pendingTarget->tile;
                    } else if (tileIsValid(pendingTile)) {
                        blastCenterTile = pendingTile;
                    } else {
                        int cursorTile = -1;
                        Object* cursorTarget = nullptr;
                        if (touchControlsGetGamepadCursor(&cursorTile, &cursorTarget)) {
                            if (cursorTarget != nullptr && objectExistsAtElevation(cursorTarget) && cursorTarget->elevation == gElevation && tileIsValid(cursorTarget->tile)) {
                                blastCenterTile = cursorTarget->tile;
                            } else if (tileIsValid(cursorTile)) {
                                blastCenterTile = cursorTile;
                            }
                        }
                    }
                }

                if (tileIsValid(blastCenterTile)) {
                    std::unordered_set<int> blastTiles;
                    collectBlastTiles(blastCenterTile, blastRadius, &blastTiles);

                    for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
                        if (obj == lockedTarget || !isLivingCritter(obj) || combatTacticsIsEnemy(obj)) {
                            continue;
                        }
                        if (blastTiles.count(obj->tile) != 0) {
                            friendlyRisks.push_back(obj);
                        }
                    }
                    hasFriendlyFire = !friendlyRisks.empty();

                    groundLinesBegin(scale);
                    for (int t : blastTiles) {
                        addHexTileHighlight(t, hasFriendlyFire ? kSkinDangerRed.withAlpha(42) : kSkinHazardYellow.withAlpha(32), MuiColor { 0, 0, 0, 0 }, 0.0f);
                    }
                    addAreaPerimeterLoops(blastTiles, ui.dp(2.2f), hasFriendlyFire ? kSkinDangerRed.withAlpha(friendlyAlpha) : kSkinHazardYellow);
                    for (Object* friendObj : friendlyRisks) {
                        addHexTileHighlight(friendObj->tile, kSkinDangerRed.withAlpha(static_cast<Uint8>(75 + 90 * pulse)), kSkinDangerRed.withAlpha(friendlyAlpha), ui.dp(2.4f));
                    }
                    groundLinesEnd();
                }
            }
        }
    }

    // 1b. Read-only Approach & Attack preview path (CMB-01) when target is out of range or blocked.
    ApproachPreview approachPreview;
    if (lockedTarget != nullptr
        && lockedTarget->elevation == gElevation
        && settings.handheld.approach_attack
        && settings.handheld.hit_preview
        && (gCombatState & COMBAT_STATE_PLAYER_TURN) != 0
        && !gApproach.active) {
        const ApproachPreviewCache& cached = getCachedApproachPreview(lockedTarget);
        if (cached.valid && cached.preview.valid && cached.preview.totalAp <= gDude->data.critter.combat.ap) {
            approachPreview = cached.preview;
            if (cached.pathTiles.size() >= 2) {
                groundLinesBegin(scale);
                MuiColor pathCol = kSkinCrtGreenBright.withAlpha(205);
                for (size_t i = 0; i + 1 < cached.pathTiles.size(); i += 2) {
                    groundLinesAddPath({ tileWorldCenter(cached.pathTiles[i]), tileWorldCenter(cached.pathTiles[i + 1]) }, false, ui.dp(2.2f), pathCol);
                }
                addHexTileHighlight(approachPreview.moveTile, kSkinCrtGreen.withAlpha(45), kSkinCrtGreenBright, ui.dp(2.0f));
                groundLinesEnd();
            }
        }
    }

    // 2. Friendly-fire pulsing highlight frame on endangered allies/neutrals.
    for (Object* friendObj : friendlyRisks) {
        MuiRect rect;
        if (muiObjectRect(friendObj, &rect)) {
            muiStrokeRoundRect(rect.inset(-ui.dp(2.0f)), ui.dp(3.0f), ui.dp(1.8f + 1.0f * pulse), kSkinDangerRed.withAlpha(friendlyAlpha));
        }
    }

    // 3. Enemy HP bars (0/1/2), status badges (1359..1362), and locked-target Hit/AP + Warning pills.
    struct StatusBadge {
        std::u32string label;
        MuiColor color;
    };

    for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
        if (!isLivingCritter(obj) || obj == gDude) {
            continue;
        }
        bool isEnemy = combatTacticsIsEnemy(obj);
        bool isLocked = (obj == lockedTarget);
        if (!isEnemy && !isLocked) {
            continue;
        }

        MuiRect objRect;
        if (!muiObjectRect(obj, &objRect)) {
            continue;
        }
        if (objRect.right() < 0.0f || objRect.x > ui.screenRect().w || objRect.bottom() < 0.0f || objRect.y > ui.screenRect().h) {
            continue;
        }

        const MuiRect safeArea = ui.safeRect().inset(ui.dp(4.0f));
        const bool avoidTopHud = !muiHasModal() && touchHudIsEnabled();
        const float hudPad = ui.dp(4.0f);
        const HudElementId kTopHudIds[] = {
            HudElementId::Menu,
            HudElementId::QuickSave,
            HudElementId::QuickLoad,
            HudElementId::StatusCapsule,
            HudElementId::Inventory,
            HudElementId::Character,
            HudElementId::Pipboy,
            HudElementId::Map,
        };
        auto overlapsTopHud = [&](const MuiRect& rCheck, float* outPushBottom) -> bool {
            if (!avoidTopHud) {
                return false;
            }
            bool hit = false;
            float pushY = rCheck.y;
            for (HudElementId id : kTopHudIds) {
                MuiRect r {};
                if (!touchHudGetElementRect(id, &r) || r.w <= 0.0f || r.h <= 0.0f || r.centerY() >= safeArea.centerY()) {
                    continue;
                }
                if (rCheck.x < r.right() + hudPad && rCheck.right() > r.x - hudPad
                    && rCheck.y < r.bottom() + hudPad && rCheck.bottom() > r.y - hudPad) {
                    pushY = std::max(pushY, r.bottom() + hudPad);
                    hit = true;
                }
            }
            if (outPushBottom != nullptr) {
                *outPushBottom = pushY;
            }
            return hit;
        };

        float topY = objRect.y - ui.dp(5.0f);
        bool stackPushed = false;
        float stackBottomY = 0.0f;

        auto placeOverlayRect = [&](float width, float height, float gapAfter) -> MuiRect {
            float x = std::clamp(objRect.centerX() - width * 0.5f, safeArea.x, std::max(safeArea.x, safeArea.right() - width));
            float y = stackPushed ? stackBottomY : (topY - height);
            MuiRect rect = { x, std::max(y, safeArea.y), width, height };
            if (!stackPushed) {
                float pushY = rect.y;
                if (y < safeArea.y || overlapsTopHud(rect, &pushY)) {
                    stackPushed = true;
                    rect.y = std::max({ safeArea.y, pushY, stackBottomY });
                    for (int pass = 0; pass < 2 && overlapsTopHud(rect, &pushY); pass++) {
                        rect.y = pushY;
                    }
                }
            } else {
                float pushY = rect.y;
                for (int pass = 0; pass < 2 && overlapsTopHud(rect, &pushY); pass++) {
                    rect.y = pushY;
                }
            }
            rect.y = std::min(rect.y, std::max(safeArea.y, safeArea.bottom() - height));
            if (stackPushed) {
                stackBottomY = rect.bottom() + gapAfter;
            } else {
                topY = rect.y - gapAfter;
                stackBottomY = std::max(stackBottomY, rect.bottom() + gapAfter);
            }
            return rect;
        };

        // Compact HP bar & optional numeric HP (settings.handheld.health_bars: 0=off, 1=bar, 2=bar+numbers).
        int hbMode = std::clamp(settings.handheld.health_bars, 0, 2);
        if (hbMode > 0 && isEnemy) {
            int hp = std::max(critterGetHitPoints(obj), 0);
            int maxHp = std::max(critterGetStat(obj, STAT_MAXIMUM_HIT_POINTS), 1);
            float ratio = std::clamp(static_cast<float>(hp) / static_cast<float>(maxHp), 0.0f, 1.0f);

            float barW = ui.dp(hbMode >= 2 ? 44.0f : 36.0f);
            float barH = ui.dp(5.0f);
            MuiRect barBg = placeOverlayRect(barW, barH, ui.dp(3.0f));

            muiFillRect(barBg, kSkinCrtShadow.withAlpha(230));
            MuiColor fillCol = ratio > 0.6f ? kSkinCrtGreen : (ratio > 0.3f ? kSkinAmber : kSkinDangerRed);
            float fillW = std::max((barBg.w - ui.dp(2.0f)) * ratio, ratio > 0.0f ? ui.dp(2.0f) : 0.0f);
            if (fillW > 0.0f) {
                muiFillRect({ barBg.x + ui.dp(1.0f), barBg.y + ui.dp(1.0f), fillW, std::max(barBg.h - ui.dp(2.0f), 1.0f) }, fillCol);
            }
            muiStrokeRoundRect(barBg, ui.dp(1.0f), ui.dp(1.0f), isLocked ? kSkinFocusGold : kSkinSteelDark);

            if (hbMode >= 2) {
                std::string hpStr = std::to_string(hp) + "/" + std::to_string(maxHp);
                std::u32string hpText(hpStr.begin(), hpStr.end());
                float numSize = ui.dp(10.0f);
                float numW = muiTextWidth(hpText, numSize);
                float numH = muiLineHeight(numSize);
                MuiRect numRect = placeOverlayRect(numW, numH, ui.dp(2.0f));
                muiDrawTextShadowed(hpText, numRect.x, numRect.y, numSize, fillCol);
            }
        }

        // Status badges: Poisoned (1359), Radiated (1360), Crippled (1361), Unconscious (1362).
        std::vector<StatusBadge> badges;
        if (critterGetPoison(obj) > 0) {
            badges.push_back({ muiDecodeGameText(muiText(1359, "Poisoned")), muiRgb(0xA45BFF) });
        }
        if (critterGetRadiation(obj) >= RADATION_INDICATOR_THRESHOLD) {
            badges.push_back({ muiDecodeGameText(muiText(1360, "Radiated")), muiRgb(0xFF7A2F) });
        }
        int dmgResults = obj->data.critter.combat.results;
        if ((dmgResults & (DAM_CRIP_ARM_LEFT | DAM_CRIP_ARM_RIGHT)) != DAM_NONE) {
            badges.push_back({ muiDecodeGameText(muiText(1467, "ARM")), kSkinAmber });
        }
        if ((dmgResults & (DAM_CRIP_LEG_LEFT | DAM_CRIP_LEG_RIGHT)) != DAM_NONE) {
            badges.push_back({ muiDecodeGameText(muiText(1468, "LEG")), kSkinAmber });
        }
        if ((dmgResults & (DAM_BLIND)) != DAM_NONE
            || ((dmgResults & DAM_CRIP) != DAM_NONE && (dmgResults & (DAM_CRIP_ARM_LEFT | DAM_CRIP_ARM_RIGHT | DAM_CRIP_LEG_LEFT | DAM_CRIP_LEG_RIGHT)) == DAM_NONE)) {
            badges.push_back({ muiDecodeGameText(muiText(1361, "Crippled")), kSkinAmber });
        }
        if ((obj->data.critter.combat.results & (DAM_KNOCKED_OUT | DAM_KNOCKED_DOWN)) != DAM_NONE) {
            badges.push_back({ muiDecodeGameText(muiText(1362, "Unconscious")), muiRgb(0x88B4D8) });
        }

        if (!badges.empty()) {
            float badgeSize = ui.dp(9.0f);
            float badgeGap = ui.dp(3.0f);
            float badgePadX = ui.dp(5.0f);
            float badgeH = muiLineHeight(badgeSize) + ui.dp(4.0f);
            float totalW = 0.0f;
            std::vector<float> widths;
            widths.reserve(badges.size());
            for (size_t i = 0; i < badges.size(); i++) {
                float w = muiTextWidth(badges[i].label, badgeSize) + badgePadX * 2.0f;
                widths.push_back(w);
                if (i > 0) {
                    totalW += badgeGap;
                }
                totalW += w;
            }
            MuiRect rowRect = placeOverlayRect(totalW, badgeH, ui.dp(3.0f));
            float bx = rowRect.x;
            float by = rowRect.y;
            for (size_t i = 0; i < badges.size(); i++) {
                MuiRect chip = { bx, by, widths[i], badgeH };
                muiFillRoundRect(chip, ui.dp(3.0f), kSkinCrtBg.withAlpha(230));
                muiStrokeRoundRect(chip, ui.dp(3.0f), ui.dp(1.0f), badges[i].color);
                muiDrawTextAligned(badges[i].label, chip, badgeSize, badges[i].color, MuiAlign::Center, MuiAlign::Center);
                bx += widths[i] + badgeGap;
            }
        }

        // Locked target high-contrast Hit/AP capsule (1348/1349) & Friendly Fire warning (1347).
        if (isLocked) {
            auto drawClampedPill = [&](const std::u32string& text, float centerX, float bottomY, float size, MuiColor fg, MuiColor bg, MuiColor border, float fallbackBelowY) -> MuiRect {
                float textW = muiTextWidth(text, size);
                float lineH = muiLineHeight(size);
                float padX = std::max(6.0f, size * 0.55f);
                float padY = std::max(3.0f, size * 0.25f);
                float w = std::round(textW + padX * 2.0f);
                float h = std::round(lineH + padY * 2.0f);
                float cx = std::clamp(centerX, safeArea.x + w * 0.5f, std::max(safeArea.x + w * 0.5f, safeArea.right() - w * 0.5f));
                float py = stackPushed ? std::max(fallbackBelowY, stackBottomY) : std::max(bottomY - h, safeArea.y);
                MuiRect pillRect = { std::round(cx - w * 0.5f), py, w, h };

                float pushY = py;
                if (overlapsTopHud(pillRect, &pushY)) {
                    stackPushed = true;
                    pillRect.y = (fallbackBelowY > 0.0f) ? std::max({ fallbackBelowY, pushY, stackBottomY }) : std::max(pushY, stackBottomY);
                    for (int pass = 0; pass < 2 && overlapsTopHud(pillRect, &pushY); pass++) {
                        pillRect.y = pushY;
                    }
                }
                pillRect.y = std::min(pillRect.y, std::max(safeArea.y, safeArea.bottom() - h));
                if (stackPushed) {
                    stackBottomY = std::max(stackBottomY, pillRect.bottom() + ui.dp(4.0f));
                }
                muiDrawTextPill(text, cx, pillRect.y + h, size, fg, bg, border);
                return pillRect;
            };

            float hitPillBottom = stackBottomY;
            if (settings.handheld.hit_preview) {
                HitMode hitMode = HIT_MODE_INVALID;
                bool aiming = false;
                int apCost = 0;
                if (interfaceGetCurrentHitMode(&hitMode, &aiming) != -1) {
                    apCost = weaponGetActionPointCost(gDude, hitMode, aiming);
                }

                int chance = -1;
                bool canHit = playerGetHitChance(obj, &chance);
                char pillBuf[96];
                if (approachPreview.valid) {
                    if (approachPreview.hitChance >= 0) {
                        std::snprintf(pillBuf, sizeof(pillBuf), "%d%% - %d+%d AP", approachPreview.hitChance, approachPreview.moveAp, approachPreview.attackAp);
                    } else {
                        std::snprintf(pillBuf, sizeof(pillBuf), "-- - %d+%d AP", approachPreview.moveAp, approachPreview.attackAp);
                    }
                } else if (canHit && chance >= 0) {
                    std::snprintf(pillBuf, sizeof(pillBuf), muiText(1348, "Hit %d%% - %d AP"), chance, apCost);
                } else {
                    std::snprintf(pillBuf, sizeof(pillBuf), muiText(1349, "Hit -- - %d AP"), apCost);
                }

                std::u32string pillText = muiDecodeGameText(pillBuf);
                float pillSize = ui.dp(12.5f);
                MuiColor textCol = (approachPreview.valid || (canHit && chance >= 0)) ? kSkinCrtGreenBright : kSkinAmber;
                MuiColor borderCol = hasFriendlyFire ? kSkinDangerRed.withAlpha(friendlyAlpha) : ((approachPreview.valid || (canHit && chance >= 0)) ? kSkinCrtGreen : kSkinAmber);

                MuiRect hitRect = drawClampedPill(pillText, objRect.centerX(), topY, pillSize, textCol, kSkinCrtBg.withAlpha(235), borderCol, 0.0f);
                topY = hitRect.y - ui.dp(4.0f);
                hitPillBottom = hitRect.bottom() + ui.dp(4.0f);
            }

            if (hasFriendlyFire) {
                std::u32string warnText = muiDecodeGameText(muiText(1347, "Friendly Fire Risk!"));
                MuiColor warnBg = muiRgb(0x5B100B, static_cast<Uint8>(155 + 100 * pulse));
                drawClampedPill(warnText, objRect.centerX(), topY, ui.dp(12.0f), muiRgb(0xFFEAE8), warnBg, kSkinDangerRed.withAlpha(friendlyAlpha), hitPillBottom);
            }
        }
    }
}

void combatTacticsDrawHudInteractive(MuiContext& ui)
{
    if (!isInCombat() || gDude == nullptr || muiHasModal() || windowIsModalShown()) {
        return;
    }

    // Phase-2 Feature 2: Floating Pure-Movement Undo button when player walked without triggering any attack/action.
    if (animationIsBusy(gDude) == 0 && !gApproach.active && combatTacticsCanUndoMove()) {
        int refundAp = (gMoveUndo.originAp + gMoveUndo.originFreeMove) - (gDude->data.critter.combat.ap + _combat_free_move);
        if (refundAp > 0) {
            char undoBuf[128];
            std::snprintf(undoBuf, sizeof(undoBuf), muiText(1591, "Undo Move (+%d AP)"), refundAp);
            std::u32string undoText = muiDecodeGameText(undoBuf);
            if (gamepadIsActive()) {
                undoText = gamepadHintLabel(GamepadHintButton::B) + U" " + undoText;
            }
            MuiRect safe = ui.safeRect();
            float fSize = ui.dp(13.0f);
            float btnW = std::min(safe.w - ui.dp(32.0f), std::max(ui.dp(146.0f), muiTextWidth(undoText, fSize) + ui.dp(28.0f)));
            float btnH = ui.dp(36.0f);
            MuiRect undoRect = { safe.centerX() - btnW * 0.5f, safe.bottom() - ui.dp(88.0f) - btnH, btnW, btnH };
            bool pressed = false;
            if (ui.touchable("combat.undo_move", undoRect, &pressed)) {
                gMoveUndoRequested = true;
            }
            muiFillRoundRect(undoRect, btnH * 0.5f, pressed ? muiRgb(0x4A360D, 245) : muiRgb(0x1D1606, 236));
            muiStrokeRoundRect(undoRect, btnH * 0.5f, ui.dp(1.6f), kSkinFocusGold);
            muiDrawTextAligned(undoText, undoRect, muiFitTextSize(undoText, undoRect.w - ui.dp(16.0f), fSize, ui.dp(10.5f)), kSkinAmber, MuiAlign::Center, MuiAlign::Center);
        }
    }
}

void combatTacticsNotifyAttackImpact(const Attack* attack, bool animated)
{
    combatTacticsInvalidateMoveUndo();
    if (!animated || attack == nullptr || gDude == nullptr) {
        return;
    }

    bool involvesDude = (attack->attacker == gDude) || (attack->defender == gDude);
    if (!involvesDude) {
        for (int i = 0; i < attack->extrasLength; i++) {
            if (attack->extras[i] == gDude) {
                involvesDude = true;
                break;
            }
        }
    }

    bool isExplosion = (attack->attackerFlags & DAM_EXPLODE) != DAM_NONE
        || (attack->weapon != nullptr && (weaponGetDamageType(attack->attacker, attack->weapon) == DAMAGE_TYPE_EXPLOSION || weaponIsGrenade(attack->weapon)))
        || attack->extrasLength > 0;

    if (isExplosion) {
        gamepadRumble(0.85f, 0.45f, 180);
        return;
    }

    if (!involvesDude) {
        return;
    }

    if ((attack->attackerFlags & DAM_CRITICAL) != DAM_NONE) {
        gamepadRumble(0.65f, 0.80f, 130);
        return;
    }

    bool dudeDamaged = (attack->defender == gDude && attack->defenderDamage > 0)
        || (attack->attacker == gDude && attack->attackerDamage > 0);
    if (!dudeDamaged) {
        for (int i = 0; i < attack->extrasLength; i++) {
            if (attack->extras[i] == gDude && attack->extrasDamage[i] > 0) {
                dudeDamaged = true;
                break;
            }
        }
    }

    if (dudeDamaged) {
        gamepadRumble(0.50f, 0.35f, 95);
    } else if (attack->attacker == gDude && (attack->attackerFlags & DAM_HIT) != DAM_NONE && attack->defenderDamage > 0) {
        gamepadRumble(0.25f, 0.40f, 60);
    }
}

void combatTacticsNotifyExplosion()
{
    combatTacticsInvalidateMoveUndo();
    gamepadRumble(0.85f, 0.45f, 180);
}

} // namespace fallout
