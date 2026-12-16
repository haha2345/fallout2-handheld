#include "player_commands.h"

#include <algorithm>

#include "actions.h"
#include "animation.h"
#include "cheat_controller.h"
#include "combat.h"
#include "combat_tactics.h"
#include "critter.h"
#include "exploration_ux.h"
#include "exploration_ux_policy.h"
#include "interface.h"
#include "item.h"
#include "map_hints.h"
#include "object.h"
#include "proto.h"
#include "proto_instance.h"
#include "proto_types.h"
#include "settings.h"
#include "tile.h"

namespace fallout {

Object* playerObjectAt(int worldX, int worldY, ObjectType objectType, bool includeDude, MapElevation elevation)
{
    bool intersectsRoof = false;
    if (objectType == -1) {
        if (_square_roof_intersect(worldX, worldY, elevation)) {
            if (_obj_intersects_with(gEgg, worldX, worldY) == 0) {
                intersectsRoof = true;
            }
        }
    }

    Object* found = nullptr;
    if (!intersectsRoof) {
        ObjectWithFlags* entries;
        int count = _obj_create_intersect_list(worldX, worldY, elevation, objectType, &entries);
        for (int index = count - 1; index >= 0; index--) {
            ObjectWithFlags* ptr = &(entries[index]);
            if (includeDude || gDude != ptr->object) {
                found = ptr->object;
                if ((ptr->flags & OBJECT_HIDDEN) != OBJECT_NONE) {
                    if ((ptr->flags & OBJECT_NO_SAVE) == OBJECT_NONE) {
                        if (FrmId(ptr->object).objectType() != OBJ_TYPE_CRITTER || (ptr->object->data.critter.combat.results & (DAM_KNOCKED_OUT | DAM_DEAD)) == 0) {
                            break;
                        }
                    }
                }
            }
        }

        if (count != 0) {
            _obj_delete_intersect_list(&entries);
        }
    }
    return found;
}

Object* playerPrimaryTargetAt(int worldX, int worldY, MapElevation elevation)
{
    Object* target = playerObjectAt(worldX, worldY, OBJ_TYPE_INVALID, true, elevation);
    if (target == nullptr) {
        return nullptr;
    }

    switch (FrmId(target).objectType()) {
    case OBJ_TYPE_WALL:
    case OBJ_TYPE_SCENERY:
    case OBJ_TYPE_MISC: {
        // Outlined item or outlined dead critter in front of or behind the
        // object (must be in sync with `gameMouseRefresh`).
        Object* item = playerObjectAt(worldX, worldY, OBJ_TYPE_ITEM, true, elevation);
        if (objectHasVisibleOutline(item)) {
            return item;
        }
        Object* critter = playerObjectAt(worldX, worldY, OBJ_TYPE_CRITTER, false, elevation);
        if (critter != nullptr && critterIsDead(critter) && objectHasVisibleOutline(critter)) {
            return critter;
        }
        break;
    }
    default:
        break;
    }

    return target;
}

void playerPrimaryAction(Object* target)
{
    if (target == nullptr) {
        return;
    }
    combatTacticsCancel();

    ObjectType objectType = FrmId(target).objectType();
    switch (objectType) {
    case OBJ_TYPE_WALL:
    case OBJ_TYPE_SCENERY:
    case OBJ_TYPE_MISC:
        if (objectType == OBJ_TYPE_SCENERY && _obj_action_can_use(target)) {
            if (isInCombat()) {
                combatTacticsInvalidateMoveUndo();
            }
            _action_use_an_object(gDude, target);
        } else if (objectType != OBJ_TYPE_MISC) {
            playerLook(target);
        }
        break;
    case OBJ_TYPE_ITEM: {
        bool isContainer = itemGetType(target) == ITEM_TYPE_CONTAINER;
        TapRejectReason reject = explorationUxEvaluateItemTap(
            isContainer,
            _proto_action_can_pickup(ProtoId(target)) != 0,
            isContainer && objectIsLocked(target),
            target->sid != -1,
            ProtoId(target) == ItemProtoTypeId::CarTrunk,
            isContainer && explorationUxObjectHasVisibleLoot(target),
            isContainer && explorationUxHasNearbyAreaLootFor(target));
        if (reject == TapRejectReason::CannotPickUp) {
            mapHintsSetInteraction(nullptr);
            explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Blocked, 1495, "Cannot pick up");
            break;
        }
        if (reject == TapRejectReason::EmptyContainer && isInCombat()) {
            mapHintsSetInteraction(nullptr);
            explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Empty, 1494, "Empty container / No items");
            break;
        }
        if (isInCombat()) {
            combatTacticsInvalidateMoveUndo();
        }
        actionPickUp(gDude, target);
        break;
    }
    case OBJ_TYPE_CRITTER:
        if (target == gDude) {
            if (FrmId(gDude).animationType() == ANIM_STAND) {
                Rect dudeRect;
                if (objectRotateClockwise(target, &dudeRect) == 0) {
                    tileWindowRefreshRect(&dudeRect, target->elevation);
                }
            }
        } else if (_obj_action_can_talk_to(target)) {
            if (isInCombat()) {
                playerLook(target);
            } else {
                actionTalk(gDude, target);
            }
        } else {
            bool noSteal = critterFlagCheck(target, CRITTER_NO_STEAL);
            bool dead = critterIsDead(target);
            TapRejectReason reject = explorationUxEvaluateCorpseTap(
                noSteal,
                dead,
                !noSteal && dead && explorationUxObjectHasVisibleLoot(target),
                !noSteal && dead && explorationUxHasNearbyAreaLootFor(target));
            if (reject == TapRejectReason::NoLoot) {
                mapHintsSetInteraction(nullptr);
                explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Empty, 1492, "No loot");
            } else if (reject == TapRejectReason::EmptyCorpse && target->sid == -1) {
                mapHintsSetInteraction(nullptr);
                explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Empty, 1493, "Empty corpse / No items");
            } else {
                if (isInCombat()) {
                    combatTacticsInvalidateMoveUndo();
                }
                actionLootCritter(gDude, target);
            }
        }
        break;
    default:
        break;
    }
}

int playerMoveTo(int tile, bool alternate)
{
    combatTacticsCancel();
    if (isInCombat()) {
        combatTacticsRecordMoveUndoSnapshot();
    }

    int actionPoints = isInCombat()
        ? _combat_free_move + gDude->data.critter.combat.ap
        : -1;

    bool run = settings.preferences.running != alternate;
    return run
        ? dudeRunToTile(tile, actionPoints)
        : dudeMoveToTile(tile, actionPoints);
}

void playerAttack(Object* target)
{
    combatTacticsInvalidateMoveUndo();
    if (target != nullptr) {
        if (settings.handheld.approach_attack && isInCombat()) {
            combatTacticsAttack(target);
        } else {
            combatTacticsCancel();
            _combat_attack_this(target);
        }
    }
}

void playerUseActiveItemOn(Object* target)
{
    combatTacticsInvalidateMoveUndo();
    combatTacticsCancel();

    Object* item;
    if (target == nullptr || interfaceGetActiveItem(&item) == -1) {
        return;
    }

    if (!isInCombat()) {
        _action_use_an_item_on_object(gDude, target, item);
        return;
    }

    HitMode hitMode = interfaceGetCurrentHand()
        ? HIT_MODE_RIGHT_WEAPON_PRIMARY
        : HIT_MODE_LEFT_WEAPON_PRIMARY;

    int actionPointsRequired = itemGetActionPointCost(gDude, hitMode, false);
    if (actionPointsRequired > gDude->data.critter.combat.ap) {
        return;
    }

    if (_action_use_an_item_on_object(gDude, target, item) != -1) {
        gDude->data.critter.combat.ap = std::max(gDude->data.critter.combat.ap - actionPointsRequired, 0);
        interfaceRenderActionPoints(gDude->data.critter.combat.ap, _combat_free_move);
        cheatRestoreDudeApIfEnabled();
    }
}

int playerUseSkillOn(Skill skill, Object* target)
{
    combatTacticsInvalidateMoveUndo();
    combatTacticsCancel();
    return actionUseSkill(gDude, target, skill);
}

void playerLook(Object* target)
{
    if (objectExamine(gDude, target) == -1) {
        objectLookAt(gDude, target);
    }
}

bool playerGetHitChance(Object* target, int* chance)
{
    return _combat_to_hit(target, chance);
}

int playerGetMoveCost(int tile)
{
    int distance = _make_path(gDude, gDude->tile, tile, nullptr, 1);
    if (distance == 0) {
        return -1;
    }

    return std::max(0, critterGetMovementPointCostAdjustedForCrippledLegs(gDude, distance) - _combat_free_move);
}

} // namespace fallout
