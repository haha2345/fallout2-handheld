#include "error_report.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <mutex>
#include <string>
#include <vector>

#include <SDL.h>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unwind.h>
#if defined(__ANDROID__) || defined(__linux__)
#include <elf.h>
#include <link.h>
#endif
#endif

#ifdef __ANDROID__
#include <jni.h>

#include "platform/android/paths.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#include "app_version.h"
#include "crash_archive_policy.h"
#include "debug.h"
#include "dev_autotest.h"
#include "loadsave.h"
#include "map.h"
#include "mui.h"
#include "mui_draw.h"
#include "mui_screens.h"
#include "platform_compat.h"
#include "settings.h"
#include "worldmap.h"
#include "xfile.h"

namespace fallout {

namespace {

    // The run going on (its last events, for the next start when it ends
    // unexpectedly), and a problem the app's import screen left for the game
    // (one "reason detail" line): in the app's own folder on Android (any of
    // its games may start next, `appFile`), else in the game's folder.
    constexpr const char* kRunningFile = "running.txt";
    constexpr const char* kTestRunningFile = "running-test.txt";
    // What the system tells of the crash in a test.
    constexpr const char* kTestStackFile = "exit-stack-test.txt";
    constexpr const char* kProblemFile = "problem.txt";
    constexpr const char* kSessionLatestFile = "session_latest.log";
    constexpr const char* kSessionPrevFile = "session_prev.log";
    constexpr const char* kCrashLatestFile = "crash_latest.log";
    constexpr const char* kNativeCrashPendingFile = "native_crash_last.log";
    constexpr const char* kJavaCrashPendingFile = "java_crash_pending.txt";
    constexpr Uint32 kRunningWriteMs = 5000;
    constexpr Uint32 kSessionLogFlushIntervalMs = 5000;
    constexpr size_t kSessionLogFlushBatch = 16;
    constexpr size_t kMaxSessionLogBytes = 2 * 1024 * 1024;
    constexpr int kMaxCrashArchives = 10;

    std::string appFile(const char* name)
    {
#ifdef __ANDROID__
        return androidAppFile(name);
#else
        return name;
#endif
    }

    bool usesLogs()
    {
#ifdef __ANDROID__
        return !devAutotestIsEnabled();
#else
        return false;
#endif
    }

    std::string privateLogsDir()
    {
#ifdef __ANDROID__
        return androidLogsFolder();
#else
        return std::string();
#endif
    }

    std::string publicLogsDir()
    {
#ifdef __ANDROID__
        return androidPublicLogsFolder();
#else
        return std::string();
#endif
    }

    std::string joinPath(const std::string& dir, const char* name)
    {
        if (dir.empty() || name == nullptr || name[0] == '\0') {
            return std::string();
        }
        return dir + "/" + name;
    }

    std::string formatTimestamp(bool forFileName)
    {
        time_t now = time(nullptr);
        struct tm tmNow;
#ifdef _WIN32
        localtime_s(&tmNow, &now);
#else
        localtime_r(&now, &tmNow);
#endif
        char buf[32];
        strftime(buf, sizeof(buf), forFileName ? "%Y%m%d-%H%M%S" : "%Y-%m-%d %H:%M:%S", &tmNow);
        return buf;
    }

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    void ensureDirExists(const std::string& dir)
    {
        if (dir.empty()) {
            return;
        }
        mkdir(dir.c_str(), 0755);
    }

    size_t fileSizeBytes(const std::string& path)
    {
        struct stat st;
        if (stat(path.c_str(), &st) != 0) {
            return 0;
        }
        return st.st_size > 0 ? static_cast<size_t>(st.st_size) : 0;
    }

    void pruneCrashArchivesInDir(const std::string& dir)
    {
        if (dir.empty()) {
            return;
        }
        DIR* dp = opendir(dir.c_str());
        if (dp == nullptr) {
            return;
        }
        std::vector<CrashArchiveCandidate> candidates;
        struct dirent* entry;
        while ((entry = readdir(dp)) != nullptr) {
            std::string name(entry->d_name);
            if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".log") != 0) {
                continue;
            }
            std::string fullPath = dir + "/" + name;
            struct stat st {};
            int64_t mtimeSec = 0;
            int64_t mtimeNsec = 0;
            if (stat(fullPath.c_str(), &st) == 0) {
#ifdef __APPLE__
                mtimeSec = static_cast<int64_t>(st.st_mtimespec.tv_sec);
                mtimeNsec = static_cast<int64_t>(st.st_mtimespec.tv_nsec);
#else
                mtimeSec = static_cast<int64_t>(st.st_mtim.tv_sec);
                mtimeNsec = static_cast<int64_t>(st.st_mtim.tv_nsec);
#endif
            }
            candidates.push_back({ std::move(name), mtimeSec, mtimeNsec });
        }
        closedir(dp);

        for (const std::string& victim : selectCrashArchivesToPrune(candidates, kMaxCrashArchives)) {
            remove((dir + "/" + victim).c_str());
        }
    }
#endif

    constexpr size_t kEventsKept = 20;
    constexpr size_t kEventsShown = 8;
    constexpr size_t kScriptErrorsKept = 20;
    constexpr size_t kScriptErrorsShown = 5;
    constexpr size_t kLineLength = 120;
    // Includes Signal, optional Lib base / Build-id, and up to ~9 stack frames.
    constexpr size_t kStackLinesShown = 12;

    // ce.msg.
    constexpr int kTextTitle = 470;
    constexpr int kTextNotYours = 471;
    constexpr int kTextSavesSafe = 472;
    constexpr int kTextEmail = 1488;
    constexpr int kTextShare = 1487;
    constexpr int kTextOfflineLogNote = 1489;
    constexpr int kTextNeedsAccount = 474;
    constexpr int kTextCopy = 476;
    constexpr int kTextCopied = 477;
    constexpr int kTextExportSaves = 342;
    constexpr int kTextReportTitle = 442;
    constexpr int kTextManual = 478;
    constexpr int kTextCrashTitle = 479;
    constexpr int kTextCrash = 480;
    constexpr int kTextCrashNow = 481;
    constexpr int kTextSystemClosed = 482;
    constexpr int kTextLowMemory = 483;
    constexpr int kTextBrowserMemory = 484;
    constexpr int kTextSave = 485;
    constexpr int kTextMap = 486;
    constexpr int kTextUpdate = 487;
    constexpr int kTextReplace = 488;
    constexpr int kTextHangTitle = 489;
    constexpr int kTextHang = 490;
    constexpr int kTextWait = 491;
    constexpr int kTextClose = 492;
    constexpr int kTextSaveMap = 493;
    constexpr int kTextRetry = 494;

    struct Reason {
        ErrorReason reason;
        // In the report's code line.
        const char* code;
        // What failed, in the window ("%s" of its operation's text).
        int textId;
        const char* fallback;
    };

    const Reason kReasons[] = {
        { ErrorReason::None, "none", 0, "" },
        { ErrorReason::SaveFile, "save-file", 500, "its file can't be opened" },
        { ErrorReason::SaveHeader, "save-header", 501, "its header can't be read" },
        { ErrorReason::SavePart, "save-part", 502, "its data can't be read" },
        { ErrorReason::SaveSfall, "save-sfall", 503, "its sfall data can't be read" },
        { ErrorReason::MapFile, "map-file", 504, "its file wasn't found" },
        { ErrorReason::MapHeader, "map-header", 505, "its file is damaged" },
        { ErrorReason::MapVersion, "map-version", 506, "its file is of another version" },
        { ErrorReason::MapVariables, "map-variables", 507, "its variables can't be read" },
        { ErrorReason::MapScripts, "map-scripts", 508, "its scripts can't be read" },
        { ErrorReason::MapObjects, "map-objects", 509, "its objects can't be read" },
        { ErrorReason::MapElevation, "map-elevation", 510, "the entrance's level doesn't exist" },
        { ErrorReason::MapEntrance, "map-entrance", 511, "the entrance has no tile" },
        { ErrorReason::MapScript, "map-script", 512, "its script didn't start" },
        { ErrorReason::MapEncounter, "map-encounter", 513, "the random encounter wasn't set up" },
        { ErrorReason::UpdateCheck, "update-check", 514, "its file failed the checks" },
        { ErrorReason::UpdateInstall, "update-install", 515, "the system didn't install it" },
        { ErrorReason::ReplaceGame, "replace-game", 0, "" },
        { ErrorReason::Crash, "crash", 0, "" },
        { ErrorReason::LowMemory, "low-memory", 0, "" },
        { ErrorReason::Manual, "manual", 0, "" },
    };

    // `mapLoadByName`'s stages as it names them.
    const struct {
        const char* error;
        ErrorReason reason;
    } kMapStages[] = {
        { "Invalid file handle", ErrorReason::MapFile },
        { "Error reading header", ErrorReason::MapHeader },
        { "Invalid map version", ErrorReason::MapVersion },
        { "Error allocating global vars", ErrorReason::MapVariables },
        { "Error loading global vars", ErrorReason::MapVariables },
        { "Error allocating local vars", ErrorReason::MapVariables },
        { "Error loading local vars", ErrorReason::MapVariables },
        { "Error reading scripts", ErrorReason::MapScripts },
        { "Error reading objects", ErrorReason::MapObjects },
        { "Error setting map elevation", ErrorReason::MapElevation },
        { "Error setting tile center", ErrorReason::MapEntrance },
        { "Error creating new map script", ErrorReason::MapScript },
        { "Error Setting up random encounter", ErrorReason::MapEncounter },
    };

    // A save's parts in `_master_load_list`'s order (loadsave.cc).
    const char* const kSaveParts[] = {
        "prepare",
        "dude-id",
        "global-vars",
        "maps",
        "global-vars-skip",
        "dude",
        "critters",
        "kills",
        "skills",
        "random",
        "perks",
        "combat",
        "ai",
        "stats",
        "items",
        "traits",
        "automap",
        "preferences",
        "character",
        "worldmap",
        "pipboy",
        "movies",
        "skill-usage",
        "party",
        "queue",
        "interface",
        "end",
    };

    struct Problem {
        ErrorReason reason = ErrorReason::None;
        // The game's file (a map, a save's slot folder).
        std::string file;
        // What the reason's code doesn't tell (a save's part, the system's
        // reason).
        std::string detail;
        // A map that didn't load inside a save's load.
        ErrorReason cause = ErrorReason::None;
        std::string causeFile;
        std::u32string causePlace;
        // The map's name as the game shows it.
        std::u32string place;
        // The last events and scripts' errors of a run that ended
        // unexpectedly (`kRunningFile`).
        std::vector<std::string> previous;
        // Where a native crash happened, as the system tells (`exitStack`).
        std::vector<std::string> stack;
    };

    struct ScriptError {
        std::string text;
        int count = 1;
    };

    Problem gPending;
    // The report of the window showing (automated tests).
    std::string gShownText;

    // Written by the game, read by the platform's watchdog (another thread
    // on Android): the events, the scripts' errors and the texts below.
    std::mutex gMutex;
    std::vector<std::string> gEvents;
    std::vector<ScriptError> gScriptErrors;
    int gScriptErrorsDropped = 0;
    bool gContextChanged = false;

    // What the platform shows when the game can't (a hang, the browser's
    // engine stopped): JSON, rebuilt when the context changes.
    std::string gPlatformTexts;
    bool gPlatformTextsDirty = true;
    Uint32 gPlatformTextsTime = 0;
    constexpr Uint32 kPlatformTextsMs = 1000;

    std::atomic<unsigned int> gFrames { 0 };
    std::atomic<int> gLoading { 0 };

    bool gStarted = false;
    bool gRunningMarked = false;
    Uint32 gLastRunningWrite = 0;

    std::mutex gLogFileMutex;
    std::vector<std::string> gPendingSessionLogLines;
    std::atomic<size_t> gPendingSessionLogCount { 0 };
    std::atomic<Uint32> gLastSessionLogFlushMs { 0 };
    char gSignalContextBuf[2][4096];
    std::atomic<int> gActiveContextIdx { 0 };
    char gCrashPrivatePendingPath[512] = { 0 };
    char gCrashPrivateLatestPath[512] = { 0 };
    char gCrashPrivateDir[512] = { 0 };
    char gCrashPublicLatestPath[512] = { 0 };
    char gCrashPublicDir[512] = { 0 };
    char gCrashBuildLine[256] = { 0 };
    std::atomic<int> gCrashHandling { 0 };
    char gCrashReportOut[8192] = { 0 };
    int gCrashPid = 0;
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    struct CrashLibExecRange {
        uintptr_t start = 0;
        uintptr_t end = 0;
    };
    constexpr size_t kMaxCrashLibExecRanges = 4;
    std::atomic<uintptr_t> gCrashLibBase { 0 };
    CrashLibExecRange gCrashLibExecRanges[kMaxCrashLibExecRanges];
    size_t gCrashLibExecRangeCount = 0;
    char gCrashLibName[128] = { 0 };
    char gCrashLibBuildId[129] = { 0 };
    constexpr size_t kCrashAltStackBytes = 64 * 1024;
    alignas(16) unsigned char gCrashAltStack[kCrashAltStackBytes];
    struct sigaction gOldSegv {};
    struct sigaction gOldAbrt {};
    struct sigaction gOldFpe {};
    struct sigaction gOldIll {};
    struct sigaction gOldBus {};
    bool gHasOldSegv = false;
    bool gHasOldAbrt = false;
    bool gHasOldFpe = false;
    bool gHasOldIll = false;
    bool gHasOldBus = false;
    std::terminate_handler gOldTerminate = nullptr;
#endif

    // ---- texts

    void appendUtf8(std::string& out, char32_t ch)
    {
        if (ch < 0x80) {
            out.push_back(static_cast<char>(ch));
        } else if (ch < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        } else if (ch < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
            out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (ch >> 18)));
            out.push_back(static_cast<char>(0x80 | ((ch >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        }
    }

    std::string utf8(const std::u32string& text)
    {
        std::string result;
        for (char32_t ch : text) {
            appendUtf8(result, ch);
        }
        return result;
    }

#ifdef __ANDROID__
    // GetStringUTFChars returns Modified UTF-8 (CESU-8), which splits 4-byte
    // supplementary characters into 6-byte surrogate pairs. Decode UTF-16
    // jchars directly into standard UTF-8 instead.
    std::string jstringToUtf8(JNIEnv* env, jstring value)
    {
        std::string result;
        if (env == nullptr || value == nullptr) {
            return result;
        }
        const jchar* chars = env->GetStringChars(value, nullptr);
        if (chars == nullptr) {
            return result;
        }
        jsize length = env->GetStringLength(value);
        result.reserve(static_cast<size_t>(length));
        for (jsize index = 0; index < length; index++) {
            uint32_t cp = chars[index];
            if (cp >= 0xD800u && cp <= 0xDBFFu
                && index + 1 < length
                && chars[index + 1] >= 0xDC00u && chars[index + 1] <= 0xDFFFu) {
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (chars[++index] - 0xDC00u);
            } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
                cp = 0xFFFDu;
            }
            appendUtf8(result, static_cast<char32_t>(cp));
        }
        env->ReleaseStringChars(value, chars);
        return result;
    }
#endif

    std::u32string text(int id, const char* fallback)
    {
        return muiDecodeGameText(muiText(id, fallback));
    }

    // [pattern]'s "%s" / "%d" by [args] in turn.
    std::u32string format(const std::u32string& pattern, const std::vector<std::u32string>& args)
    {
        std::u32string result;
        size_t next = 0;
        for (size_t index = 0; index < pattern.size(); index++) {
            if (pattern[index] == U'%' && index + 1 < pattern.size() && (pattern[index + 1] == U's' || pattern[index + 1] == U'd')) {
                if (next < args.size()) {
                    result += args[next++];
                }
                index++;
            } else {
                result.push_back(pattern[index]);
            }
        }
        return result;
    }

    const Reason& reasonInfo(ErrorReason reason)
    {
        for (const Reason& info : kReasons) {
            if (info.reason == reason) {
                return info;
            }
        }
        return kReasons[0];
    }

    bool isEnvironment(ErrorReason reason)
    {
        return reason == ErrorReason::LowMemory;
    }

    // A line of a report: printable, no hex numbers (code addresses, ids
    // the player can't tell; [withHex]: the lines of where a crash happened
    // are made of them), not too long.
    std::string cleanLine(const std::string& value, bool withHex = false)
    {
        std::string result;
        for (size_t index = 0; index < value.size() && result.size() < kLineLength; index++) {
            unsigned char ch = static_cast<unsigned char>(value[index]);
            if (!withHex && ch == '0' && index + 2 < value.size() && (value[index + 1] == 'x' || value[index + 1] == 'X') && isxdigit(static_cast<unsigned char>(value[index + 2]))) {
                index += 2;
                while (index + 1 < value.size() && isxdigit(static_cast<unsigned char>(value[index + 1]))) {
                    index++;
                }
                result += "…";
                continue;
            }
            if (ch < 0x20) {
                if (!result.empty() && result.back() != ' ') {
                    result.push_back(' ');
                }
                continue;
            }
            result.push_back(static_cast<char>(ch));
        }
        while (!result.empty() && result.back() == ' ') {
            result.pop_back();
        }
        // Not cut inside a character.
        if (result.size() >= kLineLength) {
            while (!result.empty() && (static_cast<unsigned char>(result.back()) & 0xC0) == 0x80) {
                result.pop_back();
            }
            if (!result.empty() && (static_cast<unsigned char>(result.back()) & 0x80) != 0) {
                result.pop_back();
            }
        }
        return result;
    }

    // "maps\NEWRGO.SAV" -> "NEWRGO.SAV".
    std::string baseName(const char* path)
    {
        if (path == nullptr) {
            return std::string();
        }
        const char* name = path;
        for (const char* at = path; *at != '\0'; at++) {
            if (*at == '\\' || *at == '/') {
                name = at + 1;
            }
        }
        return name;
    }

    // ---- what the game is

#ifdef __EMSCRIPTEN__
    // clang-format off
    // "Web, iOS 17.1, Safari" (ASCII) into [buffer]. (No backslashes: the
    // code is a C string.)
    EM_JS(void, webPlatformJs, (char* buffer, int capacity), {
        const agent = navigator.userAgent;
        let os = 'other';
        let match;
        if ((match = agent.match(/(?:iPhone|CPU) OS ([0-9]+)_([0-9]+)/))) os = 'iOS ' + match[1] + '.' + match[2];
        else if ((match = agent.match(/Android ([0-9]+(?:[.][0-9]+)?)/))) os = 'Android ' + match[1];
        else if (/Macintosh/.test(agent)) os = navigator.maxTouchPoints > 1 ? 'iPadOS' : 'macOS';
        else if (/Windows/.test(agent)) os = 'Windows';
        else if (/Linux/.test(agent)) os = 'Linux';
        const browser = /Edg[/]/.test(agent) ? 'Edge' : /(CriOS|Chrome)[/]/.test(agent) ? 'Chrome'
            : /(FxiOS|Firefox)[/]/.test(agent) ? 'Firefox' : /Safari[/]/.test(agent) ? 'Safari' : 'other';
        const value = 'Web, ' + os + ', ' + browser;
        for (let index = 0; index < value.length && index < capacity; index++) HEAPU8[buffer + index] = value.charCodeAt(index) & 0x7f;
    });

    // The page reads the watchdog's state and the texts from [state]
    // (`gWebState`) without calling the engine: it may be waiting or
    // stopped.
    // The last events of a run whose page ended, when there was one (app.js):
    // UTF-8 into [buffer]. Returns whether there was.
    EM_JS(int, webPreviousRunJs, (char* buffer, int capacity), {
        const text = Module['webPreviousRun'];
        if (text === undefined) return 0;
        const bytes = new TextEncoder().encode(text);
        const length = Math.min(bytes.length, capacity - 1);
        HEAPU8.set(bytes.subarray(0, length), buffer);
        HEAPU8[buffer + length] = 0;
        return 1;
    });
    EM_JS(void, webPublishErrorReportJs, (int* state), {
        const at = state >> 2;
        Module['webErrorReport'] = {
            state: () => ({frames: HEAP32[at], loading: HEAP32[at + 1] !== 0}),
            texts: () => UTF8ToString(HEAP32[at + 2]),
        };
    });
    // clang-format on
#endif

    std::string platformName()
    {
#if defined(__ANDROID__)
        std::string result = "Android";
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        if (env != nullptr) {
            jclass version = env->FindClass("android/os/Build$VERSION");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                version = nullptr;
            }
            if (version != nullptr) {
                jfieldID field = env->GetStaticFieldID(version, "RELEASE", "Ljava/lang/String;");
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    field = nullptr;
                }
                jstring release = field != nullptr ? static_cast<jstring>(env->GetStaticObjectField(version, field)) : nullptr;
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    release = nullptr;
                }
                if (release != nullptr) {
                    std::string releaseText = jstringToUtf8(env, release);
                    if (!releaseText.empty()) {
                        result += " ";
                        result += releaseText;
                    }
                    env->DeleteLocalRef(release);
                }
                env->DeleteLocalRef(version);
            }
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        return result;
#elif defined(__EMSCRIPTEN__)
        char value[64] = { 0 };
        webPlatformJs(value, sizeof(value) - 1);
        return value;
#elif defined(__APPLE__)
        char version[32] = { 0 };
        size_t size = sizeof(version);
        std::string result = SDL_GetPlatform();
        if (sysctlbyname("kern.osproductversion", version, &size, nullptr, 0) == 0) {
            result += " ";
            result += version;
        }
        return result;
#else
        return SDL_GetPlatform();
#endif
    }

    // The game's build: its mods (archives and folders in mods\, as the
    // engine opened them) and language.
    std::string gameBuild()
    {
        std::vector<std::string> mods;
        for (const XBase* base = xbaseGetFirst(); base != nullptr; base = base->next) {
            if (compat_strnicmp(base->path, "mods", 4) == 0 && (base->path[4] == '\\' || base->path[4] == '/')) {
                mods.push_back(baseName(base->path));
            }
        }
        std::string result = "Fallout 2, ";
        if (mods.empty()) {
            result += "no mods";
        } else {
            result += "mods: ";
            for (size_t index = 0; index < mods.size() && index < 8; index++) {
                result += (index > 0 ? ", " : "") + mods[index];
            }
            if (mods.size() > 8) {
                result += " +" + std::to_string(mods.size() - 8);
            }
        }
        return result + ", " + settings.system.language;
    }

    const std::string& buildLine()
    {
        static std::string line;
        if (line.empty()) {
            line = std::string("F2 Touch ") + appVersion() + " (" + appBuild() + ") · " + platformName() + " · " + gameBuild();
        }
        return line;
    }

    // The last events and the scripts' errors (under `gMutex`).
    std::vector<std::string> contextLines()
    {
        std::vector<std::string> lines;
        size_t shown = std::min(gScriptErrors.size(), kScriptErrorsShown);
        for (size_t index = gScriptErrors.size() - shown; index < gScriptErrors.size(); index++) {
            std::string line = "Script: " + gScriptErrors[index].text;
            if (gScriptErrors[index].count > 1) {
                line += " (x" + std::to_string(gScriptErrors[index].count) + ")";
            }
            lines.push_back(line);
        }
        size_t more = gScriptErrors.size() - shown + gScriptErrorsDropped;
        if (more > 0) {
            lines.push_back("Script: " + std::to_string(more) + " more");
        }
        if (!gEvents.empty()) {
            lines.push_back("Last events:");
            size_t first = gEvents.size() > kEventsShown ? gEvents.size() - kEventsShown : 0;
            for (size_t index = first; index < gEvents.size(); index++) {
                lines.push_back("- " + gEvents[index]);
            }
        }
        return lines;
    }

    // ---- the report

    std::u32string mapPlace(const char* fileName)
    {
        std::string name = baseName(fileName);
        size_t dot = name.rfind('.');
        if (dot != std::string::npos) {
            name.resize(dot);
        }
        std::string mutableName = name;
        int map = !mutableName.empty() ? static_cast<int>(wmMapMatchNameToIdx(mutableName.data())) : -1;
        std::u32string place = map >= 0 ? muiPlaceText(map, 0) : std::u32string();
        return place.empty() ? muiDecodeUtf8(name.c_str()) : place;
    }

    // The window's lines saying what happened (game errors), or the action
    // fixing it (environment).
    std::u32string whatHappened(const Problem& problem)
    {
        const Reason& info = reasonInfo(problem.reason);
        const Reason& cause = reasonInfo(problem.cause);
        switch (problem.reason) {
        case ErrorReason::SaveFile:
        case ErrorReason::SaveHeader:
        case ErrorReason::SavePart:
        case ErrorReason::SaveSfall: {
            std::u32string why = problem.cause != ErrorReason::None
                ? format(text(kTextSaveMap, "the map %s in it didn't load: %s"), { problem.causePlace, text(cause.textId, cause.fallback) })
                : text(info.textId, info.fallback);
            // Its slot is in the code line: the save list shows no numbers.
            return format(text(kTextSave, "The save didn't load: %s."), { why });
        }
        case ErrorReason::UpdateCheck:
        case ErrorReason::UpdateInstall:
            return format(text(kTextUpdate, "The update didn't install: %s."), { text(info.textId, info.fallback) });
        case ErrorReason::ReplaceGame:
            return text(kTextReplace, "Replacing the game didn't finish, the game stayed as it was.");
        case ErrorReason::Crash:
            return text(kTextCrash, "The game closed unexpectedly the last time.");
        case ErrorReason::LowMemory:
            return text(kTextLowMemory, "The system ran out of memory for the game. Close other apps before playing.");
        case ErrorReason::Manual:
            return text(kTextManual, "Tell us what went wrong: the text below goes along and helps us find the cause.");
        case ErrorReason::None:
            return std::u32string();
        default:
            // Maps.
            return format(text(kTextMap, "The map %s didn't load: %s."), { problem.place, text(info.textId, info.fallback) });
        }
    }

    // Loading never writes saves, nor do an update or replacing the game:
    // they are certainly as they were.
    bool savesSafe(ErrorReason reason)
    {
        return reason != ErrorReason::Crash && reason != ErrorReason::LowMemory && reason != ErrorReason::Manual && reason != ErrorReason::None;
    }

    // "Code: map-entrance · NEWRGO.SAV".
    std::string codeLine(const Problem& problem)
    {
        std::string line = std::string("Code: ") + reasonInfo(problem.reason).code;
        if (!problem.detail.empty() && problem.detail != reasonInfo(problem.reason).code) {
            line += " (" + problem.detail + ")";
        }
        if (!problem.file.empty()) {
            line += " · " + problem.file;
        }
        if (problem.cause != ErrorReason::None) {
            line += std::string("; ") + reasonInfo(problem.cause).code;
            if (!problem.causeFile.empty()) {
                line += " · " + problem.causeFile;
            }
        }
        return cleanLine(line);
    }

    struct Report {
        std::u32string title;
        // What happened, the saves, whose error it is.
        std::vector<std::u32string> lines;
        // What goes (UTF-8); empty for environment problems.
        std::string text;
        // The issue's title.
        std::string summary;
    };

    Report buildReport(const Problem& problem)
    {
        Report report;
        bool environment = isEnvironment(problem.reason);
        if (problem.reason == ErrorReason::Manual) {
            report.title = text(kTextReportTitle, "Report a problem");
        } else if (problem.reason == ErrorReason::Crash) {
            report.title = text(kTextCrashTitle, "The game closed unexpectedly");
        } else if (environment) {
            report.title = text(kTextSystemClosed, "The system closed the game");
        } else {
            report.title = text(kTextTitle, "An error in the game");
        }

        std::u32string happened = whatHappened(problem);
        report.lines.push_back(happened);
        if (environment) {
            return report;
        }
        if (problem.reason != ErrorReason::Manual) {
            std::u32string verdict = text(kTextNotYours, "It's the game's error, not yours: send us a report.");
            report.lines.push_back(savesSafe(problem.reason) ? text(kTextSavesSafe, "Your saves are not affected.") + U" " + verdict : verdict);
        }

        std::vector<std::string> lines;
        if (problem.reason != ErrorReason::Manual) {
            lines.push_back(cleanLine(utf8(happened)));
        }
        lines.push_back(codeLine(problem));
        lines.push_back(buildLine());
        lines.insert(lines.end(), problem.stack.begin(), problem.stack.end());
        if (!problem.previous.empty()) {
            lines.insert(lines.end(), problem.previous.begin(), problem.previous.end());
        } else {
            std::lock_guard<std::mutex> lock(gMutex);
            std::vector<std::string> context = contextLines();
            lines.insert(lines.end(), context.begin(), context.end());
        }
        for (const std::string& line : lines) {
            report.text += line + "\n";
        }
        report.summary = problem.reason == ErrorReason::Manual ? utf8(report.title) : cleanLine(utf8(happened));
        return report;
    }

    // ---- channels

    std::string urlEncode(const std::string& value)
    {
        static const char kHex[] = "0123456789ABCDEF";
        std::string result;
        for (unsigned char ch : value) {
            if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
                result.push_back(static_cast<char>(ch));
            } else {
                result.push_back('%');
                result.push_back(kHex[ch >> 4]);
                result.push_back(kHex[ch & 15]);
            }
        }
        return result;
    }

    // Google Forms and GitHub refuse links longer than about 8 KB (a letter
    // of another alphabet takes 6 characters in a link): what doesn't fit
    // goes from the oldest events, then from the end.
    constexpr size_t kUrlLimit = 8000;

    std::string fittedText(std::string text, size_t room)
    {
        while (urlEncode(text).size() > room) {
            // The oldest event's line, else the last line.
            size_t start = text.find("\n- ");
            if (start != std::string::npos) {
                start += 1;
            } else {
                start = text.rfind('\n', text.size() - 2);
                start = start != std::string::npos ? start + 1 : 0;
            }
            size_t end = text.find('\n', start);
            text.erase(start, end != std::string::npos ? end + 1 - start : std::string::npos);
        }
        return text;
    }

    std::string emailUrl(const Report& report)
    {
        std::string prefix = std::string(kPortEmailUrl) + "?subject=" + urlEncode(report.summary) + "&body=";
        return prefix + urlEncode(fittedText(report.text, kUrlLimit - prefix.size()));
    }

    std::string githubUrl(const Report& report)
    {
        std::string prefix = std::string(kPortIssuesUrl) + "/new?title=" + urlEncode(report.summary) + "&body=" + urlEncode("```\n");
        std::string suffix = urlEncode("```\n");
        return prefix + urlEncode(fittedText(report.text, kUrlLimit - prefix.size() - suffix.size())) + suffix;
    }

    void openUrl(const std::string& url)
    {
        if (devAutotestIsEnabled()) {
            devAutotestNote("report: open %s\n", url.c_str());
            return;
        }
        SDL_OpenURL(url.c_str());
    }

#ifdef __EMSCRIPTEN__
    // clang-format off
    EM_JS(void, webCopyTextJs, (const char* text), {
        navigator.clipboard?.writeText(UTF8ToString(text)).catch(error => console.warn('Copy failed', error));
    });
    // clang-format on
#endif

    void copyText(const std::string& text)
    {
        if (devAutotestIsEnabled()) {
            devAutotestNote("report: copy %zu bytes\n", text.size());
            return;
        }
#ifdef __EMSCRIPTEN__
        webCopyTextJs(text.c_str());
#else
        SDL_SetClipboardText(text.c_str());
#endif
    }

    // ---- the window

    class ReportScreen : public MuiScreen {
    public:
        explicit ReportScreen(const Problem& problem)
            : problem(problem)
            , report(buildReport(problem))
        {
        }

        void build(MuiContext& ui) override;
        void back() override { finished = true; }

        bool exportSaves = false;

    private:
        Problem problem;
        Report report;
        Uint32 copiedTime = 0;
        float wrapWidth = -1.0f;
        std::vector<std::u32string> wrapped;
        std::vector<std::u32string> bodyLines;
    };

    void ReportScreen::build(MuiContext& ui)
    {
        const MuiTheme& theme = muiTheme();
        bool environment = report.text.empty();
        ui.dim();
        MuiScreenFrame frame = muiScreenFrameLayout(ui);
        const MuiRect& safe = frame.content;
        float width = std::min(safe.w, ui.dp(560.0f));
        float height = std::min(safe.h, ui.dp(environment ? 200.0f : 380.0f));
        MuiRect card = { safe.centerX() - width / 2.0f, safe.centerY() - height / 2.0f, width, height };
        MuiRect rail = frame.windowed ? muiTabsBeside(ui, card) : frame.tabs;
        if (muiGameScreenTabs(ui, rail, "report", MuiGameScreenTab::None, false) == MuiGameScreenTab::Back || ui.tappedOutside(card)) {
            back();
        }
        ui.panel(card);
        MuiRect inner = card.inset(ui.dp(16.0f));

        MuiRect heading = { inner.x, inner.y, inner.w, ui.dp(30.0f) };
        muiDrawTextAligned(report.title, heading, muiFitTextSize(report.title, heading.w, ui.dp(18.0f), ui.dp(12.0f)), theme.accent, MuiAlign::Start, MuiAlign::Center);
        ui.mark("report.title", heading);

        float size = ui.dp(13.0f);
        float line = muiLineHeight(size);
        if (wrapWidth != inner.w) {
            wrapWidth = inner.w;
            wrapped.clear();
            for (const std::u32string& value : report.lines) {
                auto lines = muiWrapText(value, inner.w, size);
                wrapped.insert(wrapped.end(), lines.begin(), lines.end());
            }
            bodyLines = muiWrapText(muiDecodeUtf8(report.text.c_str()), inner.w - ui.dp(16.0f), ui.dp(11.0f));
        }
        float y = heading.bottom() + ui.dp(4.0f);
        for (const std::u32string& value : wrapped) {
            muiDrawTextAligned(value, { inner.x, y, inner.w, line }, size, theme.text, MuiAlign::Start, MuiAlign::Center);
            y += line;
        }
        ui.mark("report.message", { inner.x, heading.bottom(), inner.w, y - heading.bottom() });
        if (environment) {
            return;
        }

        // The channels, equal, each with what it needs; then the text's
        // copy and the saves' export.
        float buttonHeight = ui.dp(40.0f);
        float captionHeight = muiLineHeight(ui.dp(10.0f));
        float gap = ui.dp(8.0f);
        MuiRect bottomRow = { inner.x, inner.bottom() - buttonHeight, inner.w, buttonHeight };
        MuiRect channelRow = { inner.x, bottomRow.y - gap - captionHeight - buttonHeight, inner.w, buttonHeight };

        struct Channel {
            const char* id;
            std::u32string label;
            std::u32string caption;
        };
        std::vector<Channel> channels;
        channels.push_back({ "report.email", text(kTextEmail, "Email"), muiDecodeUtf8(kPortContactEmail) });
        channels.push_back({ "report.github", U"GitHub", text(kTextNeedsAccount, "needs an account") });
        channels.push_back({ "report.share", text(kTextShare, "Share"), text(kTextOfflineLogNote, "offline logs") });
        float cellWidth = (channelRow.w - gap * (channels.size() - 1)) / channels.size();
        for (size_t index = 0; index < channels.size(); index++) {
            MuiRect button = { channelRow.x + index * (cellWidth + gap), channelRow.y, cellWidth, buttonHeight };
            muiDrawTextAligned(channels[index].caption, { button.x, button.bottom(), button.w, captionHeight }, ui.dp(10.0f), theme.textDim, MuiAlign::Center, MuiAlign::Center);
            if (ui.button(channels[index].id, button, channels[index].label, MuiButtonStyle::Primary)) {
                if (strcmp(channels[index].id, "report.email") == 0) {
                    openUrl(emailUrl(report));
                } else if (strcmp(channels[index].id, "report.github") == 0) {
                    openUrl(githubUrl(report));
                } else {
                    errorReportExportLogs(report.text.c_str());
                }
            }
        }

        float half = (bottomRow.w - gap) / 2.0f;
        bool copied = copiedTime != 0 && static_cast<uint32_t>(ui.now - copiedTime) < 2000u;
        if (ui.button("report.copy", { bottomRow.x, bottomRow.y, half, buttonHeight }, copied ? text(kTextCopied, "Copied") : text(kTextCopy, "Copy the text"))) {
            copyText(report.text);
            copiedTime = ui.now != 0 ? ui.now : 1;
        }
        if (ui.button("report.saves", { bottomRow.x + half + gap, bottomRow.y, half, buttonHeight }, text(kTextExportSaves, "Export saves"))) {
            // Over the window's own loop (the browser's exchange waits in
            // it): the window closes for it and comes back after.
            exportSaves = true;
            finished = true;
        }

        // The report as it goes, scrolling between.
        MuiRect box = { inner.x, y + ui.dp(8.0f), inner.w, std::max(0.0f, channelRow.y - y - ui.dp(16.0f)) };
        muiFillRoundRect(box, ui.dp(4.0f), theme.button);
        float row = muiLineHeight(ui.dp(11.0f));
        MuiRect content = box.inset(ui.dp(8.0f));
        float offset = ui.scroll("report.text", content, bodyLines.size() * row);
        muiPushClip(content);
        float rowY = content.y - offset;
        for (const std::u32string& value : bodyLines) {
            if (rowY + row >= content.y && rowY <= content.bottom()) {
                muiDrawTextAligned(value, { content.x, rowY, content.w, row }, ui.dp(11.0f), theme.textDim, MuiAlign::Start, MuiAlign::Center);
            }
            rowY += row;
        }
        muiPopClip();
    }

    void show(const Problem& problem)
    {
        // Without the mobile UI (the game's own windows): the log only.
        if (!settings.touch.mobile_ui) {
            debugPrint("\nProblem: %s\n", codeLine(problem).c_str());
            return;
        }

        // What a test checks: the window and every line that goes.
        if (devAutotestIsEnabled()) {
            Report report = buildReport(problem);
            devAutotestNote("report: window \"%s\"\n", utf8(report.title).c_str());
            size_t start = 0;
            while (start < report.text.size()) {
                size_t end = report.text.find('\n', start);
                devAutotestNote("report| %s\n", report.text.substr(start, end - start).c_str());
                start = end + 1;
            }
        }

        ReportScreen screen(problem);
        gShownText = buildReport(problem).text;
        while (true) {
            muiRunModal(&screen);
            if (!screen.exportSaves) {
                break;
            }
            // The saves' export of the settings (Android: the app's screen
            // over the game; the browser: its save exchange), then back
            // here.
            screen.exportSaves = false;
            screen.finished = false;
            muiExchangeSaves(false);
        }
        gShownText.clear();
    }

    // ---- the platform's texts (a hang, the browser's engine stopped)

    void appendJson(std::string& out, const char* key, const std::string& value, bool last = false)
    {
        out += "\"";
        out += key;
        out += "\":\"";
        for (unsigned char ch : value) {
            if (ch == '"' || ch == '\\') {
                out.push_back('\\');
                out.push_back(static_cast<char>(ch));
            } else if (ch == '\n') {
                out += "\\n";
            } else if (ch < 0x20) {
                char escaped[8];
                snprintf(escaped, sizeof(escaped), "\\u%04x", ch);
                out += escaped;
            } else {
                out.push_back(static_cast<char>(ch));
            }
        }
        out += last ? "\"" : "\",";
    }

    // Under `gMutex`.
    void rebuildPlatformTexts()
    {
        std::string context;
        for (const std::string& line : contextLines()) {
            context += line + "\n";
        }
        std::string verdict = utf8(text(kTextNotYours, "It's the game's error, not yours: send us a report."));
        std::string hang = utf8(text(kTextHang, "The game has stopped responding."));
        std::string crash = utf8(text(kTextCrashNow, "The game stopped because of an error."));
        std::string json = "{";
        appendJson(json, "hangTitle", utf8(text(kTextHangTitle, "The game isn't responding")));
        appendJson(json, "hang", hang + " " + verdict);
        appendJson(json, "hangReport", hang + "\nCode: hang ({state})\n" + buildLine() + "\n" + context);
        appendJson(json, "crashTitle", utf8(text(kTextCrashTitle, "The game closed unexpectedly")));
        appendJson(json, "crash", crash + " " + verdict);
        appendJson(json, "crashReport", crash + "\nCode: crash ({reason})\n" + buildLine() + "\n" + context);
        // The last events, for the next start when the browser's page ends
        // while the game is in front.
        appendJson(json, "context", context);
        appendJson(json, "memoryTitle", utf8(text(kTextSystemClosed, "The system closed the game")));
        appendJson(json, "memory", utf8(text(kTextBrowserMemory, "The browser ran out of memory for the game. Close other tabs and open the game again.")));
        appendJson(json, "email", kPortContactEmail);
        appendJson(json, "emailLabel", utf8(text(kTextEmail, "Email")));
        appendJson(json, "emailNote", kPortContactEmail);
        appendJson(json, "github", std::string(kPortIssuesUrl) + "/new");
        appendJson(json, "shareLogs", utf8(text(kTextShare, "Share Logs")));
        appendJson(json, "shareLogsNote", utf8(text(kTextOfflineLogNote, "offline logs")));
        appendJson(json, "account", utf8(text(kTextNeedsAccount, "needs an account")));
        appendJson(json, "copy", utf8(text(kTextCopy, "Copy the text")));
        appendJson(json, "copied", utf8(text(kTextCopied, "Copied")));
        appendJson(json, "wait", utf8(text(kTextWait, "Wait")));
        appendJson(json, "retry", utf8(text(kTextRetry, "Try again")));
        appendJson(json, "close", utf8(text(kTextClose, "Close the game")), true);
        json += "}";
        gPlatformTexts = json;
        gPlatformTextsDirty = false;
        gPlatformTextsTime = SDL_GetTicks();
    }

#ifdef __EMSCRIPTEN__
    // The page reads these without calling the engine (it may be waiting or
    // stopped): frames, loading, the texts' address.
    int gWebState[3];

    void publishWebState()
    {
        gWebState[0] = static_cast<int>(gFrames.load());
        gWebState[1] = gLoading.load();
        gWebState[2] = static_cast<int>(reinterpret_cast<intptr_t>(gPlatformTexts.c_str()));
    }
#endif

    // ---- the run's marker

    // An automated test's own, in the folder it runs in.
    std::string runningFile()
    {
        return devAutotestIsEnabled() ? std::string(kTestRunningFile) : appFile(kRunningFile);
    }

    // The browser's page keeps its own (the game's files are its storage):
    // automated tests have none, a test of it its own file.
    bool usesRunningFile()
    {
#ifdef __EMSCRIPTEN__
        return false;
#else
        return !devAutotestIsEnabled();
#endif
    }

    int runningProcess()
    {
#ifdef __ANDROID__
        return static_cast<int>(getpid());
#else
        return 0;
#endif
    }

    void writeRunning()
    {
        if (!usesRunningFile()) {
            return;
        }
        FILE* stream = fopen(runningFile().c_str(), "wt");
        if (stream == nullptr) {
            return;
        }
        std::vector<std::string> lines;
        {
            std::lock_guard<std::mutex> lock(gMutex);
            lines = contextLines();
            gContextChanged = false;
        }
        // The process, for the system's record of how it ended.
        fprintf(stream, "# F2 Touch is running (error_report.h), process %d\n", runningProcess());
        for (const std::string& line : lines) {
            fprintf(stream, "%s\n", line.c_str());
        }
        fclose(stream);
        gRunningMarked = true;
        gLastRunningWrite = SDL_GetTicks();
    }

    void removeRunning()
    {
        if (gRunningMarked) {
            remove(runningFile().c_str());
            gRunningMarked = false;
        }
    }

    // The last run's lines, or false when it ended cleanly.
    bool readRunning(std::vector<std::string>* lines, int* process)
    {
        FILE* stream = fopen(runningFile().c_str(), "rt");
        if (stream == nullptr) {
            return false;
        }
        char buffer[512];
        while (fgets(buffer, sizeof(buffer), stream) != nullptr) {
            const char* processText = buffer[0] == '#' ? strstr(buffer, ", process ") : nullptr;
            if (processText != nullptr) {
                *process = atoi(processText + strlen(", process "));
            }
            std::string line = cleanLine(buffer);
            if (!line.empty() && line[0] != '#' && lines->size() < kEventsShown + kScriptErrorsShown + 2) {
                lines->push_back(line);
            }
        }
        fclose(stream);
        remove(runningFile().c_str());
        return true;
    }

    // What the activity's [method] (MainActivity.java) tells of the run of
    // [process]; empty off Android.
    std::string activityText(const char* method, int process)
    {
        std::string result;
#ifdef __ANDROID__
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
        if (env == nullptr || activity == nullptr) {
            return result;
        }
        jclass activityClass = env->GetObjectClass(activity);
        if (activityClass != nullptr) {
            jmethodID methodId = env->GetMethodID(activityClass, method, "(I)Ljava/lang/String;");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                methodId = nullptr;
            }
            jstring value = methodId != nullptr
                ? static_cast<jstring>(env->CallObjectMethod(activity, methodId, static_cast<jint>(process)))
                : nullptr;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                value = nullptr;
            }
            if (value != nullptr) {
                result = jstringToUtf8(env, value);
                env->DeleteLocalRef(value);
            }
            env->DeleteLocalRef(activityClass);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(activity);
#endif
        return result;
    }

    // Why the run of [process] ended, as the system tells (Android 11+):
    // "crash", "native-crash", "anr", "low-memory", ...; "none" when it
    // wasn't the game's failure (the phone restarted, the app was stopped or
    // updated); empty when the system doesn't tell.
    std::string exitReason(int process)
    {
        return cleanLine(activityText("exitReason", process));
    }

    std::vector<std::string> splitLines(const std::string& text)
    {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            lines.push_back(text.substr(start, end != std::string::npos ? end - start : std::string::npos));
            start = end != std::string::npos ? end + 1 : text.size();
        }
        return lines;
    }

    // Where the crashed run of [process] fell, as the system tells (Android
    // 12+): the report's lines, none when it kept no record.
    std::vector<std::string> exitStack(int process)
    {
        std::string text;
        if (devAutotestIsEnabled()) {
            FILE* stream = fopen(kTestStackFile, "rt");
            if (stream != nullptr) {
                char buffer[256];
                while (fgets(buffer, sizeof(buffer), stream) != nullptr) {
                    text += buffer;
                }
                fclose(stream);
                remove(kTestStackFile);
            }
        } else {
            text = activityText("exitStack", process);
        }

        std::vector<std::string> lines;
        for (const std::string& raw : splitLines(text)) {
            bool keepHex = raw.compare(0, 7, "Signal:") == 0
                || raw.compare(0, 5, "Stack") == 0
                || raw.compare(0, 9, "Lib base:") == 0
                || raw.compare(0, 9, "Build-id:") == 0;
            std::string line = cleanLine(raw, keepHex);
            if (!line.empty() && lines.size() < kStackLinesShown) {
                lines.push_back(line);
            }
        }
        return lines;
    }

    // A problem the app's import screen left: "replace-game <detail>".
    bool readPlatformProblem(Problem* problem)
    {
        std::string path = appFile(kProblemFile);
        FILE* stream = fopen(path.c_str(), "rt");
        if (stream == nullptr) {
            return false;
        }
        char buffer[256] = { 0 };
        bool read = fgets(buffer, sizeof(buffer), stream) != nullptr;
        fclose(stream);
        remove(path.c_str());
        std::string line = read ? cleanLine(buffer) : std::string();
        std::string code = line.substr(0, line.find(' '));
        if (code != reasonInfo(ErrorReason::ReplaceGame).code) {
            return false;
        }
        problem->reason = ErrorReason::ReplaceGame;
        problem->detail = line.size() > code.size() ? line.substr(code.size() + 1) : std::string();
        return true;
    }

    // The browser's page ended while the game was in front the last time: the
    // page keeps that run's last events and gives them at the start.
    bool readPreviousPage(Problem* problem)
    {
#ifdef __EMSCRIPTEN__
        char text[4096];
        if (webPreviousRunJs(text, sizeof(text)) == 0) {
            return false;
        }
        problem->reason = ErrorReason::Crash;
        problem->detail = "page";
        for (const std::string& raw : splitLines(text)) {
            std::string line = cleanLine(raw);
            if (!line.empty() && problem->previous.size() < kEventsShown + kScriptErrorsShown + 2) {
                problem->previous.push_back(line);
            }
        }
        return true;
#else
        return false;
#endif
    }

    void raise(const Problem& problem)
    {
        // The first failure is the cause, the next ones its consequences.
        if (gPending.reason == ErrorReason::None) {
            gPending = problem;
        }
    }

    // Must be called with `gMutex` held.
    void syncSignalSnapshot()
    {
        int nextIdx = 1 - gActiveContextIdx.load(std::memory_order_relaxed);
        char* dst = gSignalContextBuf[nextIdx];
        size_t pos = 0;
        const size_t cap = sizeof(gSignalContextBuf[0]) - 1;
        auto pushStr = [&](const std::string& s) {
            if (pos >= cap) {
                return;
            }
            size_t take = std::min(s.size(), cap - pos);
            memcpy(dst + pos, s.data(), take);
            pos += take;
            if (pos < cap) {
                dst[pos++] = '\n';
            }
        };
        for (const std::string& line : contextLines()) {
            pushStr(line);
        }
        dst[pos] = '\0';
        gActiveContextIdx.store(nextIdx, std::memory_order_release);
    }

    void appendLinesToPath(const std::string& path, const std::vector<std::string>& lines)
    {
        if (path.empty() || lines.empty()) {
            return;
        }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
        if (fileSizeBytes(path) >= kMaxSessionLogBytes) {
            size_t slash = path.find_last_of('/');
            if (slash != std::string::npos) {
                std::string prev = path.substr(0, slash + 1) + kSessionPrevFile;
                remove(prev.c_str());
                rename(path.c_str(), prev.c_str());
            }
        }
#endif
        FILE* stream = fopen(path.c_str(), "at");
        if (stream == nullptr) {
            return;
        }
        for (const std::string& line : lines) {
            fwrite(line.data(), 1, line.size(), stream);
            fputc('\n', stream);
        }
        fflush(stream);
        fclose(stream);
    }

    // Must be called with `gLogFileMutex` held.
    void flushSessionLogLocked()
    {
        if (gPendingSessionLogLines.empty()) {
            gPendingSessionLogCount.store(0, std::memory_order_release);
            return;
        }
        std::vector<std::string> batch;
        batch.swap(gPendingSessionLogLines);
        gPendingSessionLogCount.store(0, std::memory_order_release);
        gLastSessionLogFlushMs.store(SDL_GetTicks(), std::memory_order_release);

        std::string privDir = privateLogsDir();
        appendLinesToPath(joinPath(privDir, kSessionLatestFile), batch);
        std::string pub = publicLogsDir();
        if (!pub.empty() && pub != privDir) {
            appendLinesToPath(joinPath(pub, kSessionLatestFile), batch);
        }
    }

    void flushSessionLogs()
    {
        if (!usesLogs() || gPendingSessionLogCount.load(std::memory_order_acquire) == 0) {
            return;
        }
        std::lock_guard<std::mutex> lock(gLogFileMutex);
        flushSessionLogLocked();
    }

    bool isImportantSessionEvent(const char* kind, const char* msg)
    {
        if (kind == nullptr || strcmp(kind, "EVENT") != 0) {
            return true;
        }
        if (msg == nullptr) {
            return false;
        }
        return compat_strnicmp(msg, "map:", 4) == 0
            || compat_strnicmp(msg, "map ", 4) == 0
            || compat_strnicmp(msg, "save", 4) == 0
            || compat_strnicmp(msg, "load", 4) == 0
            || compat_strnicmp(msg, "crash", 5) == 0
            || compat_strnicmp(msg, "error", 5) == 0;
    }

    void appendSessionLog(const char* kind, const char* msg)
    {
        if (!usesLogs() || msg == nullptr || msg[0] == '\0') {
            return;
        }
        std::string line = "[" + formatTimestamp(false) + "] [" + (kind != nullptr ? kind : "EVENT") + "] " + cleanLine(msg);
        Uint32 now = SDL_GetTicks();
        bool immediate = isImportantSessionEvent(kind, msg);

        std::lock_guard<std::mutex> lock(gLogFileMutex);
        gPendingSessionLogLines.push_back(std::move(line));
        gPendingSessionLogCount.store(gPendingSessionLogLines.size(), std::memory_order_release);

        Uint32 lastFlush = gLastSessionLogFlushMs.load(std::memory_order_relaxed);
        if (immediate
            || gPendingSessionLogLines.size() >= kSessionLogFlushBatch
            || static_cast<uint32_t>(now - lastFlush) >= kSessionLogFlushIntervalMs) {
            flushSessionLogLocked();
        }
    }

    void pruneAllCrashArchives()
    {
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
        if (!usesLogs()) {
            return;
        }
        std::lock_guard<std::mutex> lock(gLogFileMutex);
        std::string privDir = privateLogsDir();
        pruneCrashArchivesInDir(privDir);
        std::string pubDir = publicLogsDir();
        if (!pubDir.empty() && pubDir != privDir) {
            pruneCrashArchivesInDir(pubDir);
        }
#endif
    }

    void writeArchiveFile(const char* fileName, const std::string& content)
    {
        if (!usesLogs() || content.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(gLogFileMutex);
        std::string privDir = privateLogsDir();
        if (!privDir.empty()) {
            std::string privPath = joinPath(privDir, fileName);
            FILE* f = fopen(privPath.c_str(), "wt");
            if (f != nullptr) {
                fwrite(content.data(), 1, content.size(), f);
                fflush(f);
                fclose(f);
            }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
            pruneCrashArchivesInDir(privDir);
#endif
        }
        std::string pubDir = publicLogsDir();
        if (!pubDir.empty() && pubDir != privDir) {
            std::string pubPath = joinPath(pubDir, fileName);
            FILE* f = fopen(pubPath.c_str(), "wt");
            if (f != nullptr) {
                fwrite(content.data(), 1, content.size(), f);
                fflush(f);
                fclose(f);
            }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
            pruneCrashArchivesInDir(pubDir);
#endif
        }
    }

    void rotateSessionLogs()
    {
        if (!usesLogs()) {
            return;
        }
        std::lock_guard<std::mutex> lock(gLogFileMutex);
        gPendingSessionLogLines.clear();
        gPendingSessionLogCount.store(0, std::memory_order_release);
        gLastSessionLogFlushMs.store(SDL_GetTicks(), std::memory_order_release);
        auto rotateIn = [](const std::string& dir) {
            if (dir.empty()) {
                return;
            }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
            ensureDirExists(dir);
#endif
            std::string latest = joinPath(dir, kSessionLatestFile);
            std::string prev = joinPath(dir, kSessionPrevFile);
            remove(prev.c_str());
            rename(latest.c_str(), prev.c_str());
            FILE* f = fopen(latest.c_str(), "wt");
            if (f != nullptr) {
                fprintf(f, "========================================\n");
                fprintf(f, "Fallout 2 Handheld Session Log\n");
                fprintf(f, "Started: %s\n", formatTimestamp(false).c_str());
                fprintf(f, "Build: %s\n", buildLine().c_str());
                fprintf(f, "========================================\n");
                fflush(f);
                fclose(f);
            }
        };
        rotateIn(privateLogsDir());
        std::string pub = publicLogsDir();
        if (!pub.empty() && pub != privateLogsDir()) {
            rotateIn(pub);
        }
    }

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    struct SignalBuf {
        char* data;
        size_t cap;
        size_t len;
        bool truncated = false;

        void putChar(char c)
        {
            if (len < cap) {
                data[len++] = c;
            } else {
                truncated = true;
            }
        }

        void putStr(const char* s)
        {
            if (s == nullptr) {
                return;
            }
            while (*s != '\0') {
                if (len < cap) {
                    data[len++] = *s++;
                } else {
                    truncated = true;
                    break;
                }
            }
        }

        void putStrN(const char* s, size_t maxLen)
        {
            if (s == nullptr) {
                return;
            }
            for (size_t i = 0; i < maxLen && s[i] != '\0'; i++) {
                if (len < cap) {
                    data[len++] = s[i];
                } else {
                    truncated = true;
                    break;
                }
            }
        }

        void putU64Dec(unsigned long long v)
        {
            char tmp[24];
            int idx = 0;
            if (v == 0) {
                putChar('0');
                return;
            }
            while (v > 0 && idx < 24) {
                tmp[idx++] = static_cast<char>('0' + (v % 10));
                v /= 10;
            }
            while (idx > 0) {
                putChar(tmp[--idx]);
            }
        }

        void putI64Dec(long long v)
        {
            if (v < 0) {
                putChar('-');
                putU64Dec(0ULL - static_cast<unsigned long long>(v));
            } else {
                putU64Dec(static_cast<unsigned long long>(v));
            }
        }

        void putU64Hex(unsigned long long v)
        {
            static const char kHex[] = "0123456789abcdef";
            putStr("0x");
            if (v == 0) {
                putChar('0');
                return;
            }
            char tmp[16];
            int idx = 0;
            while (v > 0 && idx < 16) {
                tmp[idx++] = kHex[v & 0xF];
                v >>= 4;
            }
            while (idx > 0) {
                putChar(tmp[--idx]);
            }
        }
    };

    const char* signalNameStr(int sig)
    {
        switch (sig) {
        case SIGSEGV:
            return "SIGSEGV";
        case SIGABRT:
            return "SIGABRT";
        case SIGFPE:
            return "SIGFPE";
        case SIGILL:
            return "SIGILL";
        case SIGBUS:
            return "SIGBUS";
        default:
            return "SIGNAL";
        }
    }

    struct UnwindState {
        uintptr_t* pcs;
        int count;
        int maxCount;
    };

    _Unwind_Reason_Code unwindCallback(struct _Unwind_Context* ctx, void* arg)
    {
        UnwindState* state = static_cast<UnwindState*>(arg);
        uintptr_t pc = _Unwind_GetIP(ctx);
        if (pc != 0 && state->count < state->maxCount) {
            state->pcs[state->count++] = pc;
        }
        return state->count >= state->maxCount ? _URC_END_OF_STACK : _URC_NO_REASON;
    }

    void writeOpenFdAll(int fd, const char* data, size_t len)
    {
        size_t off = 0;
        while (off < len) {
            ssize_t written = write(fd, data + off, len - off);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            off += static_cast<size_t>(written);
        }
        fsync(fd);
        close(fd);
    }

    void writeFdAll(const char* path, const char* data, size_t len)
    {
        if (path == nullptr || path[0] == '\0' || len == 0) {
            return;
        }
        int flags = O_WRONLY | O_CREAT | O_TRUNC;
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        int fd = open(path, flags, 0644);
        if (fd < 0) {
            return;
        }
        writeOpenFdAll(fd, data, len);
    }

    void writeUniqueCrashArchive(
        const char* dir,
        unsigned long long epochSec,
        const char* data,
        size_t len,
        char* outChosenPath,
        size_t outChosenCap)
    {
        if (outChosenPath != nullptr && outChosenCap > 0) {
            outChosenPath[0] = '\0';
        }
        if (dir == nullptr || dir[0] == '\0' || data == nullptr || len == 0) {
            return;
        }

        char candidate[580];
        int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        for (int suffix = 0; suffix <= 9; ++suffix) {
            SignalBuf pb { candidate, sizeof(candidate) - 1, 0, false };
            pb.putStrN(dir, sizeof(gCrashPrivateDir) - 1);
            pb.putStr("/native_crash_");
            pb.putU64Dec(epochSec);
            if (suffix > 0) {
                pb.putChar('_');
                pb.putU64Dec(static_cast<unsigned long long>(suffix));
            }
            pb.putStr(".log");
            pb.data[pb.len] = '\0';
            if (pb.truncated) {
                return;
            }
            int fd = open(candidate, flags, 0644);
            if (fd >= 0) {
                writeOpenFdAll(fd, data, len);
                if (outChosenPath != nullptr && pb.len < outChosenCap) {
                    memcpy(outChosenPath, candidate, pb.len + 1);
                }
                return;
            }
            if (errno != EEXIST) {
                return;
            }
        }
    }

    bool isInCrashLib(uintptr_t pc)
    {
        if (gCrashLibBase.load(std::memory_order_acquire) == 0) {
            return false;
        }
        for (size_t i = 0; i < gCrashLibExecRangeCount; i++) {
            if (pc >= gCrashLibExecRanges[i].start && pc < gCrashLibExecRanges[i].end) {
                return true;
            }
        }
        return false;
    }

    void formatHexBytes(const unsigned char* bytes, size_t count, char* dst, size_t dstCap)
    {
        static const char kHex[] = "0123456789abcdef";
        size_t pos = 0;
        for (size_t i = 0; i < count && pos + 2 < dstCap; i++) {
            dst[pos++] = kHex[(bytes[i] >> 4) & 0xF];
            dst[pos++] = kHex[bytes[i] & 0xF];
        }
        if (dstCap > 0) {
            dst[pos] = '\0';
        }
    }

#if defined(__ANDROID__) || defined(__linux__)
    struct CrashLibPhdrCtx {
        uintptr_t targetBase = 0;
        uintptr_t selfAddr = 0;
        uintptr_t matchedBase = 0;
        CrashLibExecRange ranges[kMaxCrashLibExecRanges];
        size_t rangeCount = 0;
        char buildId[129] = { 0 };
        bool found = false;
    };

    int captureSelfPhdrCallback(struct dl_phdr_info* info, size_t /*size*/, void* data)
    {
        CrashLibPhdrCtx* ctx = static_cast<CrashLibPhdrCtx*>(data);
        if (info == nullptr || info->dlpi_phdr == nullptr) {
            return 0;
        }

        bool match = false;
        if (ctx->targetBase != 0 && info->dlpi_addr == ctx->targetBase) {
            match = true;
        } else if (ctx->targetBase == 0 && ctx->selfAddr != 0) {
            for (ElfW(Half) i = 0; i < info->dlpi_phnum; i++) {
                const ElfW(Phdr)& phdr = info->dlpi_phdr[i];
                if (phdr.p_type == PT_LOAD && (phdr.p_flags & PF_X) != 0) {
                    uintptr_t start = static_cast<uintptr_t>(info->dlpi_addr) + static_cast<uintptr_t>(phdr.p_vaddr);
                    uintptr_t end = start + static_cast<uintptr_t>(phdr.p_memsz);
                    if (ctx->selfAddr >= start && ctx->selfAddr < end) {
                        match = true;
                        break;
                    }
                }
            }
        }
        if (!match) {
            return 0;
        }

        ctx->found = true;
        ctx->matchedBase = static_cast<uintptr_t>(info->dlpi_addr);
        ctx->rangeCount = 0;
        for (ElfW(Half) i = 0; i < info->dlpi_phnum; i++) {
            const ElfW(Phdr)& phdr = info->dlpi_phdr[i];
            if (phdr.p_type == PT_LOAD && (phdr.p_flags & PF_X) != 0 && phdr.p_memsz > 0) {
                if (ctx->rangeCount < kMaxCrashLibExecRanges) {
                    uintptr_t start = static_cast<uintptr_t>(info->dlpi_addr) + static_cast<uintptr_t>(phdr.p_vaddr);
                    ctx->ranges[ctx->rangeCount++] = { start, start + static_cast<uintptr_t>(phdr.p_memsz) };
                }
            } else if (phdr.p_type == PT_NOTE && phdr.p_memsz >= sizeof(ElfW(Nhdr)) && ctx->buildId[0] == '\0') {
                const unsigned char* noteBase = reinterpret_cast<const unsigned char*>(
                    static_cast<uintptr_t>(info->dlpi_addr) + static_cast<uintptr_t>(phdr.p_vaddr));
                size_t noteLen = static_cast<size_t>(phdr.p_memsz);
                size_t off = 0;
                while (off + sizeof(ElfW(Nhdr)) <= noteLen) {
                    ElfW(Nhdr) nhdr;
                    memcpy(&nhdr, noteBase + off, sizeof(nhdr));
                    off += sizeof(nhdr);
                    size_t nameSize = static_cast<size_t>(nhdr.n_namesz);
                    size_t descSize = static_cast<size_t>(nhdr.n_descsz);
                    size_t nameAlign = (nameSize + 3u) & ~static_cast<size_t>(3u);
                    size_t descAlign = (descSize + 3u) & ~static_cast<size_t>(3u);
                    if (nameAlign < nameSize || descAlign < descSize || nameAlign > noteLen - off || descAlign > noteLen - off - nameAlign) {
                        break;
                    }
                    const unsigned char* namePtr = noteBase + off;
                    const unsigned char* descPtr = noteBase + off + nameAlign;
                    if (nhdr.n_type == NT_GNU_BUILD_ID && nameSize == 4 && memcmp(namePtr, "GNU\0", 4) == 0 && descSize > 0 && descSize <= 64) {
                        formatHexBytes(descPtr, descSize, ctx->buildId, sizeof(ctx->buildId));
                        break;
                    }
                    off += nameAlign + descAlign;
                }
            }
        }
        return 1;
    }
#endif

    // Must run outside signal handlers (dladdr / dl_iterate_phdr take loader locks).
    void captureCrashLibInfo()
    {
        uintptr_t selfAddr = reinterpret_cast<uintptr_t>(&captureCrashLibInfo);
        uintptr_t dlBase = 0;
        gCrashLibName[0] = '\0';
        gCrashLibBuildId[0] = '\0';
        gCrashLibExecRangeCount = 0;

        Dl_info info {};
        if (dladdr(reinterpret_cast<const void*>(selfAddr), &info) != 0 && info.dli_fbase != nullptr) {
            dlBase = reinterpret_cast<uintptr_t>(info.dli_fbase);
            if (info.dli_fname != nullptr) {
                std::string name = baseName(info.dli_fname);
                if (!name.empty() && name.size() < sizeof(gCrashLibName)) {
                    memcpy(gCrashLibName, name.data(), name.size() + 1);
                }
            }
        }

#if defined(__ANDROID__) || defined(__linux__)
        CrashLibPhdrCtx ctx;
        ctx.targetBase = dlBase;
        ctx.selfAddr = selfAddr;
        dl_iterate_phdr(captureSelfPhdrCallback, &ctx);
        if (ctx.found) {
            dlBase = ctx.matchedBase;
            gCrashLibExecRangeCount = ctx.rangeCount;
            for (size_t i = 0; i < ctx.rangeCount; i++) {
                gCrashLibExecRanges[i] = ctx.ranges[i];
            }
            if (ctx.buildId[0] != '\0') {
                memcpy(gCrashLibBuildId, ctx.buildId, sizeof(gCrashLibBuildId));
            }
        }
#endif
        gCrashLibBase.store(dlBase, std::memory_order_release);
    }

    size_t formatCrashReport(
        int sig,
        const siginfo_t* info,
        const char* customReason,
        const struct timespec& ts,
        const uintptr_t* pcs,
        int pcCount)
    {
        SignalBuf sb { gCrashReportOut, sizeof(gCrashReportOut) - 1, 0 };
        sb.putStr("========================================\n");
        sb.putStr("Fallout 2 Handheld Native Crash Report\n");
        sb.putStr("Build: ");
        sb.putStrN(gCrashBuildLine, sizeof(gCrashBuildLine) - 1);
        sb.putChar('\n');

        sb.putStr("Timestamp(epoch): ");
        sb.putU64Dec(static_cast<unsigned long long>(ts.tv_sec));
        sb.putStr("  PID: ");
        sb.putU64Dec(static_cast<unsigned long long>(gCrashPid));
        sb.putChar('\n');

        uintptr_t libBase = gCrashLibBase.load(std::memory_order_acquire);
        if (libBase != 0) {
            sb.putStr("Lib base: ");
            sb.putU64Hex(static_cast<unsigned long long>(libBase));
            if (gCrashLibName[0] != '\0') {
                sb.putStr(" (");
                sb.putStrN(gCrashLibName, sizeof(gCrashLibName) - 1);
                sb.putChar(')');
            }
            sb.putChar('\n');
        }
        if (gCrashLibBuildId[0] != '\0') {
            sb.putStr("Build-id: ");
            sb.putStrN(gCrashLibBuildId, sizeof(gCrashLibBuildId) - 1);
            sb.putChar('\n');
        }

        if (customReason != nullptr) {
            sb.putStr("Signal: ");
            sb.putStr(customReason);
            sb.putChar('\n');
        } else {
            sb.putStr("Signal: ");
            sb.putStr(signalNameStr(sig));
            sb.putStr(" (");
            sb.putI64Dec(static_cast<long long>(sig));
            if (info != nullptr) {
                sb.putStr("), si_code=");
                sb.putI64Dec(static_cast<long long>(info->si_code));
                sb.putStr(", fault=");
                sb.putU64Hex(reinterpret_cast<unsigned long long>(info->si_addr));
            } else {
                sb.putChar(')');
            }
            sb.putChar('\n');
        }

        // Raw PCs + precomputed range arithmetic only: never call dladdr() inside a signal handler (bionic g_dl_mutex deadlock risk).
        if (pcs != nullptr && pcCount > 0) {
            sb.putStr("Backtrace:\n");
            for (int i = 0; i < pcCount; i++) {
                sb.putStr("Stack #");
                sb.putU64Dec(static_cast<unsigned long long>(i));
                sb.putStr(": ");
                sb.putU64Hex(static_cast<unsigned long long>(pcs[i]));
                if (isInCrashLib(pcs[i])) {
                    sb.putStr(" (so+");
                    sb.putU64Hex(static_cast<unsigned long long>(pcs[i] - libBase));
                    sb.putChar(')');
                }
                sb.putChar('\n');
            }
        }

        // Bounded read (<= 4095 bytes) prevents over-read if a concurrent writer tore gSignalContextBuf.
        int ctxIdx = gActiveContextIdx.load(std::memory_order_acquire);
        const char* ctx = gSignalContextBuf[ctxIdx == 0 ? 0 : 1];
        if (ctx[0] != '\0') {
            sb.putStrN(ctx, sizeof(gSignalContextBuf[0]) - 1);
        }
        sb.data[sb.len] = '\0';
        return sb.len;
    }

    void flushCrashFiles(
        const char* data,
        size_t len,
        unsigned long long epochSec,
        char* privArchivePath,
        size_t privArchiveCap,
        char* pubArchivePath,
        size_t pubArchiveCap,
        bool createArchive)
    {
        writeFdAll(gCrashPrivatePendingPath, data, len);
        writeFdAll(gCrashPrivateLatestPath, data, len);
        writeFdAll(gCrashPublicLatestPath, data, len);

        // Permanent timestamped archive file using fixed stack buffers.
        // Phase 1 atomically claims a unique file with O_CREAT|O_EXCL (appending _1.._9
        // on same-second collisions); Phase 2 updates that exact claimed archive.
        if (createArchive) {
            writeUniqueCrashArchive(gCrashPrivateDir, epochSec, data, len, privArchivePath, privArchiveCap);
            writeUniqueCrashArchive(gCrashPublicDir, epochSec, data, len, pubArchivePath, pubArchiveCap);
        } else {
            if (privArchivePath != nullptr && privArchivePath[0] != '\0') {
                writeFdAll(privArchivePath, data, len);
            }
            if (pubArchivePath != nullptr && pubArchivePath[0] != '\0') {
                writeFdAll(pubArchivePath, data, len);
            }
        }
    }

    void writeCrashPayload(int sig, const siginfo_t* info, const char* customReason)
    {
        struct timespec ts {};
        clock_gettime(CLOCK_REALTIME, &ts);
        unsigned long long epochSec = static_cast<unsigned long long>(ts.tv_sec);

        char privArchivePath[580] = { 0 };
        char pubArchivePath[580] = { 0 };

        // Phase 1 (strictly async-signal-safe): flush minimal header + recent events first
        // so crash evidence is preserved on disk even if stack unwinding faults or hangs.
        size_t minLen = formatCrashReport(sig, info, customReason, ts, nullptr, 0);
        flushCrashFiles(gCrashReportOut, minLen, epochSec, privArchivePath, sizeof(privArchivePath), pubArchivePath, sizeof(pubArchivePath), true);

        // Phase 2 (best-effort raw PCs only, no dladdr): enrich crash files with raw return addresses.
        uintptr_t pcs[24] = {};
        UnwindState unwind { pcs, 0, 24 };
        _Unwind_Backtrace(unwindCallback, &unwind);
        if (unwind.count > 0) {
            size_t fullLen = formatCrashReport(sig, info, customReason, ts, pcs, unwind.count);
            flushCrashFiles(gCrashReportOut, fullLen, epochSec, privArchivePath, sizeof(privArchivePath), pubArchivePath, sizeof(pubArchivePath), false);
        }
    }

    const struct sigaction* savedOldAction(int sig)
    {
        switch (sig) {
        case SIGSEGV:
            return gHasOldSegv ? &gOldSegv : nullptr;
        case SIGABRT:
            return gHasOldAbrt ? &gOldAbrt : nullptr;
        case SIGFPE:
            return gHasOldFpe ? &gOldFpe : nullptr;
        case SIGILL:
            return gHasOldIll ? &gOldIll : nullptr;
        case SIGBUS:
            return gHasOldBus ? &gOldBus : nullptr;
        default:
            return nullptr;
        }
    }

    void fatalSignalHandler(int sig, siginfo_t* info, void* /*ucontext*/);

    void restoreAndRaiseSignal(int sig)
    {
        const struct sigaction* oldAct = savedOldAction(sig);
        bool useOld = oldAct != nullptr
            && !((oldAct->sa_flags & SA_SIGINFO) != 0 && oldAct->sa_sigaction == fatalSignalHandler);
        if (useOld) {
            sigaction(sig, oldAct, nullptr);
        } else {
            struct sigaction dfl {};
            dfl.sa_handler = SIG_DFL;
            sigemptyset(&dfl.sa_mask);
            sigaction(sig, &dfl, nullptr);
        }

        // Unblock `sig` before re-raising so the kernel delivers it immediately to the
        // restored handler / default action (preserving Android tombstoned & REASON_CRASH_NATIVE).
        sigset_t unblock;
        sigemptyset(&unblock);
        sigaddset(&unblock, sig);
        sigprocmask(SIG_UNBLOCK, &unblock, nullptr);

        ::raise(sig);
        _exit(128 + sig);
    }

    void fatalSignalHandler(int sig, siginfo_t* info, void* /*ucontext*/)
    {
        if (gCrashHandling.exchange(1, std::memory_order_relaxed) != 0) {
            restoreAndRaiseSignal(sig);
        }
        writeCrashPayload(sig, info, nullptr);
        restoreAndRaiseSignal(sig);
    }

    void terminateCrashHandler()
    {
        if (gCrashHandling.exchange(1, std::memory_order_relaxed) == 0) {
            writeCrashPayload(SIGABRT, nullptr, "SIGABRT (std::terminate)");
        }
        if (gOldTerminate != nullptr) {
            gOldTerminate();
        }
        abort();
    }

    void copyBoundedPath(char* dst, size_t dstCap, const std::string& src)
    {
        if (dstCap == 0) {
            return;
        }
        if (src.empty() || src.size() >= dstCap) {
            dst[0] = '\0';
            return;
        }
        memcpy(dst, src.data(), src.size() + 1);
    }

    void installCrashHandlers()
    {
        if (!usesLogs()) {
            return;
        }
        static bool installed = false;
        if (installed) {
            return;
        }
        installed = true;

        std::string privDir = privateLogsDir();
        std::string pubDir = publicLogsDir();
        ensureDirExists(privDir);
        ensureDirExists(pubDir);

        copyBoundedPath(gCrashPrivateDir, sizeof(gCrashPrivateDir), privDir);
        copyBoundedPath(gCrashPrivatePendingPath, sizeof(gCrashPrivatePendingPath), joinPath(privDir, kNativeCrashPendingFile));
        copyBoundedPath(gCrashPrivateLatestPath, sizeof(gCrashPrivateLatestPath), joinPath(privDir, kCrashLatestFile));
        if (!pubDir.empty() && pubDir != privDir) {
            copyBoundedPath(gCrashPublicDir, sizeof(gCrashPublicDir), pubDir);
            copyBoundedPath(gCrashPublicLatestPath, sizeof(gCrashPublicLatestPath), joinPath(pubDir, kCrashLatestFile));
        }
        int buildLen = snprintf(gCrashBuildLine, sizeof(gCrashBuildLine), "%s", buildLine().c_str());
        if (buildLen < 0) {
            gCrashBuildLine[0] = '\0';
        } else {
            gCrashBuildLine[sizeof(gCrashBuildLine) - 1] = '\0';
        }
        gCrashPid = runningProcess();
        captureCrashLibInfo();

        stack_t ss {};
        ss.ss_sp = gCrashAltStack;
        ss.ss_size = sizeof(gCrashAltStack);
        ss.ss_flags = 0;
        bool altStackOk = (sigaltstack(&ss, nullptr) == 0);

        struct sigaction sa {};
        sa.sa_sigaction = fatalSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO | SA_RESETHAND | (altStackOk ? SA_ONSTACK : 0);
        gHasOldSegv = (sigaction(SIGSEGV, &sa, &gOldSegv) == 0);
        gHasOldAbrt = (sigaction(SIGABRT, &sa, &gOldAbrt) == 0);
        gHasOldFpe = (sigaction(SIGFPE, &sa, &gOldFpe) == 0);
        gHasOldIll = (sigaction(SIGILL, &sa, &gOldIll) == 0);
        gHasOldBus = (sigaction(SIGBUS, &sa, &gOldBus) == 0);
        gOldTerminate = std::set_terminate(terminateCrashHandler);
    }
#endif

    bool readPendingCrashFile(const std::string& path, Problem* problem, const char* defaultDetail)
    {
        if (path.empty()) {
            return false;
        }
        FILE* stream = fopen(path.c_str(), "rt");
        if (stream == nullptr) {
            return false;
        }
        problem->reason = ErrorReason::Crash;
        if (problem->detail.empty() && defaultDetail != nullptr) {
            problem->detail = defaultDetail;
        }
        char buffer[512];
        while (fgets(buffer, sizeof(buffer), stream) != nullptr) {
            std::string line = cleanLine(buffer, true);
            if (line.empty()) {
                continue;
            }
            if (line.compare(0, 7, "Signal:") == 0
                || line.compare(0, 5, "Stack") == 0
                || line.compare(0, 9, "Lib base:") == 0
                || line.compare(0, 9, "Build-id:") == 0) {
                if (problem->stack.size() < kStackLinesShown) {
                    problem->stack.push_back(line);
                }
            } else if (line.compare(0, 2, "- ") == 0 || line.compare(0, 7, "Script:") == 0 || line == "Last events:" || line.compare(0, 10, "Java crash") == 0) {
                if (problem->previous.size() < kEventsShown + kScriptErrorsShown + 2) {
                    problem->previous.push_back(line);
                }
            }
        }
        fclose(stream);
        remove(path.c_str());
        return !problem->stack.empty() || !problem->previous.empty();
    }

} // namespace

void errorReportMapLoad(const char* fileName, const char* error)
{
    appendSessionLog("MAP_ERR", error != nullptr ? error : (fileName != nullptr ? fileName : "map load error"));
    Problem problem;
    problem.reason = ErrorReason::MapFile;
    for (const auto& stage : kMapStages) {
        if (error != nullptr && strcmp(stage.error, error) == 0) {
            problem.reason = stage.reason;
        }
    }
    // Before its header is read the map's name is the previous one's.
    if (problem.reason != ErrorReason::MapFile && problem.reason != ErrorReason::MapHeader) {
        problem.file = baseName(fileName);
        problem.place = mapPlace(fileName);
    }

    // Inside a save's load: why that fails.
    if (_isLoadingGame()) {
        if (gPending.reason == ErrorReason::None && gPending.cause == ErrorReason::None) {
            gPending.cause = problem.reason;
            gPending.causeFile = problem.file;
            gPending.causePlace = problem.place;
        }
        return;
    }
    raise(problem);
}

void errorReportSaveLoad(ErrorReason reason, int slot, int part)
{
    char msg[160];
    int msgLen = snprintf(msg, sizeof(msg), "Save load error slot=%d reason=%s part=%d", slot + 1, reasonInfo(reason).code, part);
    if (msgLen > 0) {
        appendSessionLog("SAVE_ERR", msg);
    }
    Problem problem;
    problem.reason = reason;
    char folder[16];
    int folderLen = snprintf(folder, sizeof(folder), "SLOT%.2d", slot + 1);
    if (folderLen > 0 && static_cast<size_t>(folderLen) < sizeof(folder)) {
        problem.file = folder;
    }
    if (part >= 0 && part < static_cast<int>(sizeof(kSaveParts) / sizeof(kSaveParts[0]))) {
        problem.detail = kSaveParts[part];
    }
    // The map's failure noted on the way.
    problem.cause = gPending.cause;
    problem.causeFile = gPending.causeFile;
    problem.causePlace = gPending.causePlace;
    gPending = Problem();
    raise(problem);
}

void errorReportUpdate(ErrorReason reason, const char* detail)
{
    Problem problem;
    problem.reason = reason;
    problem.detail = cleanLine(detail != nullptr ? detail : "");
    show(problem);
}

bool errorReportShowPending()
{
    if (gPending.reason == ErrorReason::None) {
        // A map's failure seen in a save's load that went on.
        gPending.cause = ErrorReason::None;
        return false;
    }
    Problem problem = gPending;
    gPending = Problem();
    show(problem);
    return true;
}

void errorReportShowManual()
{
    Problem problem;
    problem.reason = ErrorReason::Manual;
    show(problem);
}

void errorReportExportLogs(const char* reportText)
{
    if (devAutotestIsEnabled()) {
        devAutotestNote("report: share logs\n");
        return;
    }
    flushSessionLogs();
    std::string text;
    if (reportText != nullptr && reportText[0] != '\0') {
        text = reportText;
    } else {
        Problem problem;
        problem.reason = ErrorReason::Manual;
        text = buildReport(problem).text;
    }
#ifdef __ANDROID__
    androidShareLogs(text);
#else
    (void)text;
#endif
}

void errorReportScriptError(const char* script, const char* format, va_list args)
{
    char buffer[260];
    if (vsnprintf(buffer, sizeof(buffer), format, args) < 0) {
        return;
    }
    std::string line = cleanLine(buffer);
    if (line.empty()) {
        return;
    }
    // Which script, unless the error says it.
    std::string name = baseName(script);
    if (!name.empty() && line.find(name) == std::string::npos) {
        line = cleanLine(name + ": " + line);
    }

    {
        std::lock_guard<std::mutex> lock(gMutex);
        for (auto it = gScriptErrors.begin(); it != gScriptErrors.end(); ++it) {
            if (it->text == line) {
                // The latest last.
                ScriptError error = *it;
                error.count++;
                gScriptErrors.erase(it);
                gScriptErrors.push_back(error);
                gContextChanged = gPlatformTextsDirty = true;
                syncSignalSnapshot();
                return;
            }
        }
        if (gScriptErrors.size() >= kScriptErrorsKept) {
            gScriptErrors.erase(gScriptErrors.begin());
            gScriptErrorsDropped++;
        }
        gScriptErrors.push_back({ line });
        gContextChanged = gPlatformTextsDirty = true;
        syncSignalSnapshot();
    }
    appendSessionLog("SCRIPT_ERR", line.c_str());
}

void errorReportEvent(const char* text)
{
    std::string line = cleanLine(text != nullptr ? text : "");
    if (line.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(gMutex);
        // A run of one kind ("map tap: ...", "inventory: ...") is its latest
        // event: the taps don't push the rest out.
        size_t kind = line.find(": ");
        if (kind != std::string::npos && !gEvents.empty() && gEvents.back().compare(0, kind + 2, line, 0, kind + 2) == 0) {
            gEvents.pop_back();
        }
        if (gEvents.size() >= kEventsKept) {
            gEvents.erase(gEvents.begin());
        }
        gEvents.push_back(line);
        gContextChanged = gPlatformTextsDirty = true;
        syncSignalSnapshot();
    }
    appendSessionLog("EVENT", line.c_str());
}

void errorReportFlush()
{
    flushSessionLogs();
    if (gStarted && gRunningMarked) {
        writeRunning();
    }
}

void errorReportStart()
{
    gStarted = true;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        rebuildPlatformTexts();
        syncSignalSnapshot();
    }
#ifdef __EMSCRIPTEN__
    publishWebState();
    webPublishErrorReportJs(gWebState);
#endif
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    installCrashHandlers();
#endif

    Problem pendingCrash;
    bool hasPendingCrash = false;
    if (usesLogs()) {
        hasPendingCrash = readPendingCrashFile(joinPath(privateLogsDir(), kNativeCrashPendingFile), &pendingCrash, "native-crash");
        if (readPendingCrashFile(joinPath(privateLogsDir(), kJavaCrashPendingFile), &pendingCrash, "java-crash")) {
            hasPendingCrash = true;
        }
    }

    Problem problem;
    std::vector<std::string> previous;
    int process = 0;
    std::string reason;
    if ((usesRunningFile() || devAutotestIsEnabled()) && readRunning(&previous, &process) && (reason = exitReason(process)) != "none") {
        bool realCrashCaptured = hasPendingCrash && !pendingCrash.stack.empty();
        problem.reason = (reason == "low-memory" && !realCrashCaptured) ? ErrorReason::LowMemory : ErrorReason::Crash;
        problem.detail = reason;
        if (realCrashCaptured && !pendingCrash.detail.empty() && reason != pendingCrash.detail) {
            problem.detail = reason.empty() ? pendingCrash.detail : (reason + "+" + pendingCrash.detail);
        }
        problem.previous = !previous.empty() ? previous : pendingCrash.previous;
        if (!pendingCrash.stack.empty()) {
            problem.stack = pendingCrash.stack;
        } else if (problem.reason == ErrorReason::Crash) {
            problem.stack = exitStack(process);
        }
        if (usesLogs()) {
            std::string reportArchive = buildReport(problem).text;
            if (!reportArchive.empty()) {
                writeArchiveFile(("crash_report_" + formatTimestamp(true) + ".log").c_str(), reportArchive);
                if (pendingCrash.stack.empty()) {
                    writeArchiveFile(kCrashLatestFile, reportArchive);
                }
            } else {
                pruneAllCrashArchives();
            }
        }
        raise(problem);
    } else if (hasPendingCrash) {
        pruneAllCrashArchives();
        raise(pendingCrash);
    } else if (readPlatformProblem(&problem) || readPreviousPage(&problem)) {
        raise(problem);
    }
    rotateSessionLogs();
    writeRunning();
}

void errorReportFocus(bool active)
{
    if (!gStarted) {
        return;
    }
    if (active) {
        appendSessionLog("LIFECYCLE", "focus resumed");
        writeRunning();
    } else {
        appendSessionLog("LIFECYCLE", "focus paused");
        removeRunning();
    }
}

void errorReportExit()
{
    appendSessionLog("LIFECYCLE", "clean exit");
    removeRunning();
}

void errorReportFrame()
{
    gFrames.fetch_add(1);
    gLoading.store(mapIsLoading() || _isLoadingGame() ? 1 : 0);

    if (!gStarted) {
        return;
    }

    Uint32 now = SDL_GetTicks();
    bool changed;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (gPlatformTextsDirty && static_cast<uint32_t>(now - gPlatformTextsTime) >= kPlatformTextsMs) {
            rebuildPlatformTexts();
        }
        changed = gContextChanged;
    }
#ifdef __EMSCRIPTEN__
    publishWebState();
#endif
    if (changed && gRunningMarked && static_cast<uint32_t>(now - gLastRunningWrite) >= kRunningWriteMs) {
        writeRunning();
    }
    if (gPendingSessionLogCount.load(std::memory_order_relaxed) > 0
        && static_cast<uint32_t>(now - gLastSessionLogFlushMs.load(std::memory_order_relaxed)) >= kSessionLogFlushIntervalMs) {
        flushSessionLogs();
    }
}

std::string errorReportTestShown()
{
    return gShownText;
}

std::string errorReportTestShownFitted(int less)
{
    return fittedText(gShownText, urlEncode(gShownText).size() - static_cast<size_t>(less));
}

void errorReportTestRaise(ErrorReason reason, const char* detail)
{
    Problem problem;
    problem.reason = reason;
    problem.detail = cleanLine(detail != nullptr ? detail : "");
    raise(problem);
}

std::string errorReportTestText(ErrorReason reason)
{
    Problem problem;
    problem.reason = reason;
    if (reason == ErrorReason::SavePart) {
        problem.file = "SLOT01";
        problem.detail = kSaveParts[3];
    }
    return buildReport(problem).text;
}

#ifdef __ANDROID__
namespace {

    // Strictly converts standard UTF-8 (including 4-byte supplementary codepoints)
    // to UTF-16 jchar units, replacing malformed bytes/overlongs/surrogates with
    // U+FFFD so JNI NewString never triggers ART CheckJNI Modified-UTF-8 aborts.
    std::vector<jchar> utf8ToJchars(const std::string& utf8)
    {
        std::vector<jchar> out;
        out.reserve(utf8.size());
        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(utf8.data());
        const size_t len = utf8.size();
        size_t i = 0;

        while (i < len) {
            unsigned char b0 = bytes[i];
            if (b0 < 0x80) {
                out.push_back(static_cast<jchar>(b0));
                ++i;
                continue;
            }

            uint32_t cp = 0;
            size_t seqLen = 0;
            if (b0 >= 0xC2 && b0 <= 0xDF) {
                cp = b0 & 0x1Fu;
                seqLen = 2;
            } else if (b0 >= 0xE0 && b0 <= 0xEF) {
                cp = b0 & 0x0Fu;
                seqLen = 3;
            } else if (b0 >= 0xF0 && b0 <= 0xF4) {
                cp = b0 & 0x07u;
                seqLen = 4;
            } else {
                out.push_back(static_cast<jchar>(0xFFFD));
                ++i;
                continue;
            }

            if (i + seqLen > len) {
                out.push_back(static_cast<jchar>(0xFFFD));
                ++i;
                continue;
            }

            bool valid = true;
            for (size_t k = 1; k < seqLen; k++) {
                unsigned char bk = bytes[i + k];
                if ((bk & 0xC0u) != 0x80u) {
                    valid = false;
                    break;
                }
                cp = (cp << 6) | (bk & 0x3Fu);
            }

            if (!valid
                || (seqLen == 3 && cp < 0x800u)
                || (seqLen == 4 && cp < 0x10000u)
                || (cp >= 0xD800u && cp <= 0xDFFFu)
                || cp > 0x10FFFFu) {
                out.push_back(static_cast<jchar>(0xFFFD));
                ++i;
                continue;
            }

            if (cp <= 0xFFFFu) {
                out.push_back(static_cast<jchar>(cp));
            } else {
                uint32_t v = cp - 0x10000u;
                out.push_back(static_cast<jchar>(0xD800u + (v >> 10)));
                out.push_back(static_cast<jchar>(0xDC00u + (v & 0x3FFu)));
            }
            i += seqLen;
        }
        return out;
    }

} // namespace

// The activity's hang watchdog (MainActivity.java), on its own thread.
extern "C" JNIEXPORT jlong JNICALL Java_com_alexbatalov_fallout2ce_MainActivity_nativeWatchState(JNIEnv* env, jclass clazz)
{
    return (static_cast<jlong>(gFrames.load()) << 1) | gLoading.load();
}

extern "C" JNIEXPORT jstring JNICALL Java_com_alexbatalov_fallout2ce_MainActivity_nativeReportTexts(JNIEnv* env, jclass clazz)
{
    std::string texts;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        texts = gPlatformTexts;
    }
    std::vector<jchar> utf16 = utf8ToJchars(texts);
    static const jchar kEmpty = 0;
    return env->NewString(utf16.empty() ? &kEmpty : utf16.data(), static_cast<jsize>(utf16.size()));
}

// The watchdog closes the game: not a crash for the next start.
extern "C" JNIEXPORT void JNICALL Java_com_alexbatalov_fallout2ce_MainActivity_nativeClosing(JNIEnv* env, jclass clazz)
{
    remove(appFile(kRunningFile).c_str());
}
#endif

} // namespace fallout
