#ifndef SFALL_EXT_H
#define SFALL_EXT_H

#include <cstddef>
#include <string>
#include <vector>

struct XFile;
typedef XFile File;

namespace fallout {

enum class SfallModPolicyKind {
    UserOptional = 0,
    CoreRequired = 1,
    BlockedX86 = 2,
    ExclusiveCarSkin = 3,
};

struct SfallModEntry {
    std::string modPath;
    std::string inlineSpacing;
    std::string inlineComment;
    SfallModPolicyKind policy = SfallModPolicyKind::UserOptional;
    bool enabled = false;
    int rawLineIndex = -1;
};

class SfallModOrderDoc {
public:
    void clear();
    void parse(const std::string& content, const std::vector<std::string>& diskMods = {});
    bool toggleMod(size_t index, const char** outRejectReason = nullptr);
    std::string serialize() const;

    const std::vector<SfallModEntry>& entries() const { return entries_; }
    size_t enabledCount() const;

    static bool saveAtomically(const std::string& path, const std::string& content);

private:
    std::vector<std::string> rawLines_;
    std::vector<int> lineToEntry_; // -1 if rawLines_[i] is a non-mod comment/blank line.
    std::vector<SfallModEntry> entries_;
    bool useCrlf_ = false;
};

bool sfallParseModOrderLine(const std::string& rawLine, std::string* outEntry);
bool sfallIsIncompatibleX86Mod(const std::string& modPath);
SfallModPolicyKind sfallClassifyModPolicy(const std::string& modPath);

std::vector<std::string> sfallListDiskMods(const char* modsPath = "mods");
void sfallLoadMods();
bool sfallSaveGameData(File* stream);
bool sfallLoadGameData(File* stream);

} // namespace fallout

#endif /* SFALL_EXT_H */
