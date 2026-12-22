#include "mui_focus.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>

#include <SDL.h>

#include "gamepad_input.h"
#include "hud_layout.h"

namespace fallout {

namespace {

    enum class NavDir {
        None,
        Up,
        Down,
        Left,
        Right,
    };

    struct RegisteredWidget {
        std::string id;
        MuiRect rect;
        std::string parentScrollId;
    };

    struct RegisteredScroll {
        std::string scrollId;
        MuiRect rect;
        float offset = 0.0f;
        float contentSize = 0.0f;
        bool horizontal = false;
    };

    struct PendingAutoStep {
        bool active = false;
        NavDir dir = NavDir::None;
        std::string scrollId;
    };

    struct ScopeState {
        std::string focusedId;
        MuiRect lastFocusedRect;
        bool hasLastRect = false;
        bool preferContentOnFallback = true;
        std::vector<std::string> lastFrameWidgetIds;
        PendingAutoStep pendingAutoStep;
    };

    bool isChromeOrDangerFallbackWidget(const std::string& id)
    {
        auto endsWith = [&](const char* suffix) {
            size_t len = std::char_traits<char>::length(suffix);
            return id.size() >= len && id.compare(id.size() - len, len, suffix) == 0;
        };
        if (endsWith(".close") || endsWith(".back") || endsWith(".reset") || endsWith(".reset_page")) {
            return true;
        }
        return id.find(".tab.") != std::string::npos
            || id.find(".handheld_tab.") != std::string::npos
            || id.find(".nav.") != std::string::npos
            || id.find(".sections.") != std::string::npos
            || id.find("subtab.") != std::string::npos;
    }

    constexpr unsigned int kLongPressMs = 450;
    constexpr unsigned int kStickInitialDelayMs = 380;
    constexpr unsigned int kStickRepeatIntervalMs = 110;
    constexpr float kStickNavThreshold = 0.52f;
    constexpr float kRightStickScrollDpPerSec = 520.0f;

    void* gCurrentScopeKey = nullptr;
    MuiRect gScreenRect;
    unsigned int gNowMs = 0;
    unsigned int gLastNowMs = 0;

    std::vector<MuiRect> gManualClipStack;
    std::vector<RegisteredWidget> gFrameWidgets;
    std::vector<RegisteredScroll> gFrameScrolls;

    const RegisteredWidget* pickDefaultContentWidget()
    {
        for (const RegisteredWidget& w : gFrameWidgets) {
            if (!isChromeOrDangerFallbackWidget(w.id)) {
                return &w;
            }
        }
        return gFrameWidgets.empty() ? nullptr : &gFrameWidgets.front();
    }

    std::unordered_map<void*, ScopeState> gScopes;
    std::unordered_map<std::string, float> gPendingScrollOffsets;

    // Confirm (A) state across tap vs long-press.
    void* gConfirmOriginScope = nullptr;
    std::string gConfirmOriginId;
    bool gConfirmLongPressFired = false;
    bool gConfirmAutoBindPending = false;

    // Left stick 4-way repeater state.
    NavDir gHeldStickDir = NavDir::None;
    unsigned int gNextStickRepeatMs = 0;

    // Trigger edge detection for LT / RT in UI.
    bool gPrevLtDown = false;
    bool gPrevRtDown = false;

    // Per-frame consumed mask for muiFocusPollUiButton.
    unsigned int gPolledActionMask = 0;

    MuiRect intersectRect(const MuiRect& a, const MuiRect& b)
    {
        float x0 = std::max(a.x, b.x);
        float y0 = std::max(a.y, b.y);
        float x1 = std::min(a.right(), b.right());
        float y1 = std::min(a.bottom(), b.bottom());
        if (x1 <= x0 || y1 <= y0) {
            return { x0, y0, 0.0f, 0.0f };
        }
        return { x0, y0, x1 - x0, y1 - y0 };
    }

    MuiRect currentEffectiveClip()
    {
        MuiRect clip = gScreenRect;
        if (!gManualClipStack.empty()) {
            clip = intersectRect(clip, gManualClipStack.back());
        }
        SDL_Renderer* renderer = muiDrawGetRenderer();
        if (renderer != nullptr && SDL_RenderIsClipEnabled(renderer)) {
            SDL_Rect sdlClip;
            SDL_RenderGetClipRect(renderer, &sdlClip);
            MuiRect rClip = {
                static_cast<float>(sdlClip.x),
                static_cast<float>(sdlClip.y),
                static_cast<float>(sdlClip.w),
                static_cast<float>(sdlClip.h),
            };
            clip = intersectRect(clip, rClip);
        }
        return clip;
    }

    std::string resolveParentScroll(const std::string& id, const MuiRect& rect, const std::string& explicitScrollId)
    {
        if (!explicitScrollId.empty()) {
            return explicitScrollId;
        }

        // First pass: prefix match ("scrollId." + ...) with intersecting rect.
        for (auto it = gFrameScrolls.rbegin(); it != gFrameScrolls.rend(); ++it) {
            if (id.size() > it->scrollId.size()
                && id.compare(0, it->scrollId.size(), it->scrollId) == 0
                && id[it->scrollId.size()] == '.') {
                MuiRect overlap = intersectRect(rect, it->rect);
                if (overlap.w > 0.0f && overlap.h > 0.0f) {
                    return it->scrollId;
                }
            }
        }

        // Second pass: geometric containment inside a registered scroll area.
        for (auto it = gFrameScrolls.rbegin(); it != gFrameScrolls.rend(); ++it) {
            if (it->rect.contains(rect.centerX(), rect.centerY())) {
                return it->scrollId;
            }
        }

        return "";
    }

    const RegisteredWidget* findFrameWidget(const std::string& id)
    {
        for (const RegisteredWidget& w : gFrameWidgets) {
            if (w.id == id) {
                return &w;
            }
        }
        return nullptr;
    }

    const RegisteredScroll* findFrameScroll(const std::string& scrollId)
    {
        for (const RegisteredScroll& s : gFrameScrolls) {
            if (s.scrollId == scrollId) {
                return &s;
            }
        }
        return nullptr;
    }

    float intervalDistance(float a0, float a1, float b0, float b1)
    {
        if (b1 < a0) {
            return a0 - b1;
        }
        if (b0 > a1) {
            return b0 - a1;
        }
        return 0.0f;
    }

    const RegisteredWidget* findBestDirectionalCandidate(const RegisteredWidget& cur, NavDir dir, const std::string& restrictScrollId)
    {
        float ux = 0.0f;
        float uy = 0.0f;
        switch (dir) {
        case NavDir::Up:
            uy = -1.0f;
            break;
        case NavDir::Down:
            uy = 1.0f;
            break;
        case NavDir::Left:
            ux = -1.0f;
            break;
        case NavDir::Right:
            ux = 1.0f;
            break;
        default:
            return nullptr;
        }

        bool horizontalMove = (dir == NavDir::Left || dir == NavDir::Right);
        float cx = cur.rect.centerX();
        float cy = cur.rect.centerY();

        const RegisteredWidget* bestPrimary = nullptr;
        float bestPrimaryScore = std::numeric_limits<float>::max();
        const RegisteredWidget* bestFallback = nullptr;
        float bestFallbackScore = std::numeric_limits<float>::max();

        for (const RegisteredWidget& cand : gFrameWidgets) {
            if (cand.id == cur.id) {
                continue;
            }
            if (!restrictScrollId.empty() && cand.parentScrollId != restrictScrollId) {
                continue;
            }

            float dx = cand.rect.centerX() - cx;
            float dy = cand.rect.centerY() - cy;
            float proj = dx * ux + dy * uy;
            if (proj <= 1.0f) {
                continue;
            }

            float perpCenter = std::fabs(dx * (-uy) + dy * ux);
            float perpEdge = horizontalMove
                ? intervalDistance(cur.rect.y, cur.rect.bottom(), cand.rect.y, cand.rect.bottom())
                : intervalDistance(cur.rect.x, cur.rect.right(), cand.rect.x, cand.rect.right());
            float perp = perpEdge * 0.75f + perpCenter * 0.25f;

            // Slight cohesion bonus for widgets in the same scroll container.
            float scrollBonus = (!cur.parentScrollId.empty() && cand.parentScrollId == cur.parentScrollId) ? 0.0f : 12.0f;
            float score = proj + perp * 2.4f + scrollBonus;

            // Primary 55-degree half-angle cone (tan(55) ~ 1.43).
            if (perp <= proj * 1.45f) {
                if (score < bestPrimaryScore) {
                    bestPrimaryScore = score;
                    bestPrimary = &cand;
                }
            } else if (perp <= proj * 5.6f) {
                if (score < bestFallbackScore) {
                    bestFallbackScore = score;
                    bestFallback = &cand;
                }
            }
        }

        return bestPrimary != nullptr ? bestPrimary : bestFallback;
    }

    void ensureWidgetInScrollView(const RegisteredWidget& widget)
    {
        if (widget.parentScrollId.empty()) {
            return;
        }
        const RegisteredScroll* scroll = findFrameScroll(widget.parentScrollId);
        if (scroll == nullptr) {
            return;
        }

        float viewLen = scroll->horizontal ? scroll->rect.w : scroll->rect.h;
        float maxOffset = std::max(scroll->contentSize - viewLen, 0.0f);
        if (maxOffset <= 0.0f) {
            return;
        }

        float margin = std::min(8.0f, viewLen * 0.1f);
        float delta = 0.0f;
        if (scroll->horizontal) {
            if (widget.rect.x < scroll->rect.x + margin) {
                delta = widget.rect.x - (scroll->rect.x + margin);
            } else if (widget.rect.right() > scroll->rect.right() - margin) {
                delta = widget.rect.right() - (scroll->rect.right() - margin);
            }
        } else {
            if (widget.rect.y < scroll->rect.y + margin) {
                delta = widget.rect.y - (scroll->rect.y + margin);
            } else if (widget.rect.bottom() > scroll->rect.bottom() - margin) {
                delta = widget.rect.bottom() - (scroll->rect.bottom() - margin);
            }
        }

        if (std::fabs(delta) > 0.5f) {
            float newOffset = std::clamp(scroll->offset + delta, 0.0f, maxOffset);
            if (std::fabs(newOffset - scroll->offset) > 0.5f) {
                gPendingScrollOffsets[scroll->scrollId] = newOffset;
            }
        }
    }

    NavDir pollLeftStickDirection(unsigned int nowMs)
    {
        float lx = 0.0f;
        float ly = 0.0f;
        gamepadLeftStick(&lx, &ly);

        NavDir curDir = NavDir::None;
        if (std::hypot(lx, ly) >= kStickNavThreshold) {
            if (std::fabs(lx) > std::fabs(ly)) {
                curDir = lx < 0.0f ? NavDir::Left : NavDir::Right;
            } else {
                curDir = ly < 0.0f ? NavDir::Up : NavDir::Down;
            }
        }

        if (curDir == NavDir::None) {
            gHeldStickDir = NavDir::None;
            return NavDir::None;
        }

        if (curDir != gHeldStickDir) {
            gHeldStickDir = curDir;
            gNextStickRepeatMs = nowMs + kStickInitialDelayMs;
            return curDir;
        }

        if (static_cast<int>(nowMs - gNextStickRepeatMs) >= 0) {
            gNextStickRepeatMs = nowMs + kStickRepeatIntervalMs;
            return curDir;
        }

        return NavDir::None;
    }

    NavDir pollNavigationDirection(unsigned int nowMs)
    {
        if (gamepadUiRepeatPressed(GamepadButton::DPadUp)) {
            return NavDir::Up;
        }
        if (gamepadUiRepeatPressed(GamepadButton::DPadDown)) {
            return NavDir::Down;
        }
        if (gamepadUiRepeatPressed(GamepadButton::DPadLeft)) {
            return NavDir::Left;
        }
        if (gamepadUiRepeatPressed(GamepadButton::DPadRight)) {
            return NavDir::Right;
        }
        return pollLeftStickDirection(nowMs);
    }

    const RegisteredWidget* pickClosestWidget(const MuiRect& targetRect)
    {
        const RegisteredWidget* best = nullptr;
        float bestDist = std::numeric_limits<float>::max();
        for (const RegisteredWidget& w : gFrameWidgets) {
            float dx = w.rect.centerX() - targetRect.centerX();
            float dy = w.rect.centerY() - targetRect.centerY();
            float d = dx * dx + dy * dy;
            if (d < bestDist) {
                bestDist = d;
                best = &w;
            }
        }
        return best;
    }

} // namespace

void muiFocusBeginFrame(void* scopeKey, const MuiRect& screenRect, unsigned int nowMs)
{
    gCurrentScopeKey = scopeKey;
    gScreenRect = screenRect;
    gNowMs = nowMs;
    gManualClipStack.clear();
    gFrameWidgets.clear();
    gFrameScrolls.clear();

    if (gamepadUiJustPressed(GamepadButton::A)) {
        gConfirmOriginScope = scopeKey;
        gConfirmLongPressFired = false;
        gConfirmAutoBindPending = false;
        if (scopeKey != nullptr) {
            auto it = gScopes.find(scopeKey);
            if (it != gScopes.end()) {
                gConfirmOriginId = it->second.focusedId;
                bool existsInLastFrame = !gConfirmOriginId.empty()
                    && std::find(it->second.lastFrameWidgetIds.begin(), it->second.lastFrameWidgetIds.end(), gConfirmOriginId) != it->second.lastFrameWidgetIds.end();
                if (!existsInLastFrame) {
                    gConfirmAutoBindPending = true;
                }
            } else {
                gConfirmOriginId.clear();
                gConfirmAutoBindPending = true;
            }
        } else {
            gConfirmOriginId.clear();
        }
    }
    if (!gamepadUiPressed(GamepadButton::A) && !gamepadUiJustReleased(GamepadButton::A)) {
        gConfirmOriginScope = nullptr;
        gConfirmOriginId.clear();
        gConfirmLongPressFired = false;
        gConfirmAutoBindPending = false;
    }
}

void muiFocusPushClip(const MuiRect& clipRect)
{
    if (gManualClipStack.empty()) {
        gManualClipStack.push_back(clipRect);
    } else {
        gManualClipStack.push_back(intersectRect(gManualClipStack.back(), clipRect));
    }
}

void muiFocusPopClip()
{
    if (!gManualClipStack.empty()) {
        gManualClipStack.pop_back();
    }
}

void muiFocusRegisterWidget(const std::string& id, const MuiRect& rect, const std::string& parentScrollId)
{
    if (gCurrentScopeKey == nullptr || id.empty() || rect.w <= 0.5f || rect.h <= 0.5f) {
        return;
    }

    MuiRect clip = currentEffectiveClip();
    MuiRect visible = intersectRect(rect, clip);
    if (visible.w < std::min(rect.w * 0.25f, 4.0f) || visible.h < std::min(rect.h * 0.25f, 4.0f)) {
        return;
    }

    std::string resolvedScroll = resolveParentScroll(id, rect, parentScrollId);

    for (RegisteredWidget& existing : gFrameWidgets) {
        if (existing.id == id) {
            existing.rect = rect;
            existing.parentScrollId = resolvedScroll;
            return;
        }
    }

    gFrameWidgets.push_back({ id, rect, std::move(resolvedScroll) });

    // First-press A liveness: if A was pressed while focusedId was empty or belonged to
    // a previous tab/page, bind focus immediately to the first primary content widget.
    if (gConfirmAutoBindPending
        && gConfirmOriginScope == gCurrentScopeKey
        && !isChromeOrDangerFallbackWidget(id)) {
        ScopeState& scope = gScopes[gCurrentScopeKey];
        scope.focusedId = id;
        scope.lastFocusedRect = rect;
        scope.hasLastRect = true;
        scope.preferContentOnFallback = false;
        gConfirmOriginId = id;
        gConfirmAutoBindPending = false;
    }
}

void muiFocusRegisterScroll(const std::string& scrollId, const MuiRect& rect, float offset, float contentSize, bool horizontal)
{
    if (gCurrentScopeKey == nullptr || scrollId.empty()) {
        return;
    }

    for (RegisteredScroll& existing : gFrameScrolls) {
        if (existing.scrollId == scrollId) {
            existing.rect = rect;
            existing.offset = offset;
            existing.contentSize = contentSize;
            existing.horizontal = horizontal;
            return;
        }
    }

    gFrameScrolls.push_back({ scrollId, rect, offset, contentSize, horizontal });
}

bool muiFocusConsumeScrollDelta(const std::string& scrollId, float* outNewOffset)
{
    auto it = gPendingScrollOffsets.find(scrollId);
    if (it == gPendingScrollOffsets.end()) {
        return false;
    }
    if (outNewOffset != nullptr) {
        *outNewOffset = it->second;
    }
    gPendingScrollOffsets.erase(it);
    return true;
}

bool muiFocusIsFocused(const std::string& id)
{
    if (!gamepadIsActive() || gCurrentScopeKey == nullptr || id.empty()) {
        return false;
    }
    auto it = gScopes.find(gCurrentScopeKey);
    return it != gScopes.end() && !it->second.focusedId.empty() && it->second.focusedId == id;
}

bool muiFocusConsumeAction(const std::string& id, bool* outTriggeredTap, bool* outTriggeredLongPress)
{
    if (outTriggeredTap != nullptr) {
        *outTriggeredTap = false;
    }
    if (outTriggeredLongPress != nullptr) {
        *outTriggeredLongPress = false;
    }

    if (!gamepadIsActive() || gCurrentScopeKey == nullptr || !muiFocusIsFocused(id)) {
        return false;
    }

    if (gConfirmOriginScope != gCurrentScopeKey || gConfirmOriginId != id) {
        return false;
    }

    if (outTriggeredLongPress == nullptr) {
        if (gamepadUiJustPressed(GamepadButton::A)) {
            if (outTriggeredTap != nullptr) {
                *outTriggeredTap = true;
            }
            return true;
        }
        return false;
    }

    if (gamepadUiPressed(GamepadButton::A) && !gConfirmLongPressFired && gamepadUiHeldMs(GamepadButton::A) >= kLongPressMs) {
        gConfirmLongPressFired = true;
        *outTriggeredLongPress = true;
        return true;
    }

    if (gamepadUiJustReleased(GamepadButton::A) && !gConfirmLongPressFired) {
        if (outTriggeredTap != nullptr) {
            *outTriggeredTap = true;
        }
        return true;
    }

    return false;
}

bool muiFocusPollUiButton(MuiFocusAction action)
{
    if (!gamepadIsActive()) {
        return false;
    }

    unsigned int bit = 1u << static_cast<unsigned int>(action);
    if ((gPolledActionMask & bit) != 0) {
        return false;
    }

    bool triggered = false;
    switch (action) {
    case MuiFocusAction::Confirm:
        triggered = gamepadUiJustPressed(GamepadButton::A);
        break;
    case MuiFocusAction::Back:
        triggered = gamepadUiJustPressed(GamepadButton::B);
        break;
    case MuiFocusAction::X:
        triggered = gamepadUiJustPressed(GamepadButton::X);
        break;
    case MuiFocusAction::Y:
        triggered = gamepadUiJustPressed(GamepadButton::Y);
        break;
    case MuiFocusAction::LB:
        triggered = gamepadUiJustPressed(GamepadButton::LB);
        break;
    case MuiFocusAction::RB:
        triggered = gamepadUiJustPressed(GamepadButton::RB);
        break;
    case MuiFocusAction::LT:
        triggered = !gPrevLtDown && gamepadLeftTrigger() >= 0.5f;
        break;
    case MuiFocusAction::RT:
        triggered = !gPrevRtDown && gamepadRightTrigger() >= 0.5f;
        break;
    case MuiFocusAction::Select:
        triggered = gamepadUiJustPressed(GamepadButton::Select);
        break;
    case MuiFocusAction::Start:
        triggered = gamepadUiJustPressed(GamepadButton::Start);
        break;
    }

    if (triggered) {
        gPolledActionMask |= bit;
    }
    return triggered;
}

void muiFocusEndFrame(bool hasInteractiveScreen)
{
    float dtSec = gLastNowMs != 0 && gNowMs >= gLastNowMs
        ? std::clamp(static_cast<float>(gNowMs - gLastNowMs) / 1000.0f, 0.0f, 0.05f)
        : 0.016f;
    gLastNowMs = gNowMs;

    if (hasInteractiveScreen && gCurrentScopeKey != nullptr && !gFrameWidgets.empty()) {
        ScopeState& scope = gScopes[gCurrentScopeKey];
        scope.lastFrameWidgetIds.clear();
        scope.lastFrameWidgetIds.reserve(gFrameWidgets.size());
        for (const RegisteredWidget& w : gFrameWidgets) {
            scope.lastFrameWidgetIds.push_back(w.id);
        }
        const RegisteredWidget* cur = !scope.focusedId.empty() ? findFrameWidget(scope.focusedId) : nullptr;
        if (cur == nullptr) {
            cur = (!scope.preferContentOnFallback && scope.hasLastRect)
                ? pickClosestWidget(scope.lastFocusedRect)
                : pickDefaultContentWidget();
            if (cur != nullptr) {
                scope.focusedId = cur->id;
                scope.lastFocusedRect = cur->rect;
                scope.hasLastRect = true;
                scope.preferContentOnFallback = false;
            }
        }

        if (gamepadIsActive() && cur != nullptr) {
            // Apply pending auto-step from an edge-reveal scroll on the previous frame.
            if (scope.pendingAutoStep.active) {
                PendingAutoStep step = scope.pendingAutoStep;
                scope.pendingAutoStep = PendingAutoStep();
                const RegisteredWidget* next = findBestDirectionalCandidate(*cur, step.dir, step.scrollId);
                if (next != nullptr) {
                    scope.focusedId = next->id;
                    scope.lastFocusedRect = next->rect;
                    scope.hasLastRect = true;
                    cur = next;
                    ensureWidgetInScrollView(*cur);
                }
            }

            // Right stick drives current scroll container.
            float rx = 0.0f;
            float ry = 0.0f;
            gamepadRightStick(&rx, &ry);
            if (rx != 0.0f || ry != 0.0f) {
                const RegisteredScroll* targetScroll = !cur->parentScrollId.empty()
                    ? findFrameScroll(cur->parentScrollId)
                    : nullptr;
                if (targetScroll == nullptr || targetScroll->contentSize <= (targetScroll->horizontal ? targetScroll->rect.w : targetScroll->rect.h)) {
                    targetScroll = nullptr;
                    for (const RegisteredScroll& s : gFrameScrolls) {
                        float viewLen = s.horizontal ? s.rect.w : s.rect.h;
                        if (s.contentSize > viewLen) {
                            targetScroll = &s;
                            break;
                        }
                    }
                }
                if (targetScroll != nullptr) {
                    float viewLen = targetScroll->horizontal ? targetScroll->rect.w : targetScroll->rect.h;
                    float maxOffset = std::max(targetScroll->contentSize - viewLen, 0.0f);
                    float axis = targetScroll->horizontal ? rx : ry;
                    if (maxOffset > 0.0f && std::fabs(axis) > 0.01f) {
                        float speed = kRightStickScrollDpPerSec * hudGetPixelsPerDp();
                        float newOffset = std::clamp(targetScroll->offset + axis * speed * dtSec, 0.0f, maxOffset);
                        gPendingScrollOffsets[targetScroll->scrollId] = newOffset;
                    }
                }
            }

            // D-Pad / Left Stick 4-way navigation.
            NavDir dir = pollNavigationDirection(gNowMs);
            if (dir != NavDir::None) {
                // Check if we are at the edge of a scrollable list with off-screen items remaining.
                bool scrolledToReveal = false;
                if (!cur->parentScrollId.empty()) {
                    const RegisteredScroll* scroll = findFrameScroll(cur->parentScrollId);
                    if (scroll != nullptr) {
                        bool alongScroll = (scroll->horizontal && (dir == NavDir::Left || dir == NavDir::Right))
                            || (!scroll->horizontal && (dir == NavDir::Up || dir == NavDir::Down));
                        if (alongScroll && findBestDirectionalCandidate(*cur, dir, scroll->scrollId) == nullptr) {
                            float viewLen = scroll->horizontal ? scroll->rect.w : scroll->rect.h;
                            float maxOffset = std::max(scroll->contentSize - viewLen, 0.0f);
                            bool forward = (dir == NavDir::Down || dir == NavDir::Right);
                            bool canScroll = forward ? (scroll->offset < maxOffset - 0.5f) : (scroll->offset > 0.5f);
                            if (canScroll) {
                                float itemLen = scroll->horizontal ? cur->rect.w : cur->rect.h;
                                float step = std::min(itemLen * 1.15f, viewLen * 0.45f);
                                float newOffset = std::clamp(scroll->offset + (forward ? step : -step), 0.0f, maxOffset);
                                gPendingScrollOffsets[scroll->scrollId] = newOffset;
                                scope.pendingAutoStep = { true, dir, scroll->scrollId };
                                scrolledToReveal = true;
                            }
                        }
                    }
                }

                if (!scrolledToReveal) {
                    const RegisteredWidget* next = findBestDirectionalCandidate(*cur, dir, "");
                    if (next != nullptr) {
                        scope.focusedId = next->id;
                        scope.lastFocusedRect = next->rect;
                        scope.hasLastRect = true;
                        cur = next;
                        ensureWidgetInScrollView(*cur);
                    }
                }
            }

            scope.lastFocusedRect = cur->rect;
            scope.hasLastRect = true;
        }
    }

    gPrevLtDown = gamepadLeftTrigger() >= 0.5f;
    gPrevRtDown = gamepadRightTrigger() >= 0.5f;
    gPolledActionMask = 0;

    gManualClipStack.clear();
    gFrameWidgets.clear();
    gFrameScrolls.clear();
    gCurrentScopeKey = nullptr;
}

void muiFocusRemoveScope(void* scopeKey)
{
    if (scopeKey == nullptr) {
        return;
    }
    gScopes.erase(scopeKey);
    if (gConfirmOriginScope == scopeKey) {
        gConfirmOriginScope = nullptr;
        gConfirmOriginId.clear();
        gConfirmLongPressFired = false;
        gConfirmAutoBindPending = false;
    }
}

void muiFocusInvalidateScopeFocus(bool preferContentWidget)
{
    if (gCurrentScopeKey == nullptr) {
        return;
    }
    ScopeState& scope = gScopes[gCurrentScopeKey];
    scope.focusedId.clear();
    scope.hasLastRect = false;
    scope.preferContentOnFallback = preferContentWidget;
    scope.lastFrameWidgetIds.clear();
    if (gConfirmOriginScope == gCurrentScopeKey) {
        gConfirmOriginId.clear();
        gConfirmAutoBindPending = false;
    }
}

void muiFocusResetConfirm()
{
    gConfirmOriginScope = nullptr;
    gConfirmOriginId.clear();
    gConfirmLongPressFired = false;
    gConfirmAutoBindPending = false;
    gPolledActionMask = 0;
}

} // namespace fallout
