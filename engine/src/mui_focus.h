#ifndef FALLOUT_MUI_FOCUS_H_
#define FALLOUT_MUI_FOCUS_H_

#include <string>

#include "mui_draw.h"

namespace fallout {

enum class MuiFocusAction {
    Confirm,
    Back,
    X,
    Y,
    LB,
    RB,
    LT,
    RT,
    Select,
    Start,
};

void muiFocusBeginFrame(void* scopeKey, const MuiRect& screenRect, unsigned int nowMs);
void muiFocusPushClip(const MuiRect& clipRect);
void muiFocusPopClip();
void muiFocusRegisterWidget(const std::string& id, const MuiRect& rect, const std::string& parentScrollId = "");
void muiFocusRegisterScroll(const std::string& scrollId, const MuiRect& rect, float offset, float contentSize, bool horizontal);
bool muiFocusConsumeScrollDelta(const std::string& scrollId, float* outNewOffset);
bool muiFocusIsFocused(const std::string& id);
bool muiFocusConsumeAction(const std::string& id, bool* outTriggeredTap, bool* outTriggeredLongPress);
bool muiFocusPollUiButton(MuiFocusAction action);
void muiFocusEndFrame(bool hasInteractiveScreen);
void muiFocusRemoveScope(void* scopeKey);
void muiFocusInvalidateScopeFocus(bool preferContentWidget = true);
void muiFocusResetConfirm();

} // namespace fallout

#endif /* FALLOUT_MUI_FOCUS_H_ */
