#ifndef SFALL_EXT_H
#define SFALL_EXT_H

#include <string>

struct XFile;
typedef XFile File;

namespace fallout {

bool sfallParseModOrderLine(const std::string& rawLine, std::string* outEntry);
bool sfallIsIncompatibleX86Mod(const std::string& modPath);

void sfallLoadMods();
bool sfallSaveGameData(File* stream);
bool sfallLoadGameData(File* stream);

} // namespace fallout

#endif /* SFALL_EXT_H */
