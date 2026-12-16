#ifndef FALLOUT_MUI_CHEATS_H_
#define FALLOUT_MUI_CHEATS_H_

namespace fallout {

// Opens the modal Built-in Cheats panel (invoked from Control Center only).
// Safe to call only when `settings.handheld.cheats_enabled` is true; checks
// world/modal/barter/dialog guards before allowing entry.
void muiCheatsScreenRun();

} // namespace fallout

#endif /* FALLOUT_MUI_CHEATS_H_ */
