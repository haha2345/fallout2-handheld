#ifndef FALLOUT_PLATFORM_ANDROID_PATHS_H_
#define FALLOUT_PLATFORM_ANDROID_PATHS_H_

#include <string>

namespace fallout {

// The app's folders, as it chose them (MainActivity, Games.java): every game
// lives in a folder of its own.

// The current game's folder, as on a computer (the engine works in it).
const std::string& androidGameFolder();

// The current game's private folder: the port's records of its saves
// (save_records.h, save_compatibility.h).
const std::string& androidGameDataFolder();

// [name] in the app's own external folder, shared by all its games: the marks
// of a run (error_report.h, game_card.cc) and legacy external ce.dat fallback.
std::string androidAppFile(const char* name);

// [name] in the app's private internal storage (`getFilesDir()`, pure ext4/f2fs
// without Android Scoped Storage FUSE), used as the primary location for bundled
// read-only engine assets such as `ce.dat`.
std::string androidInternalAppFile(const char* name);

// Private offline log folder (`getExternalFilesDir/logs`) and user-visible log
// mirror (`getExternalMediaDirs/logs`), or empty if unavailable.
const std::string& androidLogsFolder();
const std::string& androidPublicLogsFolder();
void androidShareLogs(const std::string& reportText);

} // namespace fallout

#endif /* FALLOUT_PLATFORM_ANDROID_PATHS_H_ */
