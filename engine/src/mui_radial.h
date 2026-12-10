#ifndef FALLOUT_MUI_RADIAL_H_
#define FALLOUT_MUI_RADIAL_H_

#include <functional>
#include <string>
#include <vector>

#include "mui.h"
#include "mui_icons.h"

namespace fallout {

struct MuiRadialItem {
    int id;
    MuiIcon icon;
    std::u32string label;
    std::u32string detail;
    bool enabled = true;
    bool active = false;
};

// Opens the 1998 metal-bearing radial wheel centered at ([centerX], [centerY])
// in output pixels (pass 0, 0 to center inside the safe screen area).
void muiRadialOpen(const std::string& title, float centerX, float centerY, const std::vector<MuiRadialItem>& items, std::function<void(int itemId)> onSelect);

void muiRadialClose();
bool muiRadialIsOpen();

// Updates highlighted sector from a normalized gamepad stick vector (-1..1).
void muiRadialSetStick(float axisX, float axisY);

// Shows Hold & Flick center hints (Release to Confirm / Center to Cancel).
void muiRadialSetHoldFlickActive(bool active);

// Executes the currently highlighted enabled sector (A button or shoulder release).
// Closes the wheel either way. Returns true if an enabled item was triggered.
bool muiRadialConfirmSelected();

// Renders the active radial wheel and handles touch/pointer selection.
void muiRadialRender(MuiContext& ui);

} // namespace fallout

#endif /* FALLOUT_MUI_RADIAL_H_ */
