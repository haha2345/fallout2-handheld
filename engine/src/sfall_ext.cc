#include "sfall_ext.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#ifndef SFALL_MOD_POLICY_ONLY
#include "db.h"
#include "debug.h"
#include "file_find.h"
#include "item.h"
#include "platform_compat.h"
#include "scripts.h"
#include "sfall_arrays.h"
#include "sfall_global_vars.h"
#endif

namespace fallout {

namespace {

    bool asciiEqualsIgnoreCase(const std::string& a, const char* b)
    {
        if (b == nullptr) {
            return false;
        }
        size_t idx = 0;
        while (idx < a.size() && b[idx] != '\0') {
            if (std::tolower(static_cast<unsigned char>(a[idx])) != std::tolower(static_cast<unsigned char>(b[idx]))) {
                return false;
            }
            ++idx;
        }
        return idx == a.size() && b[idx] == '\0';
    }

    std::string extractBaseName(const std::string& modPath)
    {
        size_t slash = modPath.find_last_of("/\\");
        return (slash == std::string::npos) ? modPath : modPath.substr(slash + 1);
    }

    bool asciiEqualsIgnoreCaseStr(const std::string& a, const std::string& b)
    {
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); i++) {
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
                return false;
            }
        }
        return true;
    }

    bool endsWithDatIgnoreCase(const std::string& token)
    {
        if (token.size() < 5) {
            return false;
        }
        size_t n = token.size();
        return token[n - 4] == '.'
            && std::tolower(static_cast<unsigned char>(token[n - 3])) == 'd'
            && std::tolower(static_cast<unsigned char>(token[n - 2])) == 'a'
            && std::tolower(static_cast<unsigned char>(token[n - 1])) == 't';
    }

    std::string trimLeft(const std::string& s)
    {
        size_t pos = 0;
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) {
            pos++;
        }
        return s.substr(pos);
    }

    std::string trimRight(const std::string& s)
    {
        size_t end = s.size();
        while (end > 0 && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
            end--;
        }
        return s.substr(0, end);
    }

} // namespace

bool sfallParseModOrderLine(const std::string& rawLine, std::string* outEntry)
{
    if (outEntry == nullptr) {
        return false;
    }

    std::string modPath = rawLine;
    size_t commentPos = modPath.find_first_of(";#");
    if (commentPos != std::string::npos) {
        modPath.erase(commentPos);
    }

    modPath = trimRight(trimLeft(modPath));
    if (modPath.empty()) {
        outEntry->clear();
        return false;
    }

    *outEntry = std::move(modPath);
    return true;
}

bool sfallIsIncompatibleX86Mod(const std::string& modPath)
{
    std::string baseName = extractBaseName(modPath);
    return asciiEqualsIgnoreCase(baseName, "InventoryFilter.dat")
        || asciiEqualsIgnoreCase(baseName, "F2MechanicsMiniRework.dat");
}

SfallModPolicyKind sfallClassifyModPolicy(const std::string& modPath)
{
    if (sfallIsIncompatibleX86Mod(modPath)) {
        return SfallModPolicyKind::BlockedX86;
    }
    std::string baseName = extractBaseName(modPath);
    if (asciiEqualsIgnoreCase(baseName, "zz_hf162d_handheld_fix.dat")
        || asciiEqualsIgnoreCase(baseName, "rpu.dat")
        || asciiEqualsIgnoreCase(baseName, "rpu_chinese_simplified.dat")) {
        return SfallModPolicyKind::CoreRequired;
    }
    if (asciiEqualsIgnoreCase(baseName, "A_car.dat")
        || asciiEqualsIgnoreCase(baseName, "B_car.dat")
        || asciiEqualsIgnoreCase(baseName, "C_car.dat")
        || asciiEqualsIgnoreCase(baseName, "D_car.dat")) {
        return SfallModPolicyKind::ExclusiveCarSkin;
    }
    return SfallModPolicyKind::UserOptional;
}

void SfallModOrderDoc::clear()
{
    rawLines_.clear();
    lineToEntry_.clear();
    entries_.clear();
    useCrlf_ = false;
}

void SfallModOrderDoc::parse(const std::string& content, const std::vector<std::string>& diskMods)
{
    clear();
    useCrlf_ = content.find("\r\n") != std::string::npos;

    auto findExistingBase = [&](const std::string& candidate) -> int {
        std::string candBase = extractBaseName(candidate);
        for (size_t i = 0; i < entries_.size(); i++) {
            if (asciiEqualsIgnoreCaseStr(extractBaseName(entries_[i].modPath), candBase)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    size_t pos = 0;
    while (pos <= content.size()) {
        size_t nl = content.find('\n', pos);
        std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        bool isLastTrailingEmpty = (nl == std::string::npos && pos == content.size());
        if (isLastTrailingEmpty) {
            break;
        }

        int lineIdx = static_cast<int>(rawLines_.size());
        rawLines_.push_back(line);
        lineToEntry_.push_back(-1);

        std::string trimmed = trimLeft(line);
        bool looksCommented = false;
        std::string body = trimmed;
        if (!trimmed.empty() && trimmed[0] == ';') {
            looksCommented = true;
            body = trimLeft(trimmed.substr(1));
        } else if (!trimmed.empty() && trimmed[0] == '#') {
            // '#' lines are always section/prose comments.
            body.clear();
        }

        if (!body.empty()) {
            size_t commentPos = body.find_first_of("#;");
            std::string pathPart = (commentPos == std::string::npos) ? body : body.substr(0, commentPos);
            std::string inlineComment = (commentPos == std::string::npos) ? std::string() : body.substr(commentPos);
            std::string modToken = trimRight(pathPart);
            std::string spacing;
            if (!inlineComment.empty() && pathPart.size() > modToken.size()) {
                spacing = pathPart.substr(modToken.size());
            }

            if (!modToken.empty() && endsWithDatIgnoreCase(modToken)) {
                // Only treat a commented line as a disabled mod if token looks like a clean .dat filename/path.
                bool validDisabledToken = !looksCommented
                    || (modToken.find(' ') == std::string::npos && modToken.find('\t') == std::string::npos);
                if (validDisabledToken && findExistingBase(modToken) < 0) {
                    SfallModEntry entry;
                    entry.modPath = modToken;
                    entry.inlineSpacing = spacing;
                    entry.inlineComment = inlineComment;
                    entry.policy = sfallClassifyModPolicy(modToken);
                    entry.enabled = !looksCommented;
                    entry.rawLineIndex = lineIdx;

                    // Enforce safety invariants on parse.
                    if (entry.policy == SfallModPolicyKind::BlockedX86) {
                        entry.enabled = false;
                    } else if (entry.policy == SfallModPolicyKind::CoreRequired) {
                        entry.enabled = true;
                    }

                    lineToEntry_[static_cast<size_t>(lineIdx)] = static_cast<int>(entries_.size());
                    entries_.push_back(std::move(entry));
                }
            }
        }

        if (nl == std::string::npos) {
            break;
        }
        pos = nl + 1;
    }

    // Append any .dat mods discovered on disk that were not listed in mods_order.txt.
    std::vector<std::string> sortedDisk = diskMods;
    std::sort(sortedDisk.begin(), sortedDisk.end());
    for (const std::string& diskMod : sortedDisk) {
        if (!endsWithDatIgnoreCase(diskMod) || findExistingBase(diskMod) >= 0) {
            continue;
        }
        int lineIdx = static_cast<int>(rawLines_.size());
        SfallModEntry entry;
        entry.modPath = diskMod;
        entry.policy = sfallClassifyModPolicy(diskMod);
        entry.enabled = (entry.policy == SfallModPolicyKind::CoreRequired);
        entry.rawLineIndex = lineIdx;
        rawLines_.push_back(entry.enabled ? entry.modPath : (";" + entry.modPath));
        lineToEntry_.push_back(static_cast<int>(entries_.size()));
        entries_.push_back(std::move(entry));
    }

    // Enforce ExclusiveCarSkin invariant: at most 1 enabled (keep last / highest VFS priority).
    int lastEnabledCar = -1;
    for (size_t i = 0; i < entries_.size(); i++) {
        if (entries_[i].policy == SfallModPolicyKind::ExclusiveCarSkin && entries_[i].enabled) {
            if (lastEnabledCar >= 0) {
                entries_[static_cast<size_t>(lastEnabledCar)].enabled = false;
            }
            lastEnabledCar = static_cast<int>(i);
        }
    }
}

bool SfallModOrderDoc::toggleMod(size_t index, const char** outRejectReason)
{
    if (outRejectReason != nullptr) {
        *outRejectReason = nullptr;
    }
    if (index >= entries_.size()) {
        return false;
    }

    SfallModEntry& entry = entries_[index];
    if (entry.policy == SfallModPolicyKind::BlockedX86) {
        entry.enabled = false;
        if (outRejectReason != nullptr) {
            *outRejectReason = "x86";
        }
        return false;
    }
    if (entry.policy == SfallModPolicyKind::CoreRequired) {
        entry.enabled = true;
        if (outRejectReason != nullptr) {
            *outRejectReason = "core";
        }
        return false;
    }
    if (entry.policy == SfallModPolicyKind::ExclusiveCarSkin) {
        bool turnOn = !entry.enabled;
        if (turnOn) {
            for (size_t i = 0; i < entries_.size(); i++) {
                if (i != index && entries_[i].policy == SfallModPolicyKind::ExclusiveCarSkin) {
                    entries_[i].enabled = false;
                }
            }
        }
        entry.enabled = turnOn;
        return true;
    }

    entry.enabled = !entry.enabled;
    return true;
}

size_t SfallModOrderDoc::enabledCount() const
{
    size_t count = 0;
    for (const SfallModEntry& e : entries_) {
        if (e.enabled) {
            count++;
        }
    }
    return count;
}

std::string SfallModOrderDoc::serialize() const
{
    const char* nl = useCrlf_ ? "\r\n" : "\n";
    std::string out;
    out.reserve(rawLines_.size() * 24 + 32);

    for (size_t i = 0; i < rawLines_.size(); i++) {
        int entryIdx = lineToEntry_[i];
        if (entryIdx < 0 || static_cast<size_t>(entryIdx) >= entries_.size()) {
            out += rawLines_[i];
        } else {
            const SfallModEntry& e = entries_[static_cast<size_t>(entryIdx)];
            if (!e.enabled) {
                out.push_back(';');
            }
            out += e.modPath;
            if (!e.inlineComment.empty()) {
                out += e.inlineSpacing.empty() ? " " : e.inlineSpacing;
                out += e.inlineComment;
            }
        }
        out += nl;
    }
    return out;
}

bool SfallModOrderDoc::saveAtomically(const std::string& path, const std::string& content)
{
    if (path.empty()) {
        return false;
    }
    std::string tmpPath = path + ".tmp";
    FILE* f = std::fopen(tmpPath.c_str(), "wb");
    if (f == nullptr) {
        return false;
    }
    bool ok = true;
    if (!content.empty() && std::fwrite(content.data(), 1, content.size(), f) != content.size()) {
        ok = false;
    }
    if (std::fflush(f) != 0) {
        ok = false;
    }
    if (std::fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        std::remove(tmpPath.c_str());
        return false;
    }
#ifdef _WIN32
    std::remove(path.c_str());
#endif
    if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return true;
}

#ifndef SFALL_MOD_POLICY_ONLY

std::vector<std::string> sfallListDiskMods(const char* modsPath)
{
    std::vector<std::string> mods;
    if (modsPath == nullptr || modsPath[0] == '\0') {
        return mods;
    }
    char pattern[COMPAT_MAX_PATH];
    compat_makepath(pattern, nullptr, modsPath, "*.dat", nullptr);
    compat_windows_path_to_native(pattern);
    DirectoryFileFindData findData;
    if (fileFindFirst(pattern, &findData)) {
        do {
            std::string name = fileFindGetName(&findData);
            // A longer extension the pattern lets through (Windows
            // matches "*.dat" with short names of "*.data").
            size_t dot = name.find_last_of('.');
            if (dot != std::string::npos && name.length() - dot <= 4) {
                mods.push_back(std::move(name));
            }
        } while (fileFindNext(&findData));
        findFindClose(&findData);
    }
    std::sort(mods.begin(), mods.end());
    return mods;
}

/**
 * Load mods from the mod directory
 */
void sfallLoadMods()
{
    // SFALL: additional mods from the mods directory / mods_order.txt
    const char* modsPath = "mods";
    const char* loadOrderFilename = "mods_order.txt";

    char loadOrderFilepath[COMPAT_MAX_PATH];
    compat_makepath(loadOrderFilepath, nullptr, modsPath, loadOrderFilename, nullptr);

    // If the mods folder does not exist, create it.
    compat_mkdir(modsPath);

    // If load order file does not exist, initialize it automatically with mods already in the mods folder.
    if (compat_access(loadOrderFilepath, 0) != 0) {
        debugPrint("Generating Mods Order file based on the contents of Mods folder: %s\n", loadOrderFilepath);

        File* stream = fileOpen(loadOrderFilepath, "wt");
        if (stream != nullptr) {
            std::vector<std::string> mods = sfallListDiskMods(modsPath);
            for (const std::string& mod : mods) {
                if (sfallIsIncompatibleX86Mod(mod)) {
                    debugPrint("Commenting out x86-incompatible mod in generated %s: %s\n", loadOrderFilepath, mod.c_str());
                    fileWriteString("; ", stream);
                }
                fileWriteString(mod.c_str(), stream);
                fileWriteString("\n", stream);
            }
            fileClose(stream);
        }
    }

    // Add mods from load order file.
    File* stream = fileOpen(loadOrderFilepath, "r");
    if (stream != nullptr) {
        int numMods = 0;
        char mod[COMPAT_MAX_PATH];
        while (fileReadString(mod, COMPAT_MAX_PATH, stream)) {
            std::string modPath;
            if (!sfallParseModOrderLine(mod, &modPath))
                continue; // skip empty or comment-only lines

            if (sfallIsIncompatibleX86Mod(modPath)) {
                debugPrint("Skipping x86-incompatible mod %s (hardcodes fallout2.exe addresses)\n", modPath.c_str());
                continue;
            }

            char normalizedModPath[COMPAT_MAX_PATH];
            compat_makepath(normalizedModPath, nullptr, modsPath, modPath.c_str(), nullptr);

            if (compat_access(normalizedModPath, 0) == 0) {
                debugPrint("Loading mod %s\n", normalizedModPath);
                if (dbOpen(normalizedModPath, nullptr) != -1) {
                    numMods++;
                } else {
                    debugPrint("Error opening mod %s\n", normalizedModPath);
                }
            } else {
                debugPrint("Skipping invalid mod entry %s in %s\n", normalizedModPath, loadOrderFilepath);
            }
        }
        fileClose(stream);
        debugPrint("Loaded %d mods from %s\n", numMods, loadOrderFilepath);
    } else {
        debugPrint("Error opening %s for read\n", loadOrderFilepath);
    }
}

// SFALL: sfall writes the drug pids with raw 4-byte writes, so they are
// little-endian (unlike `fileWriteInt32`).
static bool sfallWriteInt32LE(File* stream, int32_t value)
{
    uint32_t bits = static_cast<uint32_t>(value);
    unsigned char bytes[4] = {
        static_cast<unsigned char>(bits & 0xFF),
        static_cast<unsigned char>((bits >> 8) & 0xFF),
        static_cast<unsigned char>((bits >> 16) & 0xFF),
        static_cast<unsigned char>((bits >> 24) & 0xFF),
    };
    return fileWrite(bytes, sizeof(bytes), 1, stream) == 1;
}

static bool sfallReadInt32LE(File* stream, int32_t* valuePtr)
{
    unsigned char bytes[4];
    if (fileRead(bytes, sizeof(bytes), 1, stream) != 1) {
        return false;
    }

    *valuePtr = static_cast<int32_t>(static_cast<uint32_t>(bytes[0])
        | (static_cast<uint32_t>(bytes[1]) << 8)
        | (static_cast<uint32_t>(bytes[2]) << 16)
        | (static_cast<uint32_t>(bytes[3]) << 24));
    return true;
}

// Binary layout of sfallgv.sav (must match sfall's SaveGame2 / LoadGame_Before order):
//   global vars | nextObjectId(4) | addedYears(4) | fakeTraitsCount(4) |
//   fakePerksCount(4) | fakeSelectablePerksCount(4) | arrays | drugPidsCount(4)
//
// Sections that CE doesn't implement are written/read as zero.

bool sfallSaveGameData(File* stream)
{
    if (!sfall_gl_vars_save(stream)) {
        debugPrint("LOADSAVE (SFALL): ** Error saving global vars **\n");
        return false;
    }

    if (fileWriteInt32(stream, scriptsGetUniqueObjectIdCounter()) == -1) {
        debugPrint("LOADSAVE (SFALL): ** Error saving next object id **\n");
        return false;
    }

    // Write zeros for CE-unimplemented fields: addedYears, fakeTraitsCount,
    // fakePerksCount, fakeSelectablePerksCount
    int32_t zero = 0;
    for (int32_t i = 0; i < 4; i++) {
        if (fileWrite(&zero, sizeof(zero), 1, stream) != 1) {
            debugPrint("LOADSAVE (SFALL): ** Error saving stub fields **\n");
            return false;
        }
    }

    if (!sfallArraysSave(stream)) {
        debugPrint("LOADSAVE (SFALL): ** Error saving arrays **\n");
        return false;
    }

    // SFALL: The drug pids of the drug effect events (see
    // `drugEffectEventsRestorePids`).
    std::vector<int> drugPids = drugEffectEventsGetPids();
    if (!sfallWriteInt32LE(stream, static_cast<int32_t>(drugPids.size()))) {
        debugPrint("LOADSAVE (SFALL): ** Error saving drug pids **\n");
        return false;
    }

    for (int drugPid : drugPids) {
        if (!sfallWriteInt32LE(stream, drugPid)) {
            debugPrint("LOADSAVE (SFALL): ** Error saving drug pids **\n");
            return false;
        }
    }

    return true;
}

bool sfallLoadGameData(File* stream)
{
    if (!sfall_gl_vars_load(stream)) {
        debugPrint("LOADSAVE (SFALL): ** Error loading global vars **\n");
        return false;
    }

    int32_t nextObjectId;
    if (fileReadInt32(stream, &nextObjectId) == -1) {
        scriptsRestoreUniqueObjectIdCounter(OBJECT_ID_UNIQUE_START);
        return true; // old save, stop gracefully
    }

    // Skip sections CE doesn't implement: addedYears, fakeTraitsCount,
    // fakePerksCount, fakeSelectablePerksCount
    int32_t ignored;
    for (int32_t i = 0; i < 4; i++) {
        if (fileRead(&ignored, sizeof(ignored), 1, stream) != 1) {
            scriptsRestoreUniqueObjectIdCounter(nextObjectId);
            return true; // old save, stop gracefully
        }
    }

    if (!sfallArraysLoad(stream)) {
        // Corrupted save.
        debugPrint("LOADSAVE (SFALL): ** Error loading arrays **\n");
        return false;
    }

    scriptsRestoreUniqueObjectIdCounter(nextObjectId);

    // SFALL: The drug pids of the drug effect events (see
    // `drugEffectEventsRestorePids`). Older saves don't have them. A list
    // cut short is dropped as a whole: the pids are matched to the events by
    // their order.
    int32_t drugPidsCount;
    if (sfallReadInt32LE(stream, &drugPidsCount) && drugPidsCount > 0) {
        std::vector<int> drugPids;
        for (int32_t i = 0; i < drugPidsCount; i++) {
            int32_t drugPid;
            if (!sfallReadInt32LE(stream, &drugPid)) {
                debugPrint("LOADSAVE (SFALL): ** Drug pids cut short (%d of %d), ignored **\n", i, drugPidsCount);
                drugPids.clear();
                break;
            }
            drugPids.push_back(drugPid);
        }
        drugEffectEventsSetLoadedPids(drugPids);
    }

    return true;
}

#endif /* !SFALL_MOD_POLICY_ONLY */

} // namespace fallout
