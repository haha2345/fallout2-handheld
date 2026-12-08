#ifndef FALLOUT_EXPLORATION_UX_POLICY_H_
#define FALLOUT_EXPLORATION_UX_POLICY_H_

#include <string>

namespace fallout {

// Resolves the writable path for `handheld_pins.ini` next to the active
// game config directory (desktop/portable), falling back to Android's
// internal app storage directory when gameConfigPath has no directory prefix.
std::string explorationUxResolvePinsPath(const char* gameConfigPath, const char* internalStorageDir);

} // namespace fallout

#endif /* FALLOUT_EXPLORATION_UX_POLICY_H_ */
