#include "exploration_ux_policy.h"

#include <cstring>

namespace fallout {

std::string explorationUxResolvePinsPath(const char* gameConfigPath, const char* internalStorageDir)
{
    constexpr const char* kPinsFileName = "handheld_pins.ini";

    if (gameConfigPath != nullptr && gameConfigPath[0] != '\0') {
        const char* lastSlash = std::strrchr(gameConfigPath, '/');
        const char* lastBackslash = std::strrchr(gameConfigPath, '\\');
        const char* sep = lastSlash;
        if (lastBackslash != nullptr && (sep == nullptr || lastBackslash > sep)) {
            sep = lastBackslash;
        }
        if (sep != nullptr && sep > gameConfigPath) {
            return std::string(gameConfigPath, static_cast<size_t>(sep - gameConfigPath + 1)) + kPinsFileName;
        }
    }

    if (internalStorageDir != nullptr && internalStorageDir[0] != '\0') {
        std::string dir(internalStorageDir);
        char back = dir.back();
        if (back != '/' && back != '\\') {
            dir.push_back('/');
        }
        return dir + kPinsFileName;
    }

    return std::string(kPinsFileName);
}

} // namespace fallout
