#include "touch_controls.h"

#include <math.h>
#include <stdio.h>

#include <algorithm>

#include "action_log.h"
#include "actions.h"
#include "art.h"
#include "color.h"
#include "combat.h"
#include "combat_tactics.h"
#include "content_config.h"
#include "critter.h"
#include "dev_autotest.h"
#include "door_targets.h"
#include "draw.h"
#include "exploration_ux.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_commands.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "gamepad_math.h"
#include "hud_layout.h"
#include "input.h"
#include "interface.h"
#include "item.h"
#include "map.h"
#include "map_hints.h"
#include "mouse.h"
#include "mui.h"
#include "mui_icons.h"
#include "mui_notify.h"
#include "mui_radial.h"
#include "mui_screens.h"
#include "mui_skin.h"
#include "object.h"
#include "animation.h"
#include "party_member.h"
#include "player_commands.h"
#include "proto.h"
#include "proto_instance.h"
#include "proto_types.h"
#include "settings.h"
#include "skill.h"
#include "stat.h"
#include "svga.h"
#include "tactical_view.h"
#include "tile.h"
#include "touch_hud.h"
#include "touch_log.h"
#include "window_manager.h"
#include "world_view.h"

namespace fallout {

enum TouchAction {
    TOUCH_ACTION_NONE,
    TOUCH_ACTION_MOVE,
    TOUCH_ACTION_USE,
    TOUCH_ACTION_ATTACK,
};

static constexpr int kRadialMenuMaxItems = GAME_MOUSE_ACTION_MENU_ITEM_COUNT - 1;

// Radial menu sizes, dp: button diameter, minimal distance from the center of
// the menu to button centers, extra space around buttons which still counts as
// a hit.
static constexpr float kRadialMenuButtonSizeDp = 54.0f;
static constexpr float kRadialMenuMinRadiusDp = 70.0f;
static constexpr float kRadialMenuHitSlopDp = 8.0f;

struct RadialMenu {
    bool open = false;
    Object* target = nullptr;

    // What it was opened on (see `radialMenuIsStale`).
    bool inCombat = false;
    int map = -1;
    int elevation = 0;

    // Screen point the menu was opened at (mouse cursor is placed there when
    // the action is performed).
    int anchorX = 0;
    int anchorY = 0;

    GameMouseActionMenuItem items[kRadialMenuMaxItems];
    int itemsLength = 0;

    // Index of the item in the list the menu was opened with.
    int itemSourceIndex[kRadialMenuMaxItems];

    // Modal menu returns selected item instead of performing it.
    bool modal = false;
    int result = -1;

    // Button centers in screen coordinates, button diameter.
    int itemX[kRadialMenuMaxItems];
    int itemY[kRadialMenuMaxItems];
    int itemSize = 0;

    // Menu center.
    int centerX = 0;
    int centerY = 0;

    int highlightedItem = -1;

    // The finger which opened the menu moved away from where it was. Menu
    // kept on screen may put a button under the finger, lifting it there
    // without sliding must not choose it.
    bool fingerMoved = false;
};

// Finger movement which starts choosing by sliding, dp.
static constexpr float kRadialMenuSlideStartDp = 12.0f;

static void radialMenuClose();

// Draws the radial menu with the mobile UI. Input stays in touch controls
// (the finger which opened the menu by long press belongs to them), except
// menus opened from mobile UI screens: the finger belongs to the mobile UI,
// the menu takes it there (`pointerInput`).
class RadialMenuScreen : public MuiScreen {
public:
    RadialMenuScreen()
    {
        modal = false;
    }

    void build(MuiContext& ui) override;
    void back() override { radialMenuClose(); }

    bool pointerInput = false;
    bool pointerWasDown = false;

private:
    void handlePointer(MuiContext& ui, float scale);
};

// Names of action menu items (shown while choosing), `game\ce.msg` 146 +
// item, indexed by `GAME_MOUSE_ACTION_MENU_ITEM_*`.
static constexpr int kActionNameMessageBase = 146;
static const char* const kActionNameFallbacks[GAME_MOUSE_ACTION_MENU_ITEM_COUNT] = {
    "Cancel",
    "Drop",
    "Inventory",
    "Look",
    "Rotate",
    "Talk",
    "Use",
    "Unload",
    "Use skill",
    "Push",
};

static RadialMenuScreen gRadialMenuScreen;

static void touchControlsSetGameMouseMode(GameMouseMode mode);
static TouchAction touchControlsGetActionAt(int worldX, int worldY, Object** targetPtr);
static TouchAction touchControlsGetActionFor(Object* target, Object** targetPtr);
static void touchControlsHandleTap(int x, int y);
static void touchControlsSnapTap(int x, int y, int* tile, TouchAction* action, Object** target);
static bool touchControlsSnapToItem(int x, int y, TouchAction* action, Object** target);
static void touchControlsStickToSelection(int x, int y, int worldX, int worldY, int* tile, TouchAction* action, Object** target);
static bool touchControlsGetBodyColumn(Object* critter, Rect* rect);
static Object* touchControlsFindItemNear(int x, int y);
static Object* touchControlsFindEnemyNear(int x, int y, int tile);
static bool touchControlsObjectExists(Object* object);
static void touchControlsPerform(TouchAction action, int tile, Object* target);
static void touchControlsSetPendingSelection(TouchAction action, Object* target, int tile, bool inCombat);
static void touchControlsClearSelection();
static bool radialMenuOpen(int x, int y);
static bool radialMenuOpenItems(const GameMouseActionMenuItem* items, int itemsLength, int x, int y);
static bool radialMenuIsStale();
static int radialMenuHitTest(int x, int y);
static void radialMenuHighlight(int index);
static void radialMenuSelect(int index);
static bool radialMenuHandleGesture(const Gesture* gesture);

// One finger drag moving the view.
// Tap magnets, radius in dp (physical size, so on zoomed out map they cover
// several tiles, on zoomed in map less than a tile):
// - tap near the tile dude goes to (or the tile selected in combat) is a tap
//   on that tile (second tap on the same tile runs / confirms the move);
static constexpr float kTileSnapRadiusDp = 24.0f;
// - with item highlight on (HUD), items have priority over the ground: a tap
//   on or near an item's sprite box uses the item (also in the tactical
//   view). Without highlight taps pick items by their pixels as the game
//   does, so dude can walk next to them.
static constexpr float kItemSnapRadiusDp = 24.0f;
// - in combat a tap on the ground picks an enemy on the tile it stands on
//   (can't be walked to anyway) or on its body: a narrow column over its
//   tile from the top of the sprite to the feet, half width in world pixels
//   (zooms with the map) - less than the 16 px to the centers of neighbour
//   tiles, so they can still be walked to (sprite boxes of wide critters
//   cover them).
static constexpr int kEnemyBodyHalfWidth = 12;
static constexpr int kEnemyBodyBelowFeet = 4;
// - in combat a second tap near the selection confirms it, before anything
//   else under the finger (`touchControlsStickToSelection`): the selected
//   tile within the tile magnet even under a critter's sprite (but not on a
//   critter's own tile - tapping it picks the critter); the selected enemy
//   on its pixels even under another one's sprite (no margin around it:
//   tiles next to it stay easy to pick).

static bool gPanActive = false;
static int gPanPrevX = 0;
static int gPanPrevY = 0;

// Two-finger pinch zoom gesture state over the map.
static bool gPinchActive = false;
static int gPinchPrevX = 0;
static int gPinchPrevY = 0;
static int gPinchPrevSpan = 0;

// Long press gesture over the map (its further events belong to us).
static bool gLongPressActive = false;

// Combat selection (or non-combat walk confirm) waiting for confirmation (second tap).
static TouchAction gPendingAction = TOUCH_ACTION_NONE;
static Object* gPendingTarget = nullptr;
static int gPendingTile = -1;
static Map gPendingMap = MAP_INVALID;
static MapElevation gPendingElevation = ELEVATION_INVALID;
static bool gPendingInCombat = false;

static RadialMenu gRadialMenu;

// Gamepad dual-mode exploration & world cursor state.
class GamepadCursorScreen : public MuiScreen {
public:
    GamepadCursorScreen()
    {
        modal = false;
    }

    bool isActive() override;
    bool isOverlayOnly() override { return true; }
    void build(MuiContext& ui) override;
};

static GamepadCursorScreen gGamepadCursorScreen;
static bool gGamepadCursorScreenPushed = false;

static unsigned int gGamepadLastTickMs = 0;
static bool gSteerMoveActive = false;
static int gLastSteerTile = -1;
static int gLastSteerRot = ROTATION_NE;

static bool gGamepadCursorInitialized = false;
static float gGamepadCursorWorldX = 0.0f;
static float gGamepadCursorWorldY = 0.0f;
static int gGamepadCursorTile = -1;
static Object* gGamepadSnappedTarget = nullptr;
static bool gRadialWasOpen = false;
static unsigned int gRadialOpenTimeMs = 0;
static bool gRadialStickUsed = false;
static bool gRadialLatched = false;
static bool gRadialHoldShoulder = false;
static GamepadButton gRadialTriggerBtn = GamepadButton::LB;
static bool gR3PressTracked = false;
static bool gR3MagnifierActive = false;
static bool gR3RestoringZoom = false;
static float gR3SavedZoom = 1.0f;
static bool gPrevCombatLtDown = false;
static Object* gLastSyncedCombatTarget = nullptr;
static int gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
static bool gTargetingConsumedGamepadFrame = false;
static bool gCameraManualPanOverride = false;
static int gLastFollowDudeTile = -1;
static unsigned int gLastDudeMotionMs = 0;
static unsigned int gLastCameraFollowTickMs = 0;

static void cancelR3Magnifier(bool immediate)
{
    gR3PressTracked = false;
    tacticalViewSetTempMagnifier(false);
    if (gR3MagnifierActive || gR3RestoringZoom) {
        if (immediate) {
            gR3MagnifierActive = false;
            gR3RestoringZoom = false;
            worldViewSetTemporaryZoom(gR3SavedZoom, screenGetWidth() * 0.5f, screenGetHeight() * 0.5f);
        } else {
            gR3MagnifierActive = false;
            gR3RestoringZoom = true;
        }
    }
}

static void touchControlsProcessGamepad(unsigned int nowMs);
static bool touchControlsViewMayMove();
static bool radialMenuOpenTarget(Object* target, int x, int y);

bool touchControlsIsEnabled()
{
#if FALLOUT_TOUCH_ONLY
    // Always on (touch.h): only the map's view has to exist (isoInit..isoExit).
    return worldViewIsEnabled();
#else
    return settings.touch.controls && worldViewIsEnabled();
#endif
}

bool touchControlsIsNative()
{
#if FALLOUT_TOUCH_ONLY
    return true;
#else
    return touchControlsIsEnabled() && muiIsEnabled();
#endif
}

// The last point touched on the map (scripts reading the mouse get it).
static bool gLastPointValid = false;
static int gLastPointX = 0;
static int gLastPointY = 0;

static void touchControlsSetLastPoint(int x, int y)
{
    gLastPointValid = true;
    gLastPointX = x;
    gLastPointY = y;
}

bool touchControlsGetLastPoint(int* x, int* y)
{
    if (!gLastPointValid) {
        return false;
    }
    *x = gLastPointX;
    *y = gLastPointY;
    return true;
}

// Scripts learn about taps and long presses on the map as they would about
// the mouse's left button (sfall `HOOK_MOUSECLICK`): holding it opens the
// action menu in the game, as a long press does.
static bool gScriptsButtonHeld = false;

static void touchControlsNotifyScripts(bool pressed)
{
    gScriptsButtonHeld = pressed;
    inputRunMouseClickHook(SDL_BUTTON_LEFT, pressed);
}

void touchControlsProcessGestures()
{
    tacticalViewUpdate();
    doorTargetsUpdate();

    if (radialMenuIsStale()) {
        radialMenuClose();
    }

    unsigned int nowMs = SDL_GetTicks();
    touchControlsProcessGamepad(nowMs);

    if (!touchControlsIsNative()) {
        return;
    }

    Gesture gesture;
    while (touch_get_gesture(&gesture)) {
        // Touch controls have no hidden multi-finger gestures (the game's
        // right button, shortcuts): only two finger pans (the view).
        if (gesture.numberOfTouches >= 2 && !(gesture.type == kPan && gesture.numberOfTouches == 2)) {
            touchLogGesture(gesture, TouchLogGestureFate::Ignored);
            continue;
        }

        // A tap or a long press made long ago isn't done now; movement of
        // the view and ends of what began are, keeping gestures whole.
        bool stale = SDL_GetTicks() - gesture.time > kTouchStaleMs;
        if (stale && (gesture.type == kTap || (gesture.type == kLongPress && gesture.state == kBegan))) {
            touchLogGesture(gesture, TouchLogGestureFate::Stale);
            continue;
        }

        touchLogGesture(gesture, TouchLogGestureFate::Handled);
        touchControlsHandleGesture(&gesture);

        // The long press let go (on the map or on the radial menu it
        // opened).
        if (gesture.type == kLongPress && gesture.state == kEnded && gScriptsButtonHeld) {
            touchControlsNotifyScripts(false);
        }
    }
}

#if !FALLOUT_TOUCH_ONLY
bool touchControlsWantsCursorWarp(int x, int y)
{
    return !(touchControlsIsEnabled() && worldViewIsWorldAt(x, y) && gameMouseIsMapScrollingEnabled());
}

// Distance (in screen pixels) within which small buttons catch touches.
static constexpr int kButtonTouchSlop = 14;

void touchControlsAdjustUiTouch(int* x, int* y)
{
    if (!touchControlsIsEnabled()) {
        return;
    }

    int buttonX;
    int buttonY;
    if (windowFindNearestButton(*x, *y, kButtonTouchSlop, &buttonX, &buttonY)) {
        *x = buttonX;
        *y = buttonY;
    }
}
#endif

void touchControlsMoveView(float dx, float dy, float zoomFactor, float anchorX, float anchorY)
{
    // Move the point under fingers along with them, then zoom around fingers'
    // new position.
    worldViewPanBy(dx, dy);
    if (zoomFactor != 1.0f) {
        worldViewZoomBy(zoomFactor, anchorX, anchorY);
    }
}

void touchControlsReset()
{
    // A long press forgotten (its end never came): scripts learn it's up.
    if (gScriptsButtonHeld) {
        touchControlsNotifyScripts(false);
    }

    radialMenuClose();
    touchControlsClearSelection();
    gPanActive = false;
    gPinchActive = false;
    gLongPressActive = false;

    gSteerMoveActive = false;
    gLastSteerTile = -1;
    gRadialWasOpen = false;
    gRadialOpenTimeMs = 0;
    gRadialStickUsed = false;
    gRadialLatched = false;
    gRadialHoldShoulder = false;
    muiRadialSetHoldFlickActive(false);
    gGamepadCursorInitialized = false;
    gGamepadCursorTile = -1;
    gGamepadSnappedTarget = nullptr;
    gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
    gTargetingConsumedGamepadFrame = false;
    gCameraManualPanOverride = false;
    gLastFollowDudeTile = -1;
    gLastDudeMotionMs = 0;
    gLastCameraFollowTickMs = 0;
    cancelR3Magnifier(true);

    if (touchControlsIsEnabled()) {
        int mode = gameMouseGetMode();
        if (mode == GAME_MOUSE_MODE_ARROW || mode == GAME_MOUSE_MODE_CROSSHAIR) {
            gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
        }
    }

    gameMouseObjectsHide();
}

bool touchControlsWantsGameMouseObjects()
{
    // Touch controls have no cursor, their hints are in map_hints.cc.
    return !touchControlsIsEnabled();
}

// The map's view may be moved and zoomed: while the game lets the map
// scroll, and also while it waits for its own animation over the map (its
// watch cursor: the dude changing weapons, a combat starting; on a
// computer the map doesn't scroll then). Not while a script holds the
// game's UI: a scene is seen as its authors meant it.
static bool touchControlsViewMayMove()
{
    if (isoIsDisabled() || gameUiIsDisabledByScript()) {
        return false;
    }
    return gameMouseIsMapScrollingEnabled() || gameMouseGetCursor() == MOUSE_CURSOR_WAIT_WATCH;
}

// Two fingers over the map move and zoom its view.
static bool touchControlsHandlePinch(const Gesture* gesture)
{
    if (gesture->state == kBegan) {
        // As one finger moving the view: over the map while it may scroll.
        gPinchActive = worldViewIsWorldAt(gesture->startX, gesture->startY) && touchControlsViewMayMove();
        if (gPinchActive) {
            worldViewBeginGesture();
        }

        // Count movement from the point where fingers touched the screen,
        // so the map doesn't lag behind them.
        gPinchPrevX = gesture->startX;
        gPinchPrevY = gesture->startY;
        gPinchPrevSpan = gesture->startSpan;
    }

    if (!gPinchActive) {
        return false;
    }

    float zoomFactor = gPinchPrevSpan > 0 && gesture->span > 0
        ? static_cast<float>(gesture->span) / gPinchPrevSpan
        : 1.0f;
    touchControlsMoveView(static_cast<float>(gesture->x - gPinchPrevX),
        static_cast<float>(gesture->y - gPinchPrevY),
        zoomFactor,
        static_cast<float>(gesture->x),
        static_cast<float>(gesture->y));

    gPinchPrevX = gesture->x;
    gPinchPrevY = gesture->y;
    gPinchPrevSpan = gesture->span;

    if (gesture->state == kEnded) {
        gPinchActive = false;
        worldViewEndGesture();
    }
    return true;
}

bool touchControlsHandleGesture(const Gesture* gesture)
{
    if (!touchControlsIsEnabled()) {
        return false;
    }

    if (gRadialMenu.open) {
        if (radialMenuHandleGesture(gesture)) {
            return true;
        }
    }

    switch (gesture->type) {
    case kPan:
        if (gesture->numberOfTouches == 2) {
            return touchControlsHandlePinch(gesture);
        }

        if (gesture->numberOfTouches != 1) {
            return false;
        }

        if (gesture->state == kBegan) {
            gPanActive = worldViewIsWorldAt(gesture->startX, gesture->startY) && touchControlsViewMayMove();
            if (!gPanActive) {
                return false;
            }

            // Count movement from the point where the finger touched the
            // screen, so the map doesn't lag behind the finger.
            gPanPrevX = gesture->startX;
            gPanPrevY = gesture->startY;
        }

        if (!gPanActive) {
            return false;
        }

        if (gesture->x != gPanPrevX || gesture->y != gPanPrevY) {
            gCameraManualPanOverride = true;
        }
        touchControlsMoveView(static_cast<float>(gesture->x - gPanPrevX), static_cast<float>(gesture->y - gPanPrevY), 1.0f, 0.0f, 0.0f);
        gPanPrevX = gesture->x;
        gPanPrevY = gesture->y;

        if (gesture->state == kEnded) {
            gPanActive = false;
        }
        return true;
    case kTap:
        if (gesture->numberOfTouches != 1) {
            return false;
        }

        if (!worldViewIsWorldAt(gesture->x, gesture->y) || !gameMouseIsMapInputEnabled()) {
            return false;
        }

        touchControlsSetLastPoint(gesture->x, gesture->y);
        if (touchControlsIsNative()) {
            touchControlsNotifyScripts(true);
            touchControlsNotifyScripts(false);
        }

        touchControlsHandleTap(gesture->x, gesture->y);
        return true;
    case kLongPress:
        if (gesture->numberOfTouches != 1) {
            return false;
        }

        if (gesture->state == kBegan) {
            gLongPressActive = worldViewIsWorldAt(gesture->x, gesture->y) && gameMouseIsMapInputEnabled();
            if (gLongPressActive) {
                touchControlsSetLastPoint(gesture->x, gesture->y);
                if (touchControlsIsNative()) {
                    touchControlsNotifyScripts(true);
                }

                // Long press on the ground does nothing.
                radialMenuOpen(gesture->x, gesture->y);
            }
            return gLongPressActive;
        }

        if (!gLongPressActive) {
            return false;
        }

        if (gesture->state == kEnded) {
            gLongPressActive = false;
        }
        return true;
    default:
        break;
    }

    return false;
}

static TouchControlsDragHandler* gDragHandler = nullptr;
static bool gDragHandlerActive = false;

void touchControlsSetDragHandler(TouchControlsDragHandler* handler)
{
    gDragHandler = handler;
    gDragHandlerActive = false;
}

bool touchControlsHandleUiDrag(const Gesture* gesture, int dx, int dy)
{
    if (!touchControlsIsEnabled() || gDragHandler == nullptr) {
        return false;
    }

    if (gesture->state == kBegan) {
        gDragHandlerActive = gDragHandler(gesture->startX, gesture->startY, 0, 0, true);

        // Movement before the drag was recognized.
        dx = gesture->x - gesture->startX;
        dy = gesture->y - gesture->startY;
    }

    if (!gDragHandlerActive) {
        return false;
    }

    gDragHandler(gesture->x, gesture->y, dx, dy, false);

    if (gesture->state == kEnded) {
        gDragHandlerActive = false;
    }

    return true;
}

bool touchControlsGetRadialMenuItemPosition(int menuItem, int* x, int* y)
{
    if (!gRadialMenu.open) {
        return false;
    }

    for (int index = 0; index < gRadialMenu.itemsLength; index++) {
        if (gRadialMenu.items[index] == menuItem) {
            *x = gRadialMenu.itemX[index];
            *y = gRadialMenu.itemY[index];
            return true;
        }
    }

    return false;
}

// Moves (hidden) mouse cursor, which is used by the game mouse code to find
// tile and objects to act upon.
static void touchControlsSetGameMouseMode(GameMouseMode mode)
{
    if (gameMouseGetMode() != mode) {
        gameMouseSetMode(mode);
    }
}

static void touchControlsSetPendingSelection(TouchAction action, Object* target, int tile, bool inCombat)
{
    gPendingAction = action;
    gPendingTarget = target;
    gPendingTile = tile;
    gPendingMap = mapGetCurrentMap();
    gPendingElevation = gElevation;
    gPendingInCombat = inCombat;
}

static void touchControlsClearSelection()
{
    gPendingAction = TOUCH_ACTION_NONE;
    gPendingTarget = nullptr;
    gPendingTile = -1;
    gPendingMap = MAP_INVALID;
    gPendingElevation = ELEVATION_INVALID;
    gPendingInCombat = false;
    mapHintsClearSelection();
}

// Decides what tap at a map point should do. Objects are the ones the mouse
// gets in arrow mode (`playerPrimaryTargetAt`), except that walls and
// decorations are walked to (look is in the radial menu) and enemies in combat
// are attacked, doors too when the weapon may change them (door_targets.h).
static TouchAction touchControlsGetActionAt(int worldX, int worldY, Object** targetPtr)
{
    return touchControlsGetActionFor(playerPrimaryTargetAt(worldX, worldY, gElevation), targetPtr);
}

// What a tap on [target] does (nullptr - the ground: a walk).
static TouchAction touchControlsGetActionFor(Object* target, Object** targetPtr)
{
    *targetPtr = nullptr;

    if (target == nullptr) {
        return TOUCH_ACTION_MOVE;
    }

    switch (FrmId(target).objectType()) {
    case OBJ_TYPE_CRITTER:
        if (target == gDude) {
            return TOUCH_ACTION_NONE;
        }

        *targetPtr = target;

        if (isInCombat() && !critterIsDead(target) && (!objectIsPartyMember(target) || !settings.enhancements.no_party_member_targets)) {
            return TOUCH_ACTION_ATTACK;
        }

        return TOUCH_ACTION_USE;
    case OBJ_TYPE_ITEM:
        *targetPtr = target;
        return TOUCH_ACTION_USE;
    case OBJ_TYPE_SCENERY:
        if (isInCombat() && doorTargetCanBeAttacked(target)) {
            *targetPtr = target;
            return TOUCH_ACTION_ATTACK;
        }
        if (_obj_action_can_use(target)) {
            *targetPtr = target;
            return TOUCH_ACTION_USE;
        }
        return TOUCH_ACTION_MOVE;
    default:
        return TOUCH_ACTION_MOVE;
    }
}

// The tactical view picks a critter by the tile it stands on (the figures,
// see-through, cover other tiles), a door that is a target by its tile too;
// else the object the game would act on without it, [object] (items, ladders,
// doors, bodies: #3, nothing could be picked up in combat), a standing
// critter's figure aside.
static Object* touchControlsTacticalPick(int worldX, int worldY, Object* object)
{
    int tile = tileFromScreenXY(worldX, worldY);
    Object* critter = tacticalViewCritterAt(tile);
    if (critter != nullptr) {
        return critter;
    }

    Object* door = doorTargetAt(tile);
    if (door != nullptr) {
        return door;
    }

    if (object != nullptr && FrmId(object).objectType() == OBJ_TYPE_CRITTER && !critterIsDead(object)) {
        return nullptr;
    }

    return object;
}

static void touchControlsHandleTap(int x, int y)
{
    int worldX;
    int worldY;
    worldViewScreenToWorld(x, y, &worldX, &worldY);

    // Skill or item waiting for a target (chosen in skilldex, HUD or
    // inventory): tap on an object uses it on the object, elsewhere cancels,
    // as the game's mouse code does.
    // The tactical view picks tiles: a critter by the tile it stands on.
    bool tactical = tacticalViewIsShown();
    int mode = gameMouseGetMode();
    if (!isInCombat() && !tactical && explorationUxTryDisambiguateTap(x, y)) {
        touchControlsClearSelection();
        return;
    }
    if (touchControlsIsTargetingMode(mode)) {
        touchControlsClearSelection();
        Object* object = playerObjectAt(worldX, worldY, OBJ_TYPE_INVALID, true, gElevation);
        if (tactical) {
            object = touchControlsTacticalPick(worldX, worldY, object);
        }
        if (object == nullptr) {
            mapHintsSetDestination(-1);
            mapHintsSetInteraction(nullptr);
            gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
        } else {
            touchControlsApplyActiveTargetingOn(object);
        }
        return;
    }

    Object* target;
    TouchAction action;
    int tile = tileFromScreenXY(worldX, worldY);
    if (tactical) {
        action = touchControlsGetActionFor(touchControlsTacticalPick(worldX, worldY, playerPrimaryTargetAt(worldX, worldY, gElevation)), &target);
        touchControlsSnapToItem(x, y, &action, &target);
    } else {
        action = touchControlsGetActionAt(worldX, worldY, &target);
        touchControlsSnapTap(x, y, &tile, &action, &target);
        if (isInCombat()) {
            touchControlsStickToSelection(x, y, worldX, worldY, &tile, &action, &target);
        }
    }

    if (!isInCombat()) {
        if (settings.handheld.touch_walk_confirm && action == TOUCH_ACTION_MOVE) {
            bool confirmed = !gPendingInCombat
                && gPendingAction == TOUCH_ACTION_MOVE
                && gPendingMap == mapGetCurrentMap()
                && gPendingElevation == gElevation
                && tileIsValid(gPendingTile)
                && tileDistanceBetween(tile, gPendingTile) <= 1;
            if (confirmed) {
                int targetTile = gPendingTile;
                touchControlsClearSelection();
                touchControlsPerform(TOUCH_ACTION_MOVE, targetTile, nullptr);
                return;
            }
            if (!tileIsValid(tile)) {
                touchControlsClearSelection();
                return;
            }
            touchControlsSetPendingSelection(TOUCH_ACTION_MOVE, nullptr, tile, false);
            touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
            mapHintsSetMoveTile(tile);
            return;
        }
        touchControlsClearSelection();
        touchControlsPerform(action, tile, target);
        return;
    }

    // In combat actions cost action points, so the first tap only selects
    // (hit chance or move cost shows up) and the second one confirms.
    bool confirmed = gPendingInCombat
        && gPendingMap == mapGetCurrentMap()
        && gPendingElevation == gElevation
        && action != TOUCH_ACTION_NONE
        && action == gPendingAction
        && (action == TOUCH_ACTION_MOVE ? tile == gPendingTile : target == gPendingTarget);

    if (confirmed) {
        touchControlsPerform(action, tile, target);

        // Selected enemy stays selected, so it can be attacked again with a
        // single tap.
        if (action != TOUCH_ACTION_ATTACK) {
            touchControlsClearSelection();
        }
        return;
    }

    touchControlsSetPendingSelection(action, target, tile, true);

    // Game mouse mode stays the game's targeting state (combat outlines of
    // critters in sight, cursor mode for scripts); nothing is drawn for it.
    switch (action) {
    case TOUCH_ACTION_ATTACK:
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_CROSSHAIR);
        mapHintsSetAttackTarget(target);
        if (settings.preferences.combat_looks) {
            playerLook(target);
        }
        break;
    case TOUCH_ACTION_USE:
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_ARROW);
        mapHintsSetUseTarget(target);
        break;
    case TOUCH_ACTION_MOVE:
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
        mapHintsSetMoveTile(tile);
        break;
    default:
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
        mapHintsClearSelection();
        break;
    }
}

static void touchControlsGetTileScreenCenter(int tile, int* x, int* y)
{
    int worldX;
    int worldY;
    tileToScreenXY(tile, &worldX, &worldY);
    worldViewWorldToScreen(worldX + 16, worldY + 8, x, y);
}

static float touchControlsDistanceToRect(int x, int y, const Rect& rect)
{
    int dx = std::max({ rect.left - x, 0, x - rect.right });
    int dy = std::max({ rect.top - y, 0, y - rect.bottom });
    return sqrtf(static_cast<float>(dx * dx + dy * dy));
}

// Changes tap at screen point ([x], [y]) on the ground to the item or tile it
// most likely means (see magnets above). Taps on objects are not changed.
static void touchControlsSnapTap(int x, int y, int* tile, TouchAction* action, Object** target)
{
    if (*action != TOUCH_ACTION_MOVE) {
        return;
    }

    if (isInCombat()) {
        Object* enemy = touchControlsFindEnemyNear(x, y, *tile);
        if (enemy != nullptr) {
            *action = TOUCH_ACTION_ATTACK;
            *target = enemy;
            return;
        }
    }

    if (touchControlsSnapToItem(x, y, action, target)) {
        return;
    }

    int previousTile = isInCombat()
        ? (gPendingAction == TOUCH_ACTION_MOVE ? gPendingTile : -1)
        : mapHintsGetDestination();
    if (previousTile != -1 && previousTile != *tile) {
        int tileX;
        int tileY;
        touchControlsGetTileScreenCenter(previousTile, &tileX, &tileY);
        float radius = kTileSnapRadiusDp * hudGetPixelsPerDp();
        float dx = static_cast<float>(tileX - x);
        float dy = static_cast<float>(tileY - y);
        if (dx * dx + dy * dy <= radius * radius) {
            *tile = previousTile;
        }
    }
}

// Item magnet (with highlight on, see magnets above): changes tap at screen
// point ([x], [y]) on the ground to the item near it.
static bool touchControlsSnapToItem(int x, int y, TouchAction* action, Object** target)
{
    if (*action != TOUCH_ACTION_MOVE) {
        return false;
    }

    Object* item = touchControlsFindItemNear(x, y);
    if (item == nullptr) {
        return false;
    }

    *action = TOUCH_ACTION_USE;
    *target = item;
    return true;
}

void touchControlsGetSelection(int* action, int* tile, Object** target)
{
    *action = gPendingAction;
    *tile = gPendingTile;
    *target = gPendingTarget;
}

// In combat a tap near the selection (tile or enemy) confirms it, whatever
// else is drawn under the finger (see magnets above).
static void touchControlsStickToSelection(int x, int y, int worldX, int worldY, int* tile, TouchAction* action, Object** target)
{
    int fingerTile = tileFromScreenXY(worldX, worldY);
    if (gPendingAction == TOUCH_ACTION_MOVE && gPendingTile != -1) {
        // A critter's own tile picks the critter (to switch to it).
        if (*action == TOUCH_ACTION_ATTACK && *target != nullptr && (*target)->tile == fingerTile) {
            return;
        }

        bool close = fingerTile == gPendingTile;
        if (!close) {
            int tileX;
            int tileY;
            touchControlsGetTileScreenCenter(gPendingTile, &tileX, &tileY);
            float radius = kTileSnapRadiusDp * hudGetPixelsPerDp();
            float dx = static_cast<float>(tileX - x);
            float dy = static_cast<float>(tileY - y);
            close = dx * dx + dy * dy <= radius * radius;
        }
        if (close) {
            *action = TOUCH_ACTION_MOVE;
            *tile = gPendingTile;
            *target = nullptr;
        }
        return;
    }

    if (gPendingAction == TOUCH_ACTION_ATTACK && *target != gPendingTarget && gPendingTarget != nullptr
        && touchControlsObjectExists(gPendingTarget) && !critterIsDead(gPendingTarget)
        && _obj_intersects_with(gPendingTarget, worldX, worldY) != OBJECT_NONE) {
        *action = TOUCH_ACTION_ATTACK;
        *target = gPendingTarget;
    }
}

// Nearest item or corpse on the ground whose sprite box on screen is within
// magnet radius. Box, not pixels: thin items (spear, knife) and flat corpses
// (splayed limbs, transparent gaps) are hard to hit. Loot-bearing outlined
// targets win over empty/unoutlined corpses when overlapping.
static Object* touchControlsFindItemNear(int x, int y)
{
    bool highlightActive = touchHudIsHighlightActive();
    float snapRadius = kItemSnapRadiusDp * hudGetPixelsPerDp();
    Object* bestLoot = nullptr;
    float bestLootDistance = snapRadius;
    Object* bestEmpty = nullptr;
    float bestEmptyDistance = snapRadius;

    for (Object* object = objectFindFirstAtElevation(gElevation); object != nullptr; object = objectFindNextAtElevation()) {
        if ((object->flags & OBJECT_HIDDEN) != 0) {
            continue;
        }

        ObjectType type = FrmId(object).objectType();
        bool outlined = highlightActive && objectHasVisibleOutline(object);
        bool hasLootOrAction = false;
        float maxDistance = -1.0f;

        if (type == OBJ_TYPE_ITEM) {
            if (!outlined) {
                continue;
            }
            maxDistance = snapRadius;
            if (itemGetType(object) == ITEM_TYPE_CONTAINER) {
                hasLootOrAction = objectIsLocked(object)
                    || object->sid != -1
                    || ProtoId(object) == ItemProtoTypeId::CarTrunk
                    || explorationUxObjectHasVisibleLoot(object);
            } else {
                hasLootOrAction = true;
            }
        } else if (type == OBJ_TYPE_CRITTER && critterIsDead(object)) {
            maxDistance = outlined ? snapRadius : 0.0f;
            hasLootOrAction = outlined && !critterFlagCheck(object, CRITTER_NO_STEAL) && explorationUxObjectHasVisibleLoot(object);
        } else {
            continue;
        }

        Rect worldRect;
        objectGetRect(object, &worldRect);

        Rect rect;
        worldViewWorldToScreen(worldRect.left, worldRect.top, &(rect.left), &(rect.top));
        worldViewWorldToScreen(worldRect.right, worldRect.bottom, &(rect.right), &(rect.bottom));

        float distance = touchControlsDistanceToRect(x, y, rect);
        if (distance > maxDistance) {
            continue;
        }

        if (hasLootOrAction) {
            if (bestLoot == nullptr || distance <= bestLootDistance) {
                bestLoot = object;
                bestLootDistance = distance;
            }
        } else {
            if (bestEmpty == nullptr || distance <= bestEmptyDistance) {
                bestEmpty = object;
                bestEmptyDistance = distance;
            }
        }
    }

    return bestLoot != nullptr ? bestLoot : bestEmpty;
}

// Screen rect of [critter]'s body column (see magnets above): from the top
// of its sprite to just below its feet, narrower than a tile.
static bool touchControlsGetBodyColumn(Object* critter, Rect* rect)
{
    int footX;
    int footY;
    if (tileToScreenXY(critter->tile, &footX, &footY) != 0) {
        return false;
    }
    footX += 16;
    footY += 8;

    Rect worldRect;
    objectGetRect(critter, &worldRect);
    worldViewWorldToScreen(footX - kEnemyBodyHalfWidth, worldRect.top, &(rect->left), &(rect->top));
    worldViewWorldToScreen(footX + kEnemyBodyHalfWidth, footY + kEnemyBodyBelowFeet, &(rect->right), &(rect->bottom));
    return true;
}

// Enemy (as `touchControlsGetActionAt` attacks) standing on [tile] or whose
// body column (see magnets above) contains ([x], [y]).
static Object* touchControlsFindEnemyNear(int x, int y, int tile)
{
    Object* nearest = nullptr;
    int nearestDistance = 0;
    for (Object* object = objectFindFirstAtElevation(gElevation); object != nullptr; object = objectFindNextAtElevation()) {
        if (FrmId(object).objectType() != OBJ_TYPE_CRITTER
            || object == gDude
            || (object->flags & OBJECT_HIDDEN) != 0
            || critterIsDead(object)
            || objectIsPartyMember(object)) {
            continue;
        }

        int distance = 0;
        if (object->tile != tile) {
            Rect body;
            if (!touchControlsGetBodyColumn(object, &body)
                || x < body.left || x > body.right || y < body.top || y > body.bottom) {
                continue;
            }
            distance = std::abs(x - (body.left + body.right) / 2);
        }

        if (nearest == nullptr || distance < nearestDistance) {
            nearest = object;
            nearestDistance = distance;
        }
    }

    return nearest;
}

static bool touchControlsObjectExists(Object* object)
{
    for (Object* candidate = objectFindFirstAtElevation(gElevation); candidate != nullptr; candidate = objectFindNextAtElevation()) {
        if (candidate == object) {
            return true;
        }
    }
    return false;
}

static void touchControlsPerform(TouchAction action, int tile, Object* target)
{
    static const char* const kActionNames[] = { "nothing", "move", "use", "attack" };
    actionLog("map tap: %s, tile %d%s", kActionNames[action], tile, actionLogObject(target));

    // A new command replaces the walk to the marked tile.
    if (action != TOUCH_ACTION_MOVE) {
        mapHintsSetDestination(-1);
    }

    switch (action) {
    case TOUCH_ACTION_MOVE:
        gCameraManualPanOverride = false;
        mapHintsSetInteraction(nullptr);
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
        // Tapping the same tile again runs (see `dudeMoveToTile`).
        if (playerMoveTo(tile, false) == 0) {
            mapHintsSetDestination(tile);
        } else if (gDude != nullptr && tileIsValid(tile) && tile != gDude->tile) {
            if (isInCombat() && gDude->data.critter.combat.ap + _combat_free_move <= 0) {
                explorationUxShowWorldFeedback(nullptr, tile, WorldFeedbackKind::Blocked, 1497, "Not enough AP");
            } else {
                explorationUxShowWorldFeedback(nullptr, tile, WorldFeedbackKind::Blocked, 1496, "Cannot reach");
            }
        }
        break;
    case TOUCH_ACTION_USE:
        gCameraManualPanOverride = false;
        mapHintsSetInteraction(target);
        playerPrimaryAction(target);
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
        break;
    case TOUCH_ACTION_ATTACK:
        gCameraManualPanOverride = false;
        mapHintsSetInteraction(nullptr);
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_CROSSHAIR);
        playerAttack(target);
        break;
    default:
        mapHintsSetInteraction(nullptr);
        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
        break;
    }
}

static bool radialMenuOpen(int x, int y)
{
    radialMenuClose();

    int worldX;
    int worldY;
    worldViewScreenToWorld(x, y, &worldX, &worldY);

    // The tactical view: the menu of the critter standing on the tile (else
    // of the object, as without it).
    bool tactical = tacticalViewIsShown();
    Object* target = playerObjectAt(worldX, worldY, OBJ_TYPE_INVALID, true, gElevation);
    if (tactical) {
        target = touchControlsTacticalPick(worldX, worldY, target);
    }

    // Item magnet (with highlight on), as for taps.
    Object* actionTarget;
    TouchAction action = tactical
        ? touchControlsGetActionFor(touchControlsTacticalPick(worldX, worldY, playerPrimaryTargetAt(worldX, worldY, gElevation)), &actionTarget)
        : touchControlsGetActionAt(worldX, worldY, &actionTarget);
    if (touchControlsSnapToItem(x, y, &action, &actionTarget)) {
        target = actionTarget;
    }

    return radialMenuOpenTarget(target, x, y);
}

static bool radialMenuOpenTarget(Object* target, int x, int y)
{
    if (target == nullptr) {
        return false;
    }

    GameMouseActionMenuItem items[GAME_MOUSE_ACTION_MENU_ITEM_COUNT - 1];
    int itemsLength = gameMouseBuildActionMenuItems(target, items);
    if (!radialMenuOpenItems(items, itemsLength, x, y)) {
        return false;
    }

    gRadialMenu.target = target;
    return true;
}

// Opens radial menu with action menu items around the point. Cancel item is
// left out (tapping outside of the menu cancels it).
static bool radialMenuOpenItems(const GameMouseActionMenuItem* items, int itemsLength, int x, int y)
{
    radialMenuClose();

    gRadialMenu.itemsLength = 0;
    for (int index = 0; index < itemsLength && gRadialMenu.itemsLength < kRadialMenuMaxItems; index++) {
        if (items[index] != GAME_MOUSE_ACTION_MENU_ITEM_CANCEL) {
            gRadialMenu.items[gRadialMenu.itemsLength] = items[index];
            gRadialMenu.itemSourceIndex[gRadialMenu.itemsLength] = index;
            gRadialMenu.itemsLength++;
        }
    }

    if (gRadialMenu.itemsLength == 0) {
        return false;
    }

    // Buttons are laid out on a circle around the finger, clockwise from the
    // top, with some space between them. Near screen edges they are spread
    // over the part of the circle that fits on screen (e.g. the lower arc at
    // the top edge), so the menu stays centered on the finger. Sizes are in
    // dp (physical size).
    float pixelsPerDp = hudGetPixelsPerDp();
    int buttonSize = static_cast<int>(lround(kRadialMenuButtonSizeDp * pixelsPerDp));
    double minRadius = kRadialMenuMinRadiusDp * pixelsPerDp;
    int count = gRadialMenu.itemsLength;

    HudMetrics metrics = hudMetricsGet();
    double margin = 4.0 * pixelsPerDp + buttonSize / 2.0;
    double left = metrics.insetLeft + margin;
    double top = metrics.insetTop + margin;
    double right = screenGetWidth() - metrics.insetRight - margin;
    double bottom = screenGetHeight() - metrics.insetBottom - margin;

    // Angle between neighbour buttons which keeps them apart.
    auto minStep = [&](double radius) {
        return 2.0 * asin(std::min(buttonSize * 1.12 / (2.0 * radius), 1.0));
    };

    auto fits = [&](double centerX, double centerY, double radius, double angle) {
        double pointX = centerX + radius * cos(angle);
        double pointY = centerY + radius * sin(angle);
        return pointX >= left && pointX <= right && pointY >= top && pointY <= bottom;
    };

    constexpr int kSamples = 180;
    const double sampleStep = 2.0 * M_PI / kSamples;

    int centerX = x;
    int centerY = y;
    bool placed = false;
    double radius = minRadius;
    double arcStart = 0.0;
    double arcLength = 0.0;
    bool fullCircle = false;

    // Grow radius a little if the free arc is too short.
    for (double tryRadius = minRadius; tryRadius <= minRadius * 1.6 && !placed; tryRadius += 4.0 * pixelsPerDp) {
        double full = std::max(tryRadius, count > 1 ? buttonSize * 1.12 / (2.0 * sin(M_PI / count)) : 0.0);

        // Longest run of angles (from the top, clockwise) with buttons on
        // screen.
        bool fitsAll = true;
        bool sampleFits[kSamples];
        for (int sample = 0; sample < kSamples; sample++) {
            sampleFits[sample] = fits(x, y, tryRadius, -M_PI / 2 + sample * sampleStep);
            fitsAll = fitsAll && sampleFits[sample] && fits(x, y, full, -M_PI / 2 + sample * sampleStep);
        }

        if (fitsAll) {
            radius = full;
            fullCircle = true;
            placed = true;
            break;
        }

        int bestStart = -1;
        int bestLength = 0;
        for (int sample = 0; sample < kSamples; sample++) {
            if (!sampleFits[sample] || sampleFits[(sample + kSamples - 1) % kSamples]) {
                continue;
            }
            int length = 0;
            while (length < kSamples && sampleFits[(sample + length) % kSamples]) {
                length++;
            }
            if (length > bestLength) {
                bestStart = sample;
                bestLength = length;
            }
        }

        double length = (bestLength - 1) * sampleStep;
        if (bestStart != -1 && (count == 1 || length >= (count - 1) * minStep(tryRadius))) {
            radius = tryRadius;
            arcStart = -M_PI / 2 + bestStart * sampleStep;
            arcLength = length;
            placed = true;
        }
    }

    if (!placed) {
        // Corner with many actions: move the menu off the edge.
        radius = std::max(minRadius, count > 1 ? buttonSize * 1.12 / (2.0 * sin(M_PI / count)) : 0.0);
        int extent = static_cast<int>(ceil(radius)) + buttonSize / 2 + 2;
        centerX = std::clamp(x, extent, std::max(screenGetWidth() - extent, extent));
        centerY = std::clamp(y, extent, std::max(screenGetHeight() - extent, extent));
        fullCircle = true;
    }

    for (int index = 0; index < count; index++) {
        double angle;
        if (fullCircle) {
            angle = -M_PI / 2 + 2.0 * M_PI * index / count;
        } else if (count == 1) {
            angle = arcStart + arcLength / 2.0;
        } else {
            // Compact group in the middle of the free arc.
            double step = std::min(arcLength / (count - 1), std::max(minStep(radius) * 1.15, 2.0 * M_PI / (count + 2)));
            step = std::min(step, arcLength / (count - 1));
            double groupStart = arcStart + (arcLength - step * (count - 1)) / 2.0;
            angle = groupStart + step * index;
        }

        gRadialMenu.itemX[index] = centerX + static_cast<int>(lround(radius * cos(angle)));
        gRadialMenu.itemY[index] = centerY + static_cast<int>(lround(radius * sin(angle)));
    }

    gRadialMenu.itemSize = buttonSize;
    gRadialMenu.centerX = centerX;
    gRadialMenu.centerY = centerY;
    gRadialMenu.open = true;
    gRadialMenu.inCombat = isInCombat();
    gRadialMenu.map = gMapHeader.index;
    gRadialMenu.elevation = gElevation;
    gRadialMenu.target = nullptr;
    gRadialMenu.anchorX = x;
    gRadialMenu.anchorY = y;
    gRadialMenu.highlightedItem = -1;
    gRadialMenu.fingerMoved = false;

    muiPush(&gRadialMenuScreen);

    return true;
}

int touchControlsChooseActionMenuItem(const GameMouseActionMenuItem* items, int itemsLength, int x, int y)
{
    if (!radialMenuOpenItems(items, itemsLength, x, y)) {
        return -1;
    }

    // Menu is opened by long press, the same finger may choose by sliding.
    // Over a mobile UI screen the finger is the mobile UI's.
    bool pointerInput = muiHasModal();
    gRadialMenuScreen.pointerInput = pointerInput;
    gRadialMenuScreen.pointerWasDown = true;
    gRadialMenuScreen.modal = pointerInput;
    gLongPressActive = !pointerInput;
    gRadialMenu.modal = true;
    gRadialMenu.result = -1;

    while (gRadialMenu.open) {
        sharedFpsLimiter.mark();

        inputGetInput();

        devAutotestTick();

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            radialMenuClose();
            break;
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    gRadialMenu.modal = false;
    gLongPressActive = false;
    gRadialMenuScreen.pointerInput = false;
    gRadialMenuScreen.modal = false;

    return gRadialMenu.result;
}

static void radialMenuClose()
{
    if (gRadialMenu.open) {
        muiRemove(&gRadialMenuScreen);
        gRadialMenu.open = false;
    }

    gRadialMenu.target = nullptr;
    gRadialMenu.itemsLength = 0;
    gRadialMenu.highlightedItem = -1;
}

bool touchControlsIsRadialMenuOpen()
{
    return gRadialMenu.open;
}

void touchControlsCloseRadialMenu()
{
    radialMenuClose();
}

// The map's menu lasts as long as the map takes input: what starts under it
// (a talk the dude walked to, a window) would stay behind the menu, which is
// the top screen and takes the touches. A combat offers other actions, another
// map or elevation has no such target.
static bool radialMenuIsStale()
{
    if (!gRadialMenu.open || gRadialMenu.modal) {
        return false;
    }

    return !gameMouseIsMapInputEnabled()
        || muiHasModal()
        || isInCombat() != gRadialMenu.inCombat
        || gMapHeader.index != gRadialMenu.map
        || gElevation != gRadialMenu.elevation;
}

static MuiIcon radialMenuIcon(int menuItem)
{
    switch (menuItem) {
    case GAME_MOUSE_ACTION_MENU_ITEM_DROP:
        return MuiIcon::Drop;
    case GAME_MOUSE_ACTION_MENU_ITEM_INVENTORY:
        return MuiIcon::Inventory;
    case GAME_MOUSE_ACTION_MENU_ITEM_LOOK:
        return MuiIcon::Look;
    case GAME_MOUSE_ACTION_MENU_ITEM_ROTATE:
        return MuiIcon::Rotate;
    case GAME_MOUSE_ACTION_MENU_ITEM_TALK:
        return MuiIcon::Talk;
    case GAME_MOUSE_ACTION_MENU_ITEM_USE:
        return MuiIcon::Use;
    case GAME_MOUSE_ACTION_MENU_ITEM_UNLOAD:
        return MuiIcon::Unload;
    case GAME_MOUSE_ACTION_MENU_ITEM_USE_SKILL:
        return MuiIcon::Skills;
    case GAME_MOUSE_ACTION_MENU_ITEM_PUSH:
        return MuiIcon::Push;
    default:
        return MuiIcon::Cancel;
    }
}

void RadialMenuScreen::build(MuiContext& ui)
{
    if (!gRadialMenu.open) {
        return;
    }

    const MuiTheme& theme = muiTheme();

    // Screen (logical) to output pixels.
    int screenW = screenGetWidth();
    int screenH = screenGetHeight();
    if (screenW <= 0 || screenH <= 0) {
        return;
    }
    float scale = ui.screenRect().w / static_cast<float>(screenW);
    float appear = ui.appear();
    float centerX = gRadialMenu.centerX * scale;
    float centerY = gRadialMenu.centerY * scale;
    float radius = gRadialMenu.itemSize * scale / 2.0f;

    // Buttons fly out of the center while appearing.
    float spread = 0.6f + 0.4f * appear;
    Uint8 alpha = static_cast<Uint8>(255 * std::min(appear * 1.5f, 1.0f));

    if (pointerInput) {
        handlePointer(ui, scale);
        if (!gRadialMenu.open) {
            return;
        }
    }

    muiFillCircle(centerX, centerY, ui.dp(6.0f), theme.accent.withAlpha(static_cast<Uint8>(alpha * 0.8f)));

    int highlightedItem = -1;
    float highlightedX = 0.0f;
    float highlightedY = 0.0f;
    float highlightedRadius = 0.0f;

    for (int index = 0; index < gRadialMenu.itemsLength; index++) {
        bool highlighted = index == gRadialMenu.highlightedItem;
        float x = centerX + (gRadialMenu.itemX[index] * scale - centerX) * spread;
        float y = centerY + (gRadialMenu.itemY[index] * scale - centerY) * spread;
        float buttonRadius = highlighted ? radius * 1.1f : radius;

        MuiColor fill = highlighted ? theme.buttonPressed : theme.button;
        muiFillCircle(x, y, buttonRadius, fill.withAlpha(static_cast<Uint8>(fill.a * alpha / 255)));
        muiStrokeCircle(x, y, buttonRadius, ui.dp(highlighted ? 2.5f : theme.borderWidth), (highlighted ? theme.accent : theme.buttonBorder).withAlpha(alpha));
        ui.mark("radial." + std::to_string(gRadialMenu.items[index]), { x - buttonRadius, y - buttonRadius, buttonRadius * 2.0f, buttonRadius * 2.0f });

        MuiColor iconColor = highlighted ? theme.buttonText : theme.accent;
        muiDrawIcon(radialMenuIcon(gRadialMenu.items[index]), x, y, buttonRadius * 0.9f, iconColor.withAlpha(alpha));

        if (highlighted) {
            highlightedX = x;
            highlightedY = y;
            highlightedRadius = buttonRadius;
            highlightedItem = gRadialMenu.items[index];
        }
    }

    // Name of the action under the finger, below the button (above it at the
    // bottom edge).
    if (highlightedItem >= 0 && highlightedItem < GAME_MOUSE_ACTION_MENU_ITEM_COUNT) {
        std::u32string name = muiDecodeGameText(muiText(kActionNameMessageBase + highlightedItem, kActionNameFallbacks[highlightedItem]));
        float size = ui.dp(14.0f);
        float padding = ui.dp(8.0f);
        float width = muiTextWidth(name, size) + padding * 2.0f;
        float height = muiLineHeight(size) + ui.dp(6.0f);
        float gap = ui.dp(6.0f);
        float y = highlightedY + highlightedRadius + gap;
        if (y + height > ui.screenRect().bottom()) {
            y = highlightedY - highlightedRadius - gap - height;
        }
        float x = std::clamp(highlightedX - width / 2.0f, 0.0f, std::max(0.0f, ui.screenRect().w - width));
        MuiRect label = { x, y, width, height };
        muiFillRoundRect(label, ui.dp(6.0f), theme.panel.withAlpha(alpha));
        muiStrokeRoundRect(label, ui.dp(6.0f), ui.dp(1.0f), theme.accent.withAlpha(alpha));
        muiDrawTextAligned(name, label, size, theme.text.withAlpha(alpha), MuiAlign::Center, MuiAlign::Center);
    }
}

// Menu over a mobile UI screen: the finger which opened it may slide to a
// button and lift there; lifted without sliding the menu stays, then a tap
// chooses a button or closes the menu.
void RadialMenuScreen::handlePointer(MuiContext& ui, float scale)
{
    if (!ui.isInteractive) {
        return;
    }

    int x = static_cast<int>(ui.pointerX() / scale);
    int y = static_cast<int>(ui.pointerY() / scale);
    bool down = ui.pointerDown();

    if (down) {
        if (!pointerWasDown) {
            // New touch after the menu stayed: buttons respond at once.
            gRadialMenu.fingerMoved = true;
        } else {
            float slide = kRadialMenuSlideStartDp * hudGetPixelsPerDp();
            if (std::abs(x - gRadialMenu.anchorX) > slide || std::abs(y - gRadialMenu.anchorY) > slide) {
                gRadialMenu.fingerMoved = true;
            }
        }
        radialMenuHighlight(gRadialMenu.fingerMoved ? radialMenuHitTest(x, y) : -1);
    } else if (pointerWasDown) {
        int index = gRadialMenu.fingerMoved ? radialMenuHitTest(x, y) : -1;
        if (index != -1) {
            radialMenuSelect(index);
        } else if (gRadialMenu.fingerMoved) {
            radialMenuClose();
        }
    }

    pointerWasDown = down;
}

static int radialMenuHitTest(int x, int y)
{
    float hitRadius = gRadialMenu.itemSize / 2.0f + kRadialMenuHitSlopDp * hudGetPixelsPerDp();

    int nearest = -1;
    float nearestDistance = hitRadius * hitRadius;
    for (int index = 0; index < gRadialMenu.itemsLength; index++) {
        float dx = static_cast<float>(x - gRadialMenu.itemX[index]);
        float dy = static_cast<float>(y - gRadialMenu.itemY[index]);
        float distance = dx * dx + dy * dy;
        if (distance <= nearestDistance) {
            nearest = index;
            nearestDistance = distance;
        }
    }

    return nearest;
}

static void radialMenuHighlight(int index)
{
    gRadialMenu.highlightedItem = index;
}

static void radialMenuSelect(int index)
{
    if (gRadialMenu.modal) {
        gRadialMenu.result = gRadialMenu.itemSourceIndex[index];
        radialMenuClose();
        return;
    }

    Object* target = gRadialMenu.target;
    GameMouseActionMenuItem menuItem = gRadialMenu.items[index];

    radialMenuClose();

    // The object may be gone while the menu was open.
    if (!touchControlsObjectExists(target)) {
        return;
    }

    // Actions on the object (look and turning dude aren't).
    if (menuItem != GAME_MOUSE_ACTION_MENU_ITEM_LOOK
        && menuItem != GAME_MOUSE_ACTION_MENU_ITEM_ROTATE
        && menuItem != GAME_MOUSE_ACTION_MENU_ITEM_CANCEL) {
        mapHintsSetDestination(-1);
        mapHintsSetInteraction(target);
    }

    actionLog("map menu: %s%s", menuItem >= 0 && menuItem < GAME_MOUSE_ACTION_MENU_ITEM_COUNT ? kActionNameFallbacks[menuItem] : "?",
        actionLogObject(target));
    gameMouseExecuteActionMenuItem(target, menuItem);
}

// Handles gestures while radial menu is open, returns true if the gesture was
// consumed.
static bool radialMenuHandleGesture(const Gesture* gesture)
{
    switch (gesture->type) {
    case kLongPress:
        if (gLongPressActive) {
            // The finger which opened the menu slides over its buttons,
            // lifting it over a button selects it.
            float slide = kRadialMenuSlideStartDp * hudGetPixelsPerDp();
            if (std::abs(gesture->x - gRadialMenu.anchorX) > slide || std::abs(gesture->y - gRadialMenu.anchorY) > slide) {
                gRadialMenu.fingerMoved = true;
            }

            int index = gRadialMenu.fingerMoved ? radialMenuHitTest(gesture->x, gesture->y) : -1;
            if (gesture->state == kEnded) {
                gLongPressActive = false;
                if (index != -1) {
                    radialMenuSelect(index);
                }
            } else {
                radialMenuHighlight(index);
            }
            return true;
        }

        radialMenuClose();
        return false;
    case kTap: {
        int index = radialMenuHitTest(gesture->x, gesture->y);
        if (index != -1) {
            radialMenuSelect(index);
        } else {
            radialMenuClose();
        }
        return true;
    }
    default:
        // Anything else (moving the view) closes the menu and is handled as
        // usual.
        radialMenuClose();
        return false;
    }
}

namespace {

    constexpr float kGamepadPanSpeedDpPerSec = 540.0f;
    constexpr float kGamepadCursorSpeedDpPerSec = 360.0f;
    constexpr float kGamepadMagnetRadiusDp = 36.0f;
    constexpr float kGamepadZoomRatePerSec = 1.45f;
    constexpr float kGamepadDirectThreshold = 0.22f;
    constexpr float kGamepadRunThreshold = 0.72f;

    // Normalized screen vectors matching Fallout's 6 hex directions (_off_tile, dword_51D984).
    constexpr float kHexDirX[ROTATION_COUNT] = { 0.8f, 1.0f, 0.8f, -0.8f, -1.0f, -0.8f };
    constexpr float kHexDirY[ROTATION_COUNT] = { -0.6f, 0.0f, 0.6f, 0.6f, 0.0f, -0.6f };

    bool isGamepadInteractableObject(Object* obj, bool combatMode)
    {
        if (obj == nullptr || obj == gDude || obj->elevation != gElevation || (obj->flags & OBJECT_HIDDEN) != 0) {
            return false;
        }
        switch (FrmId(obj).objectType()) {
        case OBJ_TYPE_CRITTER:
            if (combatMode) {
                return !critterIsDead(obj) && (!objectIsPartyMember(obj) || !settings.enhancements.no_party_member_targets);
            }
            return true;
        case OBJ_TYPE_ITEM:
            return !combatMode;
        case OBJ_TYPE_SCENERY:
            if (combatMode) {
                return doorTargetCanBeAttacked(obj);
            }
            return _obj_action_can_use(obj);
        default:
            return false;
        }
    }

    bool getObjectScreenAnchor(Object* obj, int* outX, int* outY)
    {
        if (obj == nullptr) {
            return false;
        }
        Rect worldRect;
        objectGetRect(obj, &worldRect);
        int left, top, right, bottom;
        worldViewWorldToScreen(worldRect.left, worldRect.top, &left, &top);
        worldViewWorldToScreen(worldRect.right, worldRect.bottom, &right, &bottom);
        *outX = (left + right) / 2;
        *outY = (top + bottom) / 2;
        return true;
    }

    float screenDistanceToObject(int sx, int sy, Object* obj)
    {
        Rect worldRect;
        objectGetRect(obj, &worldRect);
        Rect screenRect;
        worldViewWorldToScreen(worldRect.left, worldRect.top, &(screenRect.left), &(screenRect.top));
        worldViewWorldToScreen(worldRect.right, worldRect.bottom, &(screenRect.right), &(screenRect.bottom));
        return touchControlsDistanceToRect(sx, sy, screenRect);
    }

    Object* findMagnetTargetNearScreen(int sx, int sy, float maxRadiusPx, bool combatMode, int mouseMode = GAME_MOUSE_MODE_INVALID)
    {
        bool targeting = touchControlsIsTargetingMode(mouseMode);
        Object* best = nullptr;
        float bestDist = maxRadiusPx;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            bool ok = targeting
                ? touchControlsIsSkillTargetable(obj, mouseMode)
                : isGamepadInteractableObject(obj, combatMode);
            if (!ok) {
                continue;
            }
            float d = screenDistanceToObject(sx, sy, obj);
            if (d <= bestDist) {
                if (d == bestDist && best != nullptr) {
                    int bx = 0, by = 0, ox = 0, oy = 0;
                    getObjectScreenAnchor(best, &bx, &by);
                    getObjectScreenAnchor(obj, &ox, &oy);
                    float dcBest = hypotf(static_cast<float>(bx - sx), static_cast<float>(by - sy));
                    float dcObj = hypotf(static_cast<float>(ox - sx), static_cast<float>(oy - sy));
                    if (dcObj >= dcBest) {
                        continue;
                    }
                }
                best = obj;
                bestDist = d;
            }
        }
        return best;
    }

    void snapCursorToObject(Object* obj)
    {
        if (obj == nullptr) {
            return;
        }
        Rect worldRect;
        objectGetRect(obj, &worldRect);
        gGamepadCursorWorldX = (worldRect.left + worldRect.right) * 0.5f;
        gGamepadCursorWorldY = (worldRect.top + worldRect.bottom) * 0.5f;
        gGamepadCursorTile = tileIsValid(obj->tile)
            ? obj->tile
            : tileFromScreenXY(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)));
        gGamepadCursorInitialized = true;
        gGamepadSnappedTarget = obj;
    }

    std::u32string activeTargetingActionLabel(int mouseMode)
    {
        if (mouseMode == GAME_MOUSE_MODE_USE_CROSSHAIR) {
            Object* item = nullptr;
            if (interfaceGetActiveItem(&item) != -1 && item != nullptr) {
                const char* itemName = itemGetName(item);
                if (itemName != nullptr && itemName[0] != '\0') {
                    return muiDecodeGameText(itemName);
                }
            }
            return muiDecodeGameText(muiText(1324, "Use Item"));
        }
        if (mouseMode >= FIRST_GAME_MOUSE_MODE_SKILL && mouseMode < GAME_MOUSE_MODE_COUNT) {
            Skill skill = gameMouseGetModeSkill(mouseMode);
            if (skill != SKILL_INVALID) {
                const char* skName = skillGetName(skill);
                if (skName != nullptr && skName[0] != '\0') {
                    return muiDecodeGameText(skName);
                }
            }
        }
        return std::u32string();
    }

    void panCameraToKeepObjectVisible(Object* obj)
    {
        if (obj == nullptr || !touchControlsViewMayMove()) {
            return;
        }
        int sx = 0;
        int sy = 0;
        if (!getObjectScreenAnchor(obj, &sx, &sy)) {
            return;
        }
        int screenW = screenGetWidth();
        int screenH = screenGetVisibleHeight();
        int margin = static_cast<int>(lroundf(44.0f * hudGetPixelsPerDp()));
        float panX = 0.0f;
        float panY = 0.0f;
        if (sx < margin) {
            panX = static_cast<float>(margin - sx);
        } else if (sx > screenW - margin) {
            panX = static_cast<float>((screenW - margin) - sx);
        }
        if (sy < margin) {
            panY = static_cast<float>(margin - sy);
        } else if (sy > screenH - margin) {
            panY = static_cast<float>((screenH - margin) - sy);
        }
        if (panX != 0.0f || panY != 0.0f) {
            worldViewPanBy(panX, panY);
        }
    }

    Object* findInitialSkillTarget(int mouseMode)
    {
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return nullptr;
        }

        auto isHealingItem = [](Object* item) -> bool {
            if (item == nullptr) {
                return false;
            }
            if (itemGetType(item) == ITEM_TYPE_DRUG) {
                return true;
            }
            ProtoId pid = ProtoId(item);
            return pid == ItemProtoTypeId::FirstAidKit
                || pid == ItemProtoTypeId::DoctorsBag
                || pid == ItemProtoTypeId::FieldMedicsFirstAidKit
                || pid == ItemProtoTypeId::ParamedicsBag;
        };

        bool isHealMode = (mouseMode == GAME_MOUSE_MODE_USE_FIRST_AID || mouseMode == GAME_MOUSE_MODE_USE_DOCTOR);
        if (!isHealMode && mouseMode == GAME_MOUSE_MODE_USE_CROSSHAIR) {
            Object* activeItem = nullptr;
            if (interfaceGetActiveItem(&activeItem) != -1 && isHealingItem(activeItem)) {
                isHealMode = true;
            }
        }

        if (isHealMode) {
            auto isInjuredOrCrippled = [](Object* c) {
                if (c == nullptr || critterIsDead(c)) {
                    return false;
                }
                int hp = critterGetHitPoints(c);
                int maxHp = critterGetStat(c, STAT_MAXIMUM_HIT_POINTS);
                if (hp < maxHp) {
                    return true;
                }
                int dmg = c->data.critter.combat.results;
                return (dmg & (DAM_CRIP | DAM_BLIND)) != DAM_NONE;
            };

            if (touchControlsIsSkillTargetable(gDude, mouseMode) && isInjuredOrCrippled(gDude)) {
                return gDude;
            }

            Object* bestParty = nullptr;
            int bestMissingHp = 0;
            for (Object* member : get_all_party_members_objects(false)) {
                if (member == nullptr || member == gDude || !touchControlsIsSkillTargetable(member, mouseMode)) {
                    continue;
                }
                if (tileDistanceBetween(gDude->tile, member->tile) > 12) {
                    continue;
                }
                if (isInjuredOrCrippled(member)) {
                    int missing = std::max(1, critterGetStat(member, STAT_MAXIMUM_HIT_POINTS) - critterGetHitPoints(member));
                    if (bestParty == nullptr || missing > bestMissingHp) {
                        bestParty = member;
                        bestMissingHp = missing;
                    }
                }
            }
            if (bestParty != nullptr) {
                return bestParty;
            }
            if (touchControlsIsSkillTargetable(gDude, mouseMode)) {
                return gDude;
            }
        }

        Object* currentPref = gGamepadSnappedTarget != nullptr ? gGamepadSnappedTarget : explorationUxGetAdsorbedTarget();

        if (mouseMode == GAME_MOUSE_MODE_USE_STEAL) {
            constexpr int kStealNpcMaxHexes = 6;
            auto isNonHostileLivingNpc = [](Object* obj) -> bool {
                return obj != nullptr
                    && obj != gDude
                    && FrmId(obj).objectType() == OBJ_TYPE_CRITTER
                    && !critterIsDead(obj)
                    && !combatTacticsIsEnemy(obj);
            };
            if (currentPref != nullptr
                && touchControlsObjectExists(currentPref)
                && touchControlsIsSkillTargetable(currentPref, mouseMode)
                && isNonHostileLivingNpc(currentPref)
                && tileDistanceBetween(gDude->tile, currentPref->tile) <= kStealNpcMaxHexes) {
                return currentPref;
            }

            Object* bestNpc = nullptr;
            int bestNpcDist = kStealNpcMaxHexes + 1;
            Object* bestFallback = nullptr;
            int bestFallbackScore = 1000000;
            for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
                if (!touchControlsIsSkillTargetable(obj, mouseMode)) {
                    continue;
                }
                int dist = tileDistanceBetween(gDude->tile, obj->tile);
                if (isNonHostileLivingNpc(obj) && dist <= kStealNpcMaxHexes) {
                    if (bestNpc == nullptr || dist < bestNpcDist) {
                        bestNpc = obj;
                        bestNpcDist = dist;
                    }
                    continue;
                }
                if (dist <= 8) {
                    int score = dist * 10;
                    if (obj == currentPref) {
                        score -= 25;
                    }
                    if (FrmId(obj).objectType() == OBJ_TYPE_CRITTER && combatTacticsIsEnemy(obj)) {
                        score += 200;
                    }
                    if (score < bestFallbackScore) {
                        bestFallbackScore = score;
                        bestFallback = obj;
                    }
                }
            }
            if (bestNpc != nullptr) {
                return bestNpc;
            }
            if (bestFallback != nullptr) {
                return bestFallback;
            }
            return (currentPref != nullptr && touchControlsObjectExists(currentPref) && touchControlsIsSkillTargetable(currentPref, mouseMode))
                ? currentPref
                : nullptr;
        }

        if (currentPref != nullptr
            && currentPref != gDude
            && touchControlsObjectExists(currentPref)
            && touchControlsIsSkillTargetable(currentPref, mouseMode)) {
            if (mouseMode != GAME_MOUSE_MODE_USE_LOCKPICK || objectIsLocked(currentPref)) {
                return currentPref;
            }
        }

        constexpr int kTargetSearchMaxHexes = 8;
        Object* best = nullptr;
        int bestScore = 1000000;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (obj == gDude || !touchControlsIsSkillTargetable(obj, mouseMode)) {
                continue;
            }
            int dist = tileDistanceBetween(gDude->tile, obj->tile);
            if (dist > kTargetSearchMaxHexes) {
                continue;
            }
            int score = dist * 10;
            if (obj == currentPref) {
                score -= 25;
            }
            ObjectType objType = FrmId(obj).objectType();
            if (mouseMode == GAME_MOUSE_MODE_USE_LOCKPICK && objectIsLocked(obj)) {
                score -= 80;
            } else if (mouseMode == GAME_MOUSE_MODE_USE_CROSSHAIR
                && (objType == OBJ_TYPE_SCENERY
                    || (objType == OBJ_TYPE_ITEM && itemGetType(obj) == ITEM_TYPE_CONTAINER)
                    || objType == OBJ_TYPE_WALL
                    || objType == OBJ_TYPE_MISC)) {
                score -= 20;
            }
            if (score < bestScore) {
                bestScore = score;
                best = obj;
            }
        }
        if (best != nullptr) {
            return best;
        }
        return (currentPref != nullptr
                && currentPref != gDude
                && touchControlsObjectExists(currentPref)
                && touchControlsIsSkillTargetable(currentPref, mouseMode))
            ? currentPref
            : nullptr;
    }

    void cycleGamepadSkillTarget(int dir, int mouseMode)
    {
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return;
        }

        struct Candidate {
            Object* obj;
            int sx;
            int sy;
            int dist;
        };

        int screenW = screenGetWidth();
        int screenH = screenGetVisibleHeight();
        std::vector<Candidate> list;
        for (Object* obj = objectFindFirstAtElevation(gElevation); obj != nullptr; obj = objectFindNextAtElevation()) {
            if (!touchControlsIsSkillTargetable(obj, mouseMode)) {
                continue;
            }
            int sx = 0;
            int sy = 0;
            if (!getObjectScreenAnchor(obj, &sx, &sy)) {
                continue;
            }
            int dist = tileDistanceBetween(gDude->tile, obj->tile);
            bool onScreen = (sx >= -24 && sx <= screenW + 24 && sy >= -24 && sy <= screenH + 24);
            if (!onScreen && dist > 14) {
                continue;
            }
            list.push_back({ obj, sx, sy, dist });
        }

        if (list.empty()) {
            soundPlayFile("iisxxxx1");
            explorationUxShowWorldFeedback(gDude, gDude->tile, WorldFeedbackKind::Info, 1308, "Target");
            return;
        }

        std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) {
            if (a.sx != b.sx) {
                return a.sx < b.sx;
            }
            if (a.sy != b.sy) {
                return a.sy < b.sy;
            }
            if (a.dist != b.dist) {
                return a.dist < b.dist;
            }
            return a.obj < b.obj;
        });

        int count = static_cast<int>(list.size());
        int currentIndex = -1;
        for (int i = 0; i < count; i++) {
            if (list[i].obj == gGamepadSnappedTarget) {
                currentIndex = i;
                break;
            }
        }

        int nextIndex = 0;
        if (currentIndex >= 0) {
            int step = dir >= 0 ? 1 : -1;
            nextIndex = (currentIndex + step + count) % count;
        } else {
            int curSx = screenW / 2;
            int curSy = screenH / 2;
            if (gGamepadCursorInitialized) {
                worldViewWorldToScreen(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)), &curSx, &curSy);
            }
            float bestDistSq = 1e18f;
            for (int i = 0; i < count; i++) {
                float dx = static_cast<float>(list[i].sx - curSx);
                float dy = static_cast<float>(list[i].sy - curSy);
                float d2 = dx * dx + dy * dy;
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    nextIndex = i;
                }
            }
        }

        Object* chosen = list[nextIndex].obj;
        snapCursorToObject(chosen);
        panCameraToKeepObjectVisible(chosen);
        muiSkinPlayButtonSound(false);
    }

    void resetCursorToDude()
    {
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            gGamepadCursorInitialized = false;
            return;
        }
        int wx = 0;
        int wy = 0;
        if (tileToScreenXY(gDude->tile, &wx, &wy) == 0) {
            gGamepadCursorWorldX = static_cast<float>(wx + 16);
            gGamepadCursorWorldY = static_cast<float>(wy + 8);
            gGamepadCursorTile = gDude->tile;
            gGamepadCursorInitialized = true;
        }
    }

    void recenterCameraOnDude()
    {
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return;
        }
        gCameraManualPanOverride = false;
        if (tileSetCenter(gDude->tile, TILE_SET_CENTER_REFRESH_WINDOW) == -1) {
            tileSetCenter(gDude->tile, TILE_SET_CENTER_REFRESH_WINDOW | TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS);
        }
    }

    void getMoveInputVector(float* outX, float* outY, bool* outFromDpad)
    {
        float lx = 0.0f;
        float ly = 0.0f;
        gamepadLeftStick(&lx, &ly);
        if (hypotf(lx, ly) >= kGamepadDirectThreshold) {
            *outX = lx;
            *outY = ly;
            if (outFromDpad != nullptr) {
                *outFromDpad = false;
            }
            return;
        }

        float dx = (gamepadPressed(GamepadButton::DPadRight) ? 1.0f : 0.0f)
            - (gamepadPressed(GamepadButton::DPadLeft) ? 1.0f : 0.0f);
        float dy = (gamepadPressed(GamepadButton::DPadDown) ? 1.0f : 0.0f)
            - (gamepadPressed(GamepadButton::DPadUp) ? 1.0f : 0.0f);
        float dpadMag = hypotf(dx, dy);
        if (dpadMag > 0.5f) {
            *outX = (dx / dpadMag) * 0.85f;
            *outY = (dy / dpadMag) * 0.85f;
            if (outFromDpad != nullptr) {
                *outFromDpad = true;
            }
            return;
        }

        *outX = 0.0f;
        *outY = 0.0f;
        if (outFromDpad != nullptr) {
            *outFromDpad = false;
        }
    }

    int findSteerStepTile(float lx, float ly, bool wantRun, int* outRot)
    {
        if (gDude == nullptr || !tileIsValid(gDude->tile)) {
            return -1;
        }

        float mag = hypotf(lx, ly);
        int bestRot = 0;
        float bestDot = -2.0f;
        for (int r = 0; r < ROTATION_COUNT; r++) {
            float dot = lx * kHexDirX[r] + ly * kHexDirY[r];
            if (r == gLastSteerRot) {
                dot += 0.06f * mag;
            }
            if (dot > bestDot) {
                bestDot = dot;
                bestRot = r;
            }
        }

        if (outRot != nullptr) {
            *outRot = bestRot;
        }

        // Screen-space directional probe avoids 37-deg hex bias on pure vertical input.
        int dudeWx = 0;
        int dudeWy = 0;
        if (mag > 1e-4f && tileToScreenXY(gDude->tile, &dudeWx, &dudeWy) == 0) {
            float cx = static_cast<float>(dudeWx + 16);
            float cy = static_cast<float>(dudeWy + 8);
            float nx = lx / mag;
            float ny = ly / mag;
            const int probePx[3] = { wantRun ? 96 : 64, 64, 44 };
            for (int px : probePx) {
                int cand = tileFromScreenXY(static_cast<int>(lroundf(cx + nx * px)), static_cast<int>(lroundf(cy + ny * px)));
                if (!tileIsValid(cand) || cand == gDude->tile) {
                    continue;
                }
                int pathLen = _make_path(gDude, gDude->tile, cand, nullptr, 1);
                if (pathLen > 0 && pathLen <= 6) {
                    return cand;
                }
            }
        }

        int cwRot = (bestRot + 1) % ROTATION_COUNT;
        int ccwRot = (bestRot + ROTATION_COUNT - 1) % ROTATION_COUNT;
        float cwDot = lx * kHexDirX[cwRot] + ly * kHexDirY[cwRot];
        float ccwDot = lx * kHexDirX[ccwRot] + ly * kHexDirY[ccwRot];

        int dirs[3] = {
            bestRot,
            cwDot >= ccwDot ? cwRot : ccwRot,
            cwDot >= ccwDot ? ccwRot : cwRot,
        };

        const int runDistances[4] = { 4, 3, 2, 1 };
        const int walkDistances[3] = { 3, 2, 1 };
        const int* distances = wantRun ? runDistances : walkDistances;
        int distCount = wantRun ? 4 : 3;

        // First try primary direction at target step length, then gentle fan at
        // step length 3/2, then shorter step lengths along primary direction.
        for (int di = 0; di < distCount; di++) {
            int dist = distances[di];
            int dirLimit = (di <= 1) ? 3 : 1;
            for (int ri = 0; ri < dirLimit; ri++) {
                int cand = tileGetTileInDirection(gDude->tile, static_cast<Rotation>(dirs[ri]), dist);
                if (!tileIsValid(cand) || cand == gDude->tile) {
                    continue;
                }
                int pathLen = _make_path(gDude, gDude->tile, cand, nullptr, 1);
                if (pathLen > 0 && pathLen <= dist + 2) {
                    return cand;
                }
            }
        }

        // Last resort: any adjacent 1-tile step in the forward fan.
        for (int ri = 1; ri < 3; ri++) {
            int cand = tileGetTileInDirection(gDude->tile, static_cast<Rotation>(dirs[ri]), 1);
            if (!tileIsValid(cand) || cand == gDude->tile) {
                continue;
            }
            if (_make_path(gDude, gDude->tile, cand, nullptr, 1) > 0) {
                return cand;
            }
        }

        return -1;
    }

} // namespace

bool GamepadCursorScreen::isActive()
{
    if (!gamepadIsActive() || !touchControlsIsEnabled() || isoIsDisabled() || muiHasModal() || windowIsModalShown()) {
        return false;
    }
    if (gRadialMenu.open || muiRadialIsOpen()) {
        return false;
    }
    return isInCombat() || settings.handheld.steer_mode == 1 || gGamepadSnappedTarget != nullptr || touchControlsIsTargetingMode(gameMouseGetMode());
}

void GamepadCursorScreen::build(MuiContext& ui)
{
    if (!gGamepadCursorInitialized && gGamepadSnappedTarget == nullptr) {
        return;
    }

    int mouseMode = gameMouseGetMode();
    bool targetingMode = touchControlsIsTargetingMode(mouseMode);
    float scale = ui.screenRect().w / std::max(screenGetWidth(), 1);
    MuiColor reticleColor = targetingMode ? kSkinCrtGreenBright : kSkinFocusGold;

    if (gGamepadSnappedTarget != nullptr && touchControlsObjectExists(gGamepadSnappedTarget)) {
        MuiRect targetRect;
        if (muiObjectRect(gGamepadSnappedTarget, &targetRect)) {
            MuiRect padded = targetRect.inset(-ui.dp(4.0f));
            muiSkinDrawFocusBrackets(padded, ui.pixelsPerDp, ui.now);

            const char* rawName = objectGetName(gGamepadSnappedTarget);
            std::u32string name = rawName != nullptr ? muiDecodeGameText(rawName) : std::u32string();
            std::u32string badge = gamepadHintLabel(GamepadHintButton::A);
            if (targetingMode) {
                std::u32string actLabel = activeTargetingActionLabel(mouseMode);
                if (!actLabel.empty()) {
                    badge += U" " + actLabel;
                }
                if (!name.empty()) {
                    badge += U": " + name;
                }
            } else if (!name.empty()) {
                badge += U" ";
                badge += name;
            }
            float fontSize = ui.dp(12.0f);
            float padX = ui.dp(7.0f);
            float h = muiLineHeight(fontSize) + ui.dp(6.0f);
            float w = muiTextWidth(badge, fontSize) + padX * 2.0f;
            float bx = std::clamp(padded.centerX() - w * 0.5f, ui.safeRect().x, std::max(ui.safeRect().x, ui.safeRect().right() - w));
            float by = padded.bottom() + ui.dp(6.0f);
            if (by + h > ui.safeRect().bottom()) {
                by = padded.y - h - ui.dp(6.0f);
            }
            MuiRect pill = { bx, by, w, h };
            muiFillRoundRect(pill, ui.dp(4.0f), kSkinCrtBg.withAlpha(225));
            muiStrokeRoundRect(pill, ui.dp(4.0f), ui.dp(1.2f), targetingMode ? kSkinCrtGreenBright : kSkinFocusGold);
            muiDrawTextAligned(badge, pill, fontSize, targetingMode ? kSkinCrtGreenBright : kSkinAmber, MuiAlign::Center, MuiAlign::Center);
        }
        return;
    }

    if (gGamepadCursorInitialized && (settings.handheld.steer_mode == 1 || isInCombat() || targetingMode)) {
        int sx = 0;
        int sy = 0;
        worldViewWorldToScreen(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)), &sx, &sy);
        float px = sx * scale;
        float py = sy * scale;
        float r = ui.dp(11.0f);
        float gap = ui.dp(4.0f);
        float thick = ui.dp(1.8f);
        muiStrokeCircle(px, py, r, thick, reticleColor.withAlpha(220));
        muiDrawLine(px - r - gap, py, px - gap, py, thick, reticleColor);
        muiDrawLine(px + gap, py, px + r + gap, py, thick, reticleColor);
        muiDrawLine(px, py - r - gap, px, py - gap, thick, reticleColor);
        muiDrawLine(px, py + gap, px, py + r + gap, thick, reticleColor);
    }
}

static void touchControlsProcessGamepad(unsigned int nowMs)
{
    gTargetingConsumedGamepadFrame = false;
    float dtSec = gGamepadLastTickMs != 0 && nowMs >= gGamepadLastTickMs
        ? std::clamp(static_cast<float>(nowMs - gGamepadLastTickMs) / 1000.0f, 0.0f, 0.05f)
        : 0.016f;
    gGamepadLastTickMs = nowMs;

    if (!gamepadIsActive()) {
        cancelR3Magnifier(true);
        gPrevCombatLtDown = false;
        gLastSyncedCombatTarget = nullptr;
        gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
        gSteerMoveActive = false;
        gLastSteerTile = -1;
        gRadialWasOpen = false;
        gRadialOpenTimeMs = 0;
        gRadialStickUsed = false;
        gRadialLatched = false;
        gRadialHoldShoulder = false;
        muiRadialSetHoldFlickActive(false);
        return;
    }

    // Ensure the passive cursor/target overlay screen is registered.
    if (!gGamepadCursorScreenPushed) {
        muiPush(&gGamepadCursorScreen);
        gGamepadCursorScreenPushed = true;
    }

    // 1. If a modern radial wheel (`mui_radial`) is open, route stick/D-Pad/Hold-Flick/Tap-Pick to it.
    if (muiRadialIsOpen()) {
        if (!gRadialWasOpen) {
            gRadialWasOpen = true;
            gRadialOpenTimeMs = nowMs;
            gRadialStickUsed = false;
            if (gamepadPressed(GamepadButton::LB)) {
                gRadialHoldShoulder = true;
                gRadialTriggerBtn = GamepadButton::LB;
                gRadialLatched = false;
            } else if (gamepadPressed(GamepadButton::RB)) {
                gRadialHoldShoulder = true;
                gRadialTriggerBtn = GamepadButton::RB;
                gRadialLatched = false;
            } else {
                gRadialHoldShoulder = false;
                gRadialLatched = true;
            }
        }

        float lx = 0.0f;
        float ly = 0.0f;
        getMoveInputVector(&lx, &ly, nullptr);
        if (hypotf(lx, ly) >= 0.35f) {
            gRadialStickUsed = true;
        }
        muiRadialSetStick(lx, ly);

        bool holdFlickNow = !gRadialLatched && gRadialHoldShoulder && gamepadPressed(gRadialTriggerBtn);
        muiRadialSetHoldFlickActive(holdFlickNow);

        if (gRadialHoldShoulder && !gRadialLatched && (gamepadJustReleased(gRadialTriggerBtn) || !gamepadPressed(gRadialTriggerBtn))) {
            gRadialHoldShoulder = false;
            muiRadialSetHoldFlickActive(false);
            unsigned int heldMs = nowMs >= gRadialOpenTimeMs ? (nowMs - gRadialOpenTimeMs) : 0u;
            if (gRadialStickUsed) {
                gRadialStickUsed = false;
                gRadialWasOpen = false;
                gTargetingConsumedGamepadFrame = true;
                muiRadialConfirmSelected();
                return;
            }
            if (heldMs < 220u) {
                gRadialLatched = true;
            } else {
                gRadialWasOpen = false;
                gTargetingConsumedGamepadFrame = true;
                muiRadialClose();
                return;
            }
        }

        if (gamepadJustPressed(GamepadButton::A)) {
            gRadialStickUsed = false;
            gRadialHoldShoulder = false;
            gRadialLatched = false;
            gRadialWasOpen = false;
            muiRadialSetHoldFlickActive(false);
            gTargetingConsumedGamepadFrame = true;
            muiRadialConfirmSelected();
        } else if (gamepadJustPressed(GamepadButton::B)) {
            gRadialStickUsed = false;
            gRadialHoldShoulder = false;
            gRadialLatched = false;
            gRadialWasOpen = false;
            muiRadialSetHoldFlickActive(false);
            gTargetingConsumedGamepadFrame = true;
            muiRadialClose();
        }
        return;
    }
    gRadialWasOpen = false;
    gRadialStickUsed = false;
    gRadialLatched = false;
    gRadialHoldShoulder = false;

    // 2. If the touch action radial menu (`gRadialMenu`) is open, route stick/D-Pad/confirm/close to it.
    if (gRadialMenu.open) {
        float lx = 0.0f;
        float ly = 0.0f;
        getMoveInputVector(&lx, &ly, nullptr);
        if (hypotf(lx, ly) >= 0.35f) {
            int bestIndex = -1;
            float bestDot = -2.0f;
            for (int i = 0; i < gRadialMenu.itemsLength; i++) {
                float dx = static_cast<float>(gRadialMenu.itemX[i] - gRadialMenu.centerX);
                float dy = static_cast<float>(gRadialMenu.itemY[i] - gRadialMenu.centerY);
                float len = hypotf(dx, dy);
                if (len > 1e-3f) {
                    float dot = (lx * dx + ly * dy) / len;
                    if (dot > bestDot) {
                        bestDot = dot;
                        bestIndex = i;
                    }
                }
            }
            if (bestIndex != -1) {
                radialMenuHighlight(bestIndex);
            }
        }
        if (gamepadJustPressed(GamepadButton::A)) {
            int idx = gRadialMenu.highlightedItem != -1 ? gRadialMenu.highlightedItem : 0;
            gTargetingConsumedGamepadFrame = true;
            if (idx >= 0 && idx < gRadialMenu.itemsLength) {
                radialMenuSelect(idx);
            }
        } else if (gamepadJustPressed(GamepadButton::B)) {
            gTargetingConsumedGamepadFrame = true;
            radialMenuClose();
        }
        return;
    }

    // 3. Do not control the world while modal UI or game windows are open.
    if (!touchControlsIsEnabled() || isoIsDisabled() || muiHasModal() || windowIsModalShown()) {
        if (gR3MagnifierActive || gR3RestoringZoom || gR3PressTracked) {
            cancelR3Magnifier(true);
        }
        gPrevCombatLtDown = false;
        return;
    }

    int mouseMode = gameMouseGetMode();
    bool targetingMode = touchControlsIsTargetingMode(mouseMode);
    bool combatMode = isInCombat();

    // Enter / exit transitions for Temporary Skill & Item Targeting Cursor (REQ-ERG-01).
    if (targetingMode) {
        if (gLastTargetingMouseMode != mouseMode) {
            gLastTargetingMouseMode = mouseMode;
            gSteerMoveActive = false;
            gLastSteerTile = -1;
            touchControlsClearSelection();
            if (!combatMode && gDude != nullptr && animationIsBusy(gDude) != 0) {
                reg_anim_clear(gDude);
                mapHintsSetDestination(-1);
            }
            Object* initialTarget = findInitialSkillTarget(mouseMode);
            if (initialTarget != nullptr) {
                snapCursorToObject(initialTarget);
                panCameraToKeepObjectVisible(initialTarget);
            } else {
                gGamepadSnappedTarget = nullptr;
                resetCursorToDude();
            }
        }
    } else if (gLastTargetingMouseMode != GAME_MOUSE_MODE_INVALID) {
        gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
        if (!combatMode && settings.handheld.steer_mode == 0) {
            gGamepadSnappedTarget = nullptr;
        }
    }

    // Validate previously snapped target.
    if (gGamepadSnappedTarget != nullptr) {
        bool validTarget = targetingMode
            ? touchControlsIsSkillTargetable(gGamepadSnappedTarget, mouseMode)
            : isGamepadInteractableObject(gGamepadSnappedTarget, combatMode);
        if (!touchControlsObjectExists(gGamepadSnappedTarget) || !validTarget) {
            gGamepadSnappedTarget = nullptr;
        }
    }

    if (combatMode && !targetingMode) {
        Object* hinted = mapHintsGetAttackTarget();
        if (hinted != gLastSyncedCombatTarget) {
            gLastSyncedCombatTarget = hinted;
            if (hinted != nullptr && touchControlsObjectExists(hinted)) {
                gGamepadSnappedTarget = hinted;
                int wx = 0;
                int wy = 0;
                if (tileToScreenXY(hinted->tile, &wx, &wy) == 0) {
                    gGamepadCursorWorldX = static_cast<float>(wx + 16);
                    gGamepadCursorWorldY = static_cast<float>(wy + 8);
                    gGamepadCursorTile = hinted->tile;
                    gGamepadCursorInitialized = true;
                }
                touchControlsSetPendingSelection(TOUCH_ACTION_ATTACK, hinted, hinted->tile, true);
            }
        }
    } else {
        gLastSyncedCombatTarget = nullptr;
        gPrevCombatLtDown = false;
    }

    // 4. Camera controls: Right Stick pan, R3 tap recenter / hold (>=350ms) 2.5x magnifier, LT/RT smooth zoom.
    // Always handle R3 release / zoom restoration outside touchControlsViewMayMove() so releasing while locked never sticks.
    if (gR3PressTracked && !gamepadPressed(GamepadButton::R3)) {
        bool wasMagnifier = gR3MagnifierActive;
        cancelR3Magnifier(false);
        if (!wasMagnifier && touchControlsViewMayMove()) {
            recenterCameraOnDude();
            resetCursorToDude();
        }
    }
    if (gR3MagnifierActive) {
        float targetZoom = std::max(gR3SavedZoom, 2.5f);
        float curZoom = worldViewGetZoom();
        float alpha = 1.0f - expf(-14.0f * dtSec);
        float nextZoom = curZoom + (targetZoom - curZoom) * alpha;
        if (fabsf(targetZoom - nextZoom) < 0.01f) {
            nextZoom = targetZoom;
        }
        worldViewSetTemporaryZoom(nextZoom, screenGetWidth() * 0.5f, screenGetHeight() * 0.5f);
    } else if (gR3RestoringZoom) {
        float curZoom = worldViewGetZoom();
        float alpha = 1.0f - expf(-16.0f * dtSec);
        float nextZoom = curZoom + (gR3SavedZoom - curZoom) * alpha;
        if (fabsf(gR3SavedZoom - nextZoom) < 0.01f) {
            nextZoom = gR3SavedZoom;
            gR3RestoringZoom = false;
        }
        worldViewSetTemporaryZoom(nextZoom, screenGetWidth() * 0.5f, screenGetHeight() * 0.5f);
    }

    if (touchControlsViewMayMove()) {
        float rx = 0.0f;
        float ry = 0.0f;
        gamepadRightStick(&rx, &ry);
        if (rx != 0.0f || ry != 0.0f) {
            gCameraManualPanOverride = true;
            float sensScale = std::clamp(settings.handheld.right_stick_sensitivity, 50, 200) / 100.0f;
            float panSpeed = kGamepadPanSpeedDpPerSec * sensScale * hudGetPixelsPerDp();
            worldViewPanBy(-rx * panSpeed * dtSec, -ry * panSpeed * dtSec);
        }

        if (gamepadJustPressed(GamepadButton::R3)) {
            if (!gR3RestoringZoom && !gR3MagnifierActive) {
                gR3SavedZoom = worldViewGetZoom();
            }
            gR3PressTracked = true;
        }
        if (gR3PressTracked && gamepadPressed(GamepadButton::R3)) {
            if (!gR3MagnifierActive && gamepadHeldMs(GamepadButton::R3) >= 350) {
                gR3RestoringZoom = false;
                gR3MagnifierActive = true;
                tacticalViewSetTempMagnifier(true);
            }
        }

        if (!combatMode) {
            float zoomInput = gamepadRightTrigger() - gamepadLeftTrigger();
            if (fabsf(zoomInput) > 0.01f) {
                if (gR3MagnifierActive || gR3RestoringZoom) {
                    cancelR3Magnifier(true);
                }
                float factor = expf(zoomInput * kGamepadZoomRatePerSec * dtSec);
                worldViewZoomBy(factor, screenGetWidth() * 0.5f, screenGetHeight() * 0.5f);
            }
        }
    }

    // 5. Gameplay controls require map input enabled.
    if (!gameMouseIsMapInputEnabled() || gameUiIsDisabledByScript() || gDude == nullptr) {
        return;
    }

    if (combatMode && !targetingMode) {
        bool ltDown = gamepadLeftTrigger() >= 0.55f;
        if (ltDown && !gPrevCombatLtDown) {
            gameCommandPost(GameCommandType::SwapHands);
        }
        gPrevCombatLtDown = ltDown;
    }

    if (gamepadJustPressed(GamepadButton::Start)) {
        gameCommandPost(GameCommandType::Menu);
        return;
    }

    if (gamepadJustPressed(GamepadButton::Select)) {
        if (combatMode) {
            tacticalViewToggle();
        } else {
            explorationUxToggleAreaInfo();
        }
        return;
    }

    // L3 switches Direct/Cursor steer in exploration, or cycles enemy combat speed in combat.
    if (!targetingMode && gamepadJustPressed(GamepadButton::L3)) {
        if (!combatMode) {
            settings.handheld.steer_mode = settings.handheld.steer_mode == 0 ? 1 : 0;
            gSteerMoveActive = false;
            gLastSteerTile = -1;
            if (settings.handheld.steer_mode == 1) {
                resetCursorToDude();
            } else {
                gGamepadSnappedTarget = nullptr;
            }
            muiNotify(settings.handheld.steer_mode == 1 ? muiText(1321, "Steer Mode: Magnetic Cursor") : muiText(1320, "Steer Mode: Smooth Direct"), MuiNoticeKind::Log);
        } else {
            int speed = settings.handheld.enemy_turn_speed;
            speed = (speed >= 1 && speed < 4) ? (speed + 1) : 1;
            settings.handheld.enemy_turn_speed = speed;
            char buf[64];
            snprintf(buf, sizeof(buf), "%s: %dx", muiText(1341, "Enemy Turn Speed"), speed);
            muiNotify(buf, MuiNoticeKind::Log);
        }
    }

    // Y in exploration: short tap enables highlight + opens Nearby list;
    // hold (>=360ms) triggers Active Search Sonar Pulse when enabled.
    static bool sYHoldPulseFired = false;
    if (!combatMode) {
        if (!settings.handheld.active_search_pulse) {
            sYHoldPulseFired = false;
            if (gamepadJustPressed(GamepadButton::Y)) {
                if (!touchHudIsHighlightActive()) {
                    touchHudToggleHighlight();
                }
                explorationUxOpenNearbyList();
                return;
            }
        } else {
            if (gamepadJustPressed(GamepadButton::Y)) {
                sYHoldPulseFired = false;
            }
            if (gamepadPressed(GamepadButton::Y) && !sYHoldPulseFired && gamepadHeldMs(GamepadButton::Y) >= 360) {
                sYHoldPulseFired = true;
                explorationUxTriggerSearchPulse();
                return;
            }
            if (gamepadJustReleased(GamepadButton::Y)) {
                bool wasPulse = sYHoldPulseFired;
                sYHoldPulseFired = false;
                if (!wasPulse) {
                    if (!touchHudIsHighlightActive()) {
                        touchHudToggleHighlight();
                    }
                    explorationUxOpenNearbyList();
                    return;
                }
            }
        }
    } else {
        sYHoldPulseFired = false;
    }

    // In skill/item targeting mode, D-Pad directions & LB/RB deterministically cycle valid candidate targets.
    if (targetingMode) {
        if (gamepadJustPressed(GamepadButton::DPadLeft) || gamepadJustPressed(GamepadButton::DPadUp) || gamepadJustPressed(GamepadButton::LB)) {
            gTargetingConsumedGamepadFrame = true;
            cycleGamepadSkillTarget(-1, mouseMode);
        } else if (gamepadJustPressed(GamepadButton::DPadRight) || gamepadJustPressed(GamepadButton::DPadDown) || gamepadJustPressed(GamepadButton::RB)) {
            gTargetingConsumedGamepadFrame = true;
            cycleGamepadSkillTarget(1, mouseMode);
        }
    }

    // LB / RB open System / Tactics radial wheels in normal exploration.
    if (!combatMode && !targetingMode) {
        if (gamepadJustPressed(GamepadButton::LB)) {
            gRadialWasOpen = true;
            gRadialOpenTimeMs = nowMs;
            gRadialStickUsed = false;
            gRadialLatched = false;
            gRadialHoldShoulder = true;
            gRadialTriggerBtn = GamepadButton::LB;
            touchHudOpenSystemRadial();
            muiRadialSetHoldFlickActive(true);
            return;
        }
        if (gamepadJustPressed(GamepadButton::RB)) {
            gRadialWasOpen = true;
            gRadialOpenTimeMs = nowMs;
            gRadialStickUsed = false;
            gRadialLatched = false;
            gRadialHoldShoulder = true;
            gRadialTriggerBtn = GamepadButton::RB;
            touchHudOpenTacticalRadial();
            muiRadialSetHoldFlickActive(true);
            return;
        }
    }

    // Mode A Exploration D-Pad Left/Right cycles adsorbed interactable targets (REQ-6.4).
    bool suppressHorizontalDpad = false;
    if (!combatMode && !targetingMode && settings.handheld.steer_mode == 0 && explorationUxGetAdsorbedTarget() != nullptr) {
        if (gamepadJustPressed(GamepadButton::DPadLeft)) {
            explorationUxCycleAdsorbedTarget(-1);
            suppressHorizontalDpad = true;
        } else if (gamepadJustPressed(GamepadButton::DPadRight)) {
            explorationUxCycleAdsorbedTarget(1);
            suppressHorizontalDpad = true;
        } else if (gamepadPressed(GamepadButton::DPadLeft) || gamepadPressed(GamepadButton::DPadRight)) {
            suppressHorizontalDpad = true;
        }
    }

    float lx = 0.0f;
    float ly = 0.0f;
    bool fromDpad = false;
    if (targetingMode) {
        // Analog left stick moves the free aiming reticle; D-Pad is reserved for target cycling.
        gamepadLeftStick(&lx, &ly);
        if (hypotf(lx, ly) < kGamepadDirectThreshold) {
            lx = 0.0f;
            ly = 0.0f;
        }
    } else {
        getMoveInputVector(&lx, &ly, &fromDpad);
        if (suppressHorizontalDpad && fromDpad) {
            lx = 0.0f;
            if (fabsf(ly) < 0.25f) {
                ly = 0.0f;
            }
        }
    }
    float stickMag = hypotf(lx, ly);

    // 6. Dual-Mode Explorer & Combat / Skill-Targeting Cursor.
    if (!combatMode && !targetingMode && settings.handheld.steer_mode == 0) {
        // Mode A: Smooth Step-Chain Direct Mode.
        if (stickMag >= kGamepadDirectThreshold) {
            if (gPendingAction != TOUCH_ACTION_NONE) {
                touchControlsClearSelection();
            }
            // Take over immediately if dude was on a touch-initiated long walk.
            if (!gSteerMoveActive && animationIsBusy(gDude) != 0) {
                reg_anim_clear(gDude);
                mapHintsSetDestination(-1);
            }
            gSteerMoveActive = true;

            if (gLastSteerTile != -1 && (gDude->tile == gLastSteerTile || animationIsBusy(gDude) == 0)) {
                gLastSteerTile = -1;
            }
            if (animationIsBusy(gDude) == 0) {
                bool wantRun = fromDpad ? (settings.preferences.running != 0) : (stickMag > kGamepadRunThreshold);
                int rot = gLastSteerRot;
                int stepTile = findSteerStepTile(lx, ly, wantRun, &rot);
                if (stepTile != -1 && stepTile != gLastSteerTile) {
                    bool alternate = wantRun != settings.preferences.running;
                    if (playerMoveTo(stepTile, alternate) == 0) {
                        gCameraManualPanOverride = false;
                        gLastSteerTile = stepTile;
                        gLastSteerRot = rot;
                        mapHintsSetDestination(-1);
                    }
                }
            }
        } else {
            if (animationIsBusy(gDude) == 0) {
                gSteerMoveActive = false;
                gLastSteerTile = -1;
            }
        }
    } else {
        // Mode B: Magnetic Tactical Cursor Mode (or Combat Tile/Target Selector).
        if (!gGamepadCursorInitialized) {
            resetCursorToDude();
        }

        if (gGamepadCursorInitialized && stickMag > 0.0f) {
            float zoom = std::max(worldViewGetZoom(), 0.25f);
            float worldSpeed = (kGamepadCursorSpeedDpPerSec * hudGetPixelsPerDp() / zoom) * dtSec;
            gGamepadCursorWorldX += lx * worldSpeed;
            gGamepadCursorWorldY += ly * worldSpeed;

            int sx = 0;
            int sy = 0;
            worldViewWorldToScreen(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)), &sx, &sy);

            int screenW = screenGetWidth();
            int screenH = screenGetVisibleHeight();
            int margin = static_cast<int>(lroundf(44.0f * hudGetPixelsPerDp()));
            if (touchControlsViewMayMove()) {
                float panX = 0.0f;
                float panY = 0.0f;
                if (sx < margin) {
                    panX = static_cast<float>(margin - sx);
                } else if (sx > screenW - margin) {
                    panX = static_cast<float>((screenW - margin) - sx);
                }
                if (sy < margin) {
                    panY = static_cast<float>(margin - sy);
                } else if (sy > screenH - margin) {
                    panY = static_cast<float>((screenH - margin) - sy);
                }
                if (panX != 0.0f || panY != 0.0f) {
                    worldViewPanBy(panX, panY);
                    worldViewWorldToScreen(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)), &sx, &sy);
                }
            }

            int clampedX = std::clamp(sx, 0, std::max(screenW - 1, 0));
            int clampedY = std::clamp(sy, 0, std::max(screenH - 1, 0));
            if (clampedX != sx || clampedY != sy) {
                int wx = 0;
                int wy = 0;
                worldViewScreenToWorld(clampedX, clampedY, &wx, &wy);
                gGamepadCursorWorldX = static_cast<float>(wx);
                gGamepadCursorWorldY = static_cast<float>(wy);
                sx = clampedX;
                sy = clampedY;
            }

            float magnetPx = kGamepadMagnetRadiusDp * hudGetPixelsPerDp();
            gGamepadSnappedTarget = findMagnetTargetNearScreen(sx, sy, magnetPx, combatMode, mouseMode);
            int newTile = tileFromScreenXY(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)));
            gGamepadCursorTile = newTile;

            if (combatMode && !targetingMode) {
                if (gGamepadSnappedTarget != nullptr) {
                    Object* targetPtr = nullptr;
                    TouchAction action = touchControlsGetActionFor(gGamepadSnappedTarget, &targetPtr);
                    touchControlsSetPendingSelection(action, targetPtr, gGamepadSnappedTarget->tile, true);
                    if (action == TOUCH_ACTION_ATTACK) {
                        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_CROSSHAIR);
                        mapHintsSetAttackTarget(targetPtr);
                    } else if (action == TOUCH_ACTION_USE) {
                        touchControlsSetGameMouseMode(GAME_MOUSE_MODE_ARROW);
                        mapHintsSetUseTarget(targetPtr);
                    }
                } else if (tileIsValid(newTile)) {
                    touchControlsSetPendingSelection(TOUCH_ACTION_MOVE, nullptr, newTile, true);
                    touchControlsSetGameMouseMode(GAME_MOUSE_MODE_MOVE);
                    mapHintsSetMoveTile(newTile);
                }
            }
        }
    }

    // 7. Action buttons (A / B / X).
    if (gamepadJustPressed(GamepadButton::B)) {
        if (targetingMode) {
            gTargetingConsumedGamepadFrame = true;
            muiSkinPlayButtonSound(false);
            gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
            mapHintsSetInteraction(nullptr);
            touchControlsClearSelection();
            gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
            if (!combatMode && settings.handheld.steer_mode == 0) {
                gGamepadSnappedTarget = nullptr;
            }
            return;
        }
        if (combatMode && !settings.handheld.combat_auto) {
            bool hasPendingTarget = (gGamepadSnappedTarget != nullptr
                || mapHintsGetAttackTarget() != nullptr
                || gPendingAction == TOUCH_ACTION_ATTACK
                || gPendingAction == TOUCH_ACTION_USE);
            HitMode curHm = HIT_MODE_INVALID;
            bool isAiming = false;
            if (interfaceGetCurrentHitMode(&curHm, &isAiming) == -1) {
                isAiming = false;
            }
            bool isBusyWalking = (animationIsBusy(gDude) != 0 || combatTacticsIsApproaching());
            if (hasPendingTarget || isAiming || isBusyWalking) {
                gTargetingConsumedGamepadFrame = true;
                gGamepadSnappedTarget = nullptr;
                touchControlsClearSelection();
                if (gameMouseGetMode() == GAME_MOUSE_MODE_CROSSHAIR || gameMouseGetMode() == GAME_MOUSE_MODE_ARROW) {
                    gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
                }
                if (isAiming) {
                    InterfaceItemAction curAct = interfaceGetCurrentItemAction();
                    interfaceSetCurrentItemAction(curAct == INTERFACE_ITEM_ACTION_SECONDARY_AIMING
                            ? INTERFACE_ITEM_ACTION_SECONDARY
                            : INTERFACE_ITEM_ACTION_PRIMARY);
                }
                if (combatTacticsIsApproaching()) {
                    combatTacticsCancel();
                }
                if (animationIsBusy(gDude) != 0) {
                    reg_anim_clear(gDude);
                    mapHintsSetDestination(-1);
                }
                muiSkinPlayButtonSound(false);
                return;
            }
        }
        gGamepadSnappedTarget = nullptr;
        touchControlsClearSelection();
        if (animationIsBusy(gDude) != 0) {
            reg_anim_clear(gDude);
            mapHintsSetDestination(-1);
        }
        gSteerMoveActive = false;
        gLastSteerTile = -1;
        return;
    }

    if (targetingMode) {
        if (gamepadJustPressed(GamepadButton::X)) {
            gTargetingConsumedGamepadFrame = true;
            return;
        }
        if (gamepadJustPressed(GamepadButton::A)) {
            gTargetingConsumedGamepadFrame = true;
            Object* target = gGamepadSnappedTarget;
            if (target == nullptr && gGamepadCursorInitialized) {
                int wx = static_cast<int>(lroundf(gGamepadCursorWorldX));
                int wy = static_cast<int>(lroundf(gGamepadCursorWorldY));
                target = playerObjectAt(wx, wy, OBJ_TYPE_INVALID, true, gElevation);
                if (tacticalViewIsShown()) {
                    target = touchControlsTacticalPick(wx, wy, target);
                }
            }
            if (target == nullptr || !touchControlsObjectExists(target)) {
                int fbTile = tileIsValid(gGamepadCursorTile) ? gGamepadCursorTile : gDude->tile;
                soundPlayFile("iisxxxx1");
                explorationUxShowWorldFeedback(gDude, fbTile, WorldFeedbackKind::Info, 1308, "Target");
                return;
            }
            touchControlsApplyActiveTargetingOn(target);
            if (!touchControlsIsTargetingMode(gameMouseGetMode())) {
                gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
                if (!combatMode && settings.handheld.steer_mode == 0) {
                    gGamepadSnappedTarget = nullptr;
                }
            }
            return;
        }
        return;
    }

    if (!combatMode && explorationUxTryTriggerLockAssist()) {
        return;
    }

    if (!combatMode && gamepadJustPressed(GamepadButton::X)) {
        if (explorationUxIsReloadPromptActive() && explorationUxTryQuickReloadBothHands()) {
            return;
        }
        Object* menuTarget = gGamepadSnappedTarget;
        if (menuTarget == nullptr && settings.handheld.steer_mode == 0) {
            menuTarget = explorationUxGetAdsorbedTarget();
        }
        if (menuTarget == nullptr && gGamepadCursorInitialized && settings.handheld.steer_mode == 1) {
            int sx = 0;
            int sy = 0;
            worldViewWorldToScreen(static_cast<int>(lroundf(gGamepadCursorWorldX)), static_cast<int>(lroundf(gGamepadCursorWorldY)), &sx, &sy);
            menuTarget = findMagnetTargetNearScreen(sx, sy, kGamepadMagnetRadiusDp * hudGetPixelsPerDp(), false);
        }
        if (menuTarget == nullptr) {
            int dx = 0;
            int dy = 0;
            getObjectScreenAnchor(gDude, &dx, &dy);
            menuTarget = findMagnetTargetNearScreen(dx, dy, 54.0f * hudGetPixelsPerDp(), false);
        }
        if (menuTarget != nullptr) {
            int tx = 0;
            int ty = 0;
            getObjectScreenAnchor(menuTarget, &tx, &ty);
            radialMenuOpenTarget(menuTarget, tx, ty);
        } else {
            explorationUxTryQuickReloadBothHands();
        }
        return;
    }

    if (gamepadJustPressed(GamepadButton::A)) {
        if (combatMode) {
            if (gGamepadSnappedTarget != nullptr) {
                Object* targetPtr = nullptr;
                TouchAction action = touchControlsGetActionFor(gGamepadSnappedTarget, &targetPtr);
                touchControlsPerform(action, gGamepadSnappedTarget->tile, targetPtr);
                if (action != TOUCH_ACTION_ATTACK) {
                    touchControlsClearSelection();
                }
            } else if (tileIsValid(gGamepadCursorTile) && gGamepadCursorTile != gDude->tile) {
                touchControlsPerform(TOUCH_ACTION_MOVE, gGamepadCursorTile, nullptr);
                touchControlsClearSelection();
            }
            return;
        }

        // Exploration primary action.
        Object* target = gGamepadSnappedTarget;
        if (target == nullptr && settings.handheld.steer_mode == 0) {
            target = explorationUxGetAdsorbedTarget();
            if (target == nullptr) {
                int dx = 0;
                int dy = 0;
                getObjectScreenAnchor(gDude, &dx, &dy);
                target = findMagnetTargetNearScreen(dx, dy, 48.0f * hudGetPixelsPerDp(), false);
            }
        }

        if (target != nullptr) {
            Object* actionTarget = nullptr;
            TouchAction action = touchControlsGetActionFor(target, &actionTarget);
            touchControlsPerform(action, target->tile, actionTarget);
        } else if (settings.handheld.steer_mode == 1 && tileIsValid(gGamepadCursorTile)) {
            int wx = static_cast<int>(lroundf(gGamepadCursorWorldX));
            int wy = static_cast<int>(lroundf(gGamepadCursorWorldY));
            Object* actionTarget = nullptr;
            TouchAction action = touchControlsGetActionAt(wx, wy, &actionTarget);
            touchControlsPerform(action, gGamepadCursorTile, actionTarget);
        }
    }
}

bool touchControlsGetGamepadCursor(int* outTile, Object** outTarget)
{
    if (!gamepadIsActive()) {
        return false;
    }
    if (outTile != nullptr) {
        *outTile = gGamepadCursorTile;
    }
    if (outTarget != nullptr) {
        *outTarget = gGamepadSnappedTarget;
    }
    return gGamepadCursorInitialized || gGamepadSnappedTarget != nullptr;
}

bool touchControlsIsTargetingMode(int mode)
{
    return mode >= GAME_MOUSE_MODE_USE_CROSSHAIR && mode < GAME_MOUSE_MODE_COUNT;
}

bool touchControlsIsSkillTargetable(Object* obj, int mouseMode)
{
    if (!touchControlsIsTargetingMode(mouseMode) || obj == nullptr) {
        return false;
    }
    if (obj == gEgg
        || obj == gGameMouseBouncingCursor
        || obj == gGameMouseHexCursor
        || obj == gGameMouseLandingMarker) {
        return false;
    }
    if (obj->elevation != gElevation || (obj->flags & OBJECT_HIDDEN) != 0 || !tileIsValid(obj->tile)) {
        return false;
    }
    if ((obj->flags & OBJECT_NO_SAVE) != 0 && obj != gDude) {
        return false;
    }

    auto isDoorScenery = [](Object* target) -> bool {
        if (target == nullptr || ProtoId(target).objectType() != OBJ_TYPE_SCENERY) {
            return false;
        }
        Proto* proto = nullptr;
        return protoGetProto(ProtoId(target), &proto) != -1 && proto != nullptr && proto->scenery.type == SCENERY_TYPE_DOOR;
    };

    ObjectType type = FrmId(obj).objectType();
    if (type == OBJ_TYPE_MISC && isExitGridProtoId(obj)) {
        return false;
    }

    switch (mouseMode) {
    case GAME_MOUSE_MODE_USE_FIRST_AID:
    case GAME_MOUSE_MODE_USE_DOCTOR:
        return type == OBJ_TYPE_CRITTER && !critterIsDead(obj);

    case GAME_MOUSE_MODE_USE_LOCKPICK:
        if (type == OBJ_TYPE_ITEM) {
            return itemGetType(obj) == ITEM_TYPE_CONTAINER || obj->sid != -1;
        }
        if (type == OBJ_TYPE_SCENERY) {
            return _obj_action_can_use(obj) || obj->sid != -1 || isDoorScenery(obj);
        }
        return false;

    case GAME_MOUSE_MODE_USE_STEAL:
        if (obj == gDude) {
            return false;
        }
        if (type == OBJ_TYPE_CRITTER) {
            return !critterIsDead(obj) || !critterFlagCheck(obj, CRITTER_NO_STEAL);
        }
        if (type == OBJ_TYPE_ITEM) {
            return itemGetType(obj) == ITEM_TYPE_CONTAINER;
        }
        return false;

    case GAME_MOUSE_MODE_USE_TRAPS:
        if (type == OBJ_TYPE_CRITTER) {
            return false;
        }
        if (type == OBJ_TYPE_ITEM) {
            return true;
        }
        if (type == OBJ_TYPE_SCENERY) {
            return _obj_action_can_use(obj) || obj->sid != -1 || isDoorScenery(obj);
        }
        if (type == OBJ_TYPE_WALL || type == OBJ_TYPE_MISC) {
            return obj->sid != -1;
        }
        return false;

    case GAME_MOUSE_MODE_USE_SCIENCE:
    case GAME_MOUSE_MODE_USE_REPAIR:
        if (type == OBJ_TYPE_CRITTER) {
            if (critterGetKillType(obj) == KILL_TYPE_ROBOT) {
                return true;
            }
            if (mouseMode == GAME_MOUSE_MODE_USE_SCIENCE && critterGetKillType(obj) == KILL_TYPE_BRAHMIN) {
                return true;
            }
            int scienceOnCritters = 0;
            configGetInt(&gContentConfig, CONTENT_CONFIG_COMBAT_SECTION, "science_on_critters", &scienceOnCritters, 0);
            if (scienceOnCritters == 1 && obj == gDude) {
                return true;
            }
            if (scienceOnCritters == 2) {
                return true;
            }
            return false;
        }
        if (type == OBJ_TYPE_ITEM) {
            return itemGetType(obj) == ITEM_TYPE_CONTAINER || obj->sid != -1;
        }
        if (type == OBJ_TYPE_SCENERY) {
            return _obj_action_can_use(obj) || obj->sid != -1 || isDoorScenery(obj);
        }
        if (type == OBJ_TYPE_WALL || type == OBJ_TYPE_MISC) {
            return obj->sid != -1;
        }
        return false;

    case GAME_MOUSE_MODE_USE_CROSSHAIR:
        if (type == OBJ_TYPE_CRITTER) {
            return true;
        }
        if (type == OBJ_TYPE_ITEM) {
            return itemGetType(obj) == ITEM_TYPE_CONTAINER || obj->sid != -1 || !_proto_action_can_pickup(ProtoId(obj));
        }
        if (type == OBJ_TYPE_SCENERY) {
            return _obj_action_can_use(obj) || obj->sid != -1 || isDoorScenery(obj);
        }
        if (type == OBJ_TYPE_WALL || type == OBJ_TYPE_MISC) {
            return obj->sid != -1;
        }
        return false;

    default:
        return false;
    }
}

bool touchControlsApplyActiveTargetingOn(Object* target)
{
    int mode = gameMouseGetMode();
    if (!touchControlsIsTargetingMode(mode)) {
        return false;
    }
    if (target == nullptr) {
        soundPlayFile("iisxxxx1");
        if (gDude != nullptr && tileIsValid(gDude->tile)) {
            int fbTile = tileIsValid(gGamepadCursorTile) ? gGamepadCursorTile : gDude->tile;
            explorationUxShowWorldFeedback(gDude, fbTile, WorldFeedbackKind::Info, 1308, "Target");
        }
        return true;
    }
    if (!touchControlsIsSkillTargetable(target, mode)) {
        soundPlayFile("iisxxxx1");
        explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Blocked, 1308, "Target");
        return true;
    }

    if (mode == GAME_MOUSE_MODE_USE_CROSSHAIR) {
        Object* activeItem = nullptr;
        if (interfaceGetActiveItem(&activeItem) == -1 || activeItem == nullptr) {
            soundPlayFile("iisxxxx1");
            gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
            gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
            if (!isInCombat() && settings.handheld.steer_mode == 0) {
                gGamepadSnappedTarget = nullptr;
            }
            return true;
        }
        if (isInCombat() && gDude != nullptr) {
            HitMode hitMode = interfaceGetCurrentHand()
                ? HIT_MODE_RIGHT_WEAPON_PRIMARY
                : HIT_MODE_LEFT_WEAPON_PRIMARY;
            int actionPointsRequired = itemGetActionPointCost(gDude, hitMode, false);
            if (actionPointsRequired > gDude->data.critter.combat.ap) {
                soundPlayFile("iisxxxx1");
                explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Blocked, 1497, "Not enough AP");
                return true;
            }
        }
        mapHintsSetDestination(-1);
        mapHintsSetInteraction(target);
        playerUseActiveItemOn(target);
        gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
        gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
        if (!isInCombat() && settings.handheld.steer_mode == 0) {
            gGamepadSnappedTarget = nullptr;
        }
    } else {
        Skill skill = gameMouseGetModeSkill(mode);
        if (playerUseSkillOn(skill, target) != -1) {
            mapHintsSetDestination(-1);
            mapHintsSetInteraction(target);
            gameMouseSetMode(GAME_MOUSE_MODE_MOVE);
            gLastTargetingMouseMode = GAME_MOUSE_MODE_INVALID;
            if (!isInCombat() && settings.handheld.steer_mode == 0) {
                gGamepadSnappedTarget = nullptr;
            }
        } else {
            soundPlayFile("iisxxxx1");
            explorationUxShowWorldFeedback(target, -1, WorldFeedbackKind::Blocked, 1496, "Cannot reach");
        }
    }
    return true;
}

bool touchControlsGamepadHandledTargetingFrame()
{
    return gTargetingConsumedGamepadFrame;
}

void touchControlsUpdateCameraFollow()
{
    unsigned int nowMs = SDL_GetTicks();
    if (gLastCameraFollowTickMs == 0) {
        gLastCameraFollowTickMs = nowMs;
        if (gDude != nullptr) {
            gLastFollowDudeTile = gDude->tile;
        }
        return;
    }
    float dtSec = std::clamp(static_cast<float>(nowMs - gLastCameraFollowTickMs) / 1000.0f, 0.001f, 0.05f);
    gLastCameraFollowTickMs = nowMs;

    if (!gGameLoaded || gDude == nullptr || isoIsDisabled() || muiHasModal() || windowIsModalShown()) {
        return;
    }

    bool tileChanged = (gLastFollowDudeTile != -1 && gDude->tile != gLastFollowDudeTile);
    bool dudeAnimating = (animationIsBusy(gDude) != 0) || tileChanged;
    gLastFollowDudeTile = gDude->tile;
    if (dudeAnimating) {
        gLastDudeMotionMs = nowMs;
    }

    // Keep 60 FPS active during movement, combat, or zoom transitions so LTPO
    // displays do not drop to 30 FPS mid-walk.
    if (dudeAnimating || isInCombat() || gR3MagnifierActive || gR3RestoringZoom) {
        fpsLimiterNotifyActivity();
    }

    bool inGlideTail = (gLastDudeMotionMs != 0 && static_cast<unsigned int>(nowMs - gLastDudeMotionMs) <= 280u);
    if (isInCombat()
        || settings.handheld.camera_follow_mode <= 0
        || gCameraManualPanOverride
        || !(dudeAnimating || inGlideTail)
        || !touchControlsViewMayMove()
        || !gameMouseIsMapInputEnabled()
        || gameUiIsDisabledByScript()) {
        return;
    }

    int sx = 0;
    int sy = 0;
    if (!getObjectScreenAnchor(gDude, &sx, &sy)) {
        return;
    }

    CameraFollowStep step = computeExplorationCameraFollow(
        settings.handheld.camera_follow_mode,
        static_cast<float>(sx),
        static_cast<float>(sy),
        static_cast<float>(screenGetWidth()),
        static_cast<float>(screenGetVisibleHeight()),
        dtSec,
        gCameraManualPanOverride);
    if (std::fabs(step.panDx) >= 0.25f || std::fabs(step.panDy) >= 0.25f) {
        worldViewPanBy(step.panDx, step.panDy);
        fpsLimiterNotifyActivity();
    }
}

} // namespace fallout
