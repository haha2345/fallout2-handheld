#ifndef FALLOUT_MUI_SKIN_H_
#define FALLOUT_MUI_SKIN_H_

#include <string>

#include <SDL.h>

#include "mui.h"
#include "mui_draw.h"

namespace fallout {

// 1998 Wasteland Industrial UI Skin tokens and drawing primitives.
// Reproduces Fallout 2's riveted cold-rolled steel chassis, recessed CRT
// phosphor displays, red dome/push buttons, 7-segment LED counters,
// mechanical toggle switches, and amber-gold gamepad focus brackets.

constexpr MuiColor kSkinSteelBg = muiRgb(0x383A35);
constexpr MuiColor kSkinSteelLight = muiRgb(0x6C7066);
constexpr MuiColor kSkinSteelDark = muiRgb(0x161714);
constexpr MuiColor kSkinHazardYellow = muiRgb(0xC89B28);

constexpr MuiColor kSkinCrtBg = muiRgb(0x060E07);
constexpr MuiColor kSkinCrtShadow = muiRgb(0x020502);
constexpr MuiColor kSkinCrtGreen = muiRgb(0x3CF800);
constexpr MuiColor kSkinCrtGreenBright = muiRgb(0x8AFF70);
constexpr MuiColor kSkinCrtGreenDim = muiRgb(0x246B1B);
constexpr MuiColor kSkinAmber = muiRgb(0xEFE000);
constexpr MuiColor kSkinBronze = muiRgb(0xC8A838);
constexpr MuiColor kSkinDangerRed = muiRgb(0xFF3B2F);
constexpr MuiColor kSkinLedRed = muiRgb(0xFF4236);
constexpr MuiColor kSkinLedOff = muiRgb(0x18291A);
constexpr MuiColor kSkinFocusGold = muiRgb(0xFFE040);

// Draws a 45-degree chamfered 3D cold-rolled steel panel with highlight/shadow
// bevels, optional corner hex rivets, and optional yellow-black hazard header
// bar with an etched brass title nameplate.
void muiSkinDrawMetalPanel(const MuiRect& rect, float dpScale, bool withRivets = true, bool withHazardHeader = false, const std::u32string& title = U"");

// Draws a recessed CRT green phosphor panel with deep inner shadow and
// optional horizontal scanlines.
void muiSkinDrawCrtPanel(const MuiRect& rect, float dpScale, bool scanlines = true);

// Draws Fallout's iconic red button: either the small round LED push-button
// (`LILREDUP/DN`, primaryBig == false) or the large rectangular push-button
// (`BIGREDUP/DN`, primaryBig == true). Sinks 1dp when pressed.
void muiSkinDrawRedButton(const MuiRect& rect, float dpScale, const std::u32string& label, float textSize, bool pressed, bool primaryBig = false, bool focused = false);

// Draws a general wasteland steel button with bevels and indicator LED bead.
void muiSkinDrawIndustrialButton(const MuiRect& rect, float dpScale, const std::u32string& label, float textSize, MuiButtonStyle style, bool pressed, bool focused = false);

// Draws a mechanical metal toggle switch with status LED.
void muiSkinDrawToggleSwitch(const MuiRect& rect, float dpScale, bool on, bool pressed);

// Draws a 7-segment LED digital counter inside [rect] with dim unlit segments
// and glowing active segments.
void muiSkinDrawLedNumber(const MuiRect& rect, float dpScale, const std::string& text, bool red = false);

// Draws wasteland amber-gold corner lock-on brackets with breathing glow.
void muiSkinDrawFocusBrackets(const MuiRect& rect, float dpScale, unsigned int nowMs);

// Plays the classic mechanical button click sound (`_gsound_red_butt_press`
// or `_gsound_med_butt_press`).
void muiSkinPlayButtonSound(bool bigRed = false);

} // namespace fallout

#endif /* FALLOUT_MUI_SKIN_H_ */
