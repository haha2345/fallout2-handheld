#include "app_update.h"

#include "debug.h"
#include "dev_autotest.h"
#include "game.h"
#include "mui.h"
#include "mui_notify.h"
#include "settings.h"

#include <SDL.h>

#ifdef __ANDROID__
#include <jni.h>
#include <stdint.h>
#endif

namespace fallout {

namespace {

    constexpr unsigned int kSnapshotTtlMs = 100;
    constexpr unsigned int kBackgroundNoticeIntervalMs = 500;

    AppUpdateState gTestState = AppUpdateState::Idle;
    AppUpdateError gTestError = AppUpdateError::Download;
    std::string gTestTag;
    bool gTestReady = false;
    bool gTestActive = false;
    int gTestInstalls = 0;
    long long gTestDone = 28 * 1024 * 1024 * 4 / 10;
    long long gTestTotal = 28 * 1024 * 1024;
    long long gTestSpeedBps = 2516582; // ~2.4 MB/s
    AppUpdateRoute gTestRoute = AppUpdateRoute::DomesticMirror;

    AppUpdateState gLastNoticeState = AppUpdateState::Idle;
    unsigned int gLastNoticeTickMs = 0;
    bool gNoticeInitialized = false;

#ifdef __ANDROID__
    struct CachedUpdateMethods {
        jclass activityClass = nullptr;
        jmethodID configure = nullptr;
        jmethodID check = nullptr;
        jmethodID download = nullptr;
        jmethodID pause = nullptr;
        jmethodID cancel = nullptr;
        jmethodID del = nullptr;
        jmethodID install = nullptr;
        jmethodID setActive = nullptr;
        jmethodID snapshot = nullptr;
        jmethodID getString = nullptr;
    };

    struct UpdateSnapshotCache {
        bool valid = false;
        unsigned int lastRefreshMs = 0;
        AppUpdateState state = AppUpdateState::Unsupported;
        AppUpdateError error = AppUpdateError::None;
        bool ready = false;
        long long done = 0;
        long long total = 0;
        long long speedBps = 0;
        AppUpdateRoute route = AppUpdateRoute::None;

        bool stringsValid = false;
        AppUpdateState stringState = AppUpdateState::Unsupported;
        std::string tag;
        std::string notes;
        std::string errorDetail;
    };

    CachedUpdateMethods gMethods;
    UpdateSnapshotCache gCache;
    bool gRepoConfigured = false;
    std::string gConfiguredRepo;

    void invalidateCache()
    {
        gCache.valid = false;
        gCache.stringsValid = false;
    }

    // Decode standard UTF-8 strictly to UTF-16 (replacing invalid bytes,
    // surrogates, truncated sequences and > U+10FFFF with U+FFFD) so JNI
    // NewString never aborts ART on 4-byte UTF-8 or raw non-UTF-8 bytes.
    jstring newJniString(JNIEnv* env, const std::string& text)
    {
        std::u16string utf16;
        utf16.reserve(text.size());
        size_t index = 0;
        const size_t size = text.size();
        while (index < size) {
            uint8_t b0 = static_cast<uint8_t>(text[index]);
            if (b0 < 0x80) {
                utf16.push_back(static_cast<char16_t>(b0));
                index++;
                continue;
            }
            uint32_t code = 0xFFFD;
            size_t length = 1;
            if (b0 >= 0xC2 && b0 <= 0xDF) {
                if (index + 1 < size) {
                    uint8_t b1 = static_cast<uint8_t>(text[index + 1]);
                    if ((b1 & 0xC0) == 0x80) {
                        code = (static_cast<uint32_t>(b0 & 0x1F) << 6) | (b1 & 0x3F);
                        length = 2;
                    }
                }
            } else if (b0 >= 0xE0 && b0 <= 0xEF) {
                if (index + 2 < size) {
                    uint8_t b1 = static_cast<uint8_t>(text[index + 1]);
                    uint8_t b2 = static_cast<uint8_t>(text[index + 2]);
                    bool validB1 = (b1 & 0xC0) == 0x80
                        && !(b0 == 0xE0 && b1 < 0xA0)
                        && !(b0 == 0xED && b1 >= 0xA0);
                    if (validB1 && (b2 & 0xC0) == 0x80) {
                        code = (static_cast<uint32_t>(b0 & 0x0F) << 12)
                            | (static_cast<uint32_t>(b1 & 0x3F) << 6)
                            | (b2 & 0x3F);
                        length = 3;
                    }
                }
            } else if (b0 >= 0xF0 && b0 <= 0xF4) {
                if (index + 3 < size) {
                    uint8_t b1 = static_cast<uint8_t>(text[index + 1]);
                    uint8_t b2 = static_cast<uint8_t>(text[index + 2]);
                    uint8_t b3 = static_cast<uint8_t>(text[index + 3]);
                    bool validB1 = (b1 & 0xC0) == 0x80
                        && !(b0 == 0xF0 && b1 < 0x90)
                        && !(b0 == 0xF4 && b1 > 0x8F);
                    if (validB1 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
                        code = (static_cast<uint32_t>(b0 & 0x07) << 18)
                            | (static_cast<uint32_t>(b1 & 0x3F) << 12)
                            | (static_cast<uint32_t>(b2 & 0x3F) << 6)
                            | (b3 & 0x3F);
                        length = 4;
                    }
                }
            }
            index += length;

            if (code >= 0x10000 && code <= 0x10FFFF) {
                code -= 0x10000;
                utf16.push_back(static_cast<char16_t>(0xD800 + (code >> 10)));
                utf16.push_back(static_cast<char16_t>(0xDC00 + (code & 0x3FF)));
            } else {
                utf16.push_back(static_cast<char16_t>(code));
            }
        }
        return env->NewString(reinterpret_cast<const jchar*>(utf16.data()), static_cast<jsize>(utf16.size()));
    }

    bool clearIfException(JNIEnv* env)
    {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionClear();
        debugPrint("Update: Java bridge failed\n");
        return true;
    }

    jmethodID lookupMethod(JNIEnv* env, jclass type, const char* name, const char* signature)
    {
        jmethodID result = env->GetStaticMethodID(type, name, signature);
        return clearIfException(env) ? nullptr : result;
    }

    JNIEnv* ensureBridge()
    {
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        if (env == nullptr) return nullptr;

        if (gMethods.activityClass == nullptr) {
            jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
            if (activity == nullptr) return nullptr;
            jclass localClass = env->GetObjectClass(activity);
            env->DeleteLocalRef(activity);
            if (localClass == nullptr) return nullptr;
            gMethods.activityClass = static_cast<jclass>(env->NewGlobalRef(localClass));
            env->DeleteLocalRef(localClass);
            if (gMethods.activityClass == nullptr) return nullptr;

            gMethods.configure = lookupMethod(env, gMethods.activityClass, "updateConfigure", "(Ljava/lang/String;)V");
            gMethods.check = lookupMethod(env, gMethods.activityClass, "updateCheck", "(Z)V");
            gMethods.download = lookupMethod(env, gMethods.activityClass, "updateDownload", "()V");
            gMethods.pause = lookupMethod(env, gMethods.activityClass, "updatePause", "()V");
            gMethods.cancel = lookupMethod(env, gMethods.activityClass, "updateCancel", "()V");
            gMethods.del = lookupMethod(env, gMethods.activityClass, "updateDelete", "()V");
            gMethods.install = lookupMethod(env, gMethods.activityClass, "updateInstall", "()V");
            gMethods.setActive = lookupMethod(env, gMethods.activityClass, "updateSetActive", "(Z)V");
            gMethods.snapshot = lookupMethod(env, gMethods.activityClass, "updateSnapshot", "()[J");
            gMethods.getString = lookupMethod(env, gMethods.activityClass, "updateString", "(I)Ljava/lang/String;");
        }

        if (!gRepoConfigured || gConfiguredRepo != settings.debug.update_repo) {
            if (gMethods.configure != nullptr) {
                jstring value = newJniString(env, settings.debug.update_repo);
                if (value != nullptr && !clearIfException(env)) {
                    env->CallStaticVoidMethod(gMethods.activityClass, gMethods.configure, value);
                }
                if (value != nullptr) {
                    env->DeleteLocalRef(value);
                }
                if (value != nullptr && !clearIfException(env)) {
                    gConfiguredRepo = settings.debug.update_repo;
                    gRepoConfigured = true;
                    invalidateCache();
                }
            }
        }
        return env;
    }

    std::string readJniStringField(JNIEnv* env, int field)
    {
        if (env == nullptr || gMethods.activityClass == nullptr || gMethods.getString == nullptr) return {};
        jstring value = static_cast<jstring>(env->CallStaticObjectMethod(gMethods.activityClass, gMethods.getString, field));
        if (clearIfException(env) || value == nullptr) return {};
        const jchar* chars = env->GetStringChars(value, nullptr);
        std::string result;
        if (chars != nullptr) {
            jsize length = env->GetStringLength(value);
            for (jsize index = 0; index < length; index++) {
                unsigned int cp = chars[index];
                if (cp >= 0xD800 && cp <= 0xDBFF && index + 1 < length && chars[index + 1] >= 0xDC00 && chars[index + 1] <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (chars[++index] - 0xDC00);
                } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                    cp = 0xFFFD;
                }
                if (cp < 0x80)
                    result += static_cast<char>(cp);
                else if (cp < 0x800) {
                    result += static_cast<char>(0xC0 | (cp >> 6));
                    result += static_cast<char>(0x80 | (cp & 63));
                } else if (cp < 0x10000) {
                    result += static_cast<char>(0xE0 | (cp >> 12));
                    result += static_cast<char>(0x80 | ((cp >> 6) & 63));
                    result += static_cast<char>(0x80 | (cp & 63));
                } else {
                    result += static_cast<char>(0xF0 | (cp >> 18));
                    result += static_cast<char>(0x80 | ((cp >> 12) & 63));
                    result += static_cast<char>(0x80 | ((cp >> 6) & 63));
                    result += static_cast<char>(0x80 | (cp & 63));
                }
            }
            env->ReleaseStringChars(value, chars);
        }
        env->DeleteLocalRef(value);
        return result;
    }

    const UpdateSnapshotCache& refreshSnapshot(bool force = false)
    {
        unsigned int now = SDL_GetTicks();
        if (!force && gCache.valid && (now - gCache.lastRefreshMs) < kSnapshotTtlMs) {
            return gCache;
        }
        JNIEnv* env = ensureBridge();
        if (env == nullptr || gMethods.snapshot == nullptr) {
            gCache.valid = true;
            gCache.lastRefreshMs = now;
            return gCache;
        }
        jlongArray arr = static_cast<jlongArray>(env->CallStaticObjectMethod(gMethods.activityClass, gMethods.snapshot));
        if (!clearIfException(env) && arr != nullptr) {
            if (env->GetArrayLength(arr) >= 7) {
                jlong values[7] = { 0 };
                env->GetLongArrayRegion(arr, 0, 7, values);
                if (!clearIfException(env)) {
                    AppUpdateState newState = static_cast<AppUpdateState>(values[0]);
                    if (newState != gCache.stringState) {
                        gCache.stringsValid = false;
                    }
                    gCache.state = newState;
                    gCache.error = static_cast<AppUpdateError>(values[1]);
                    gCache.ready = values[2] != 0;
                    gCache.done = values[3];
                    gCache.total = values[4];
                    gCache.speedBps = values[5];
                    gCache.route = static_cast<AppUpdateRoute>(values[6]);
                }
            }
            env->DeleteLocalRef(arr);
        }
        gCache.valid = true;
        gCache.lastRefreshMs = now;
        return gCache;
    }

    void refreshStringsIfNeeded()
    {
        const UpdateSnapshotCache& snap = refreshSnapshot();
        if (gCache.stringsValid && gCache.stringState == snap.state) {
            return;
        }
        JNIEnv* env = ensureBridge();
        if (env == nullptr) return;
        gCache.tag = readJniStringField(env, 0);
        gCache.notes = readJniStringField(env, 2);
        gCache.errorDetail = readJniStringField(env, 3);
        gCache.stringState = snap.state;
        gCache.stringsValid = true;
    }

    void callVoid(jmethodID method)
    {
        JNIEnv* env = ensureBridge();
        if (env == nullptr || method == nullptr) return;
        env->CallStaticVoidMethod(gMethods.activityClass, method);
        clearIfException(env);
        invalidateCache();
    }

    void callBool(jmethodID method, bool value)
    {
        JNIEnv* env = ensureBridge();
        if (env == nullptr || method == nullptr) return;
        env->CallStaticVoidMethod(gMethods.activityClass, method, static_cast<jboolean>(value));
        clearIfException(env);
        invalidateCache();
    }
#endif

} // namespace

bool appUpdateShouldNotifyReady(AppUpdateState previous, AppUpdateState current, bool inGame)
{
    return inGame
        && previous == AppUpdateState::Downloading
        && current == AppUpdateState::Downloaded;
}

AppUpdateState appUpdateState()
{
    if (devAutotestIsEnabled()) return gTestState;
#ifdef __ANDROID__
    return refreshSnapshot().state;
#else
    return AppUpdateState::Unsupported;
#endif
}

AppUpdateError appUpdateError()
{
    if (devAutotestIsEnabled()) return gTestError;
#ifdef __ANDROID__
    return refreshSnapshot().error;
#else
    return AppUpdateError::None;
#endif
}

std::string appUpdateErrorDetail()
{
    if (devAutotestIsEnabled()) return gTestError == AppUpdateError::InvalidApk ? "download InvalidApkException: digest" : "installer status 1";
#ifdef __ANDROID__
    refreshStringsIfNeeded();
    return gCache.errorDetail;
#else
    return {};
#endif
}

std::string appUpdateTag()
{
    if (devAutotestIsEnabled()) return gTestTag;
#ifdef __ANDROID__
    refreshStringsIfNeeded();
    return gCache.tag;
#else
    return {};
#endif
}

std::string appUpdateNotes()
{
    if (devAutotestIsEnabled()) return "## What's new\n- Clearer touch controls and **settings**.\n- Updates from GitHub, with a verified APK.\n- Saves and game files stay in place.\n\nClose this window to continue playing.";
#ifdef __ANDROID__
    refreshStringsIfNeeded();
    return gCache.notes;
#else
    return {};
#endif
}

void appUpdateProgress(long long* done, long long* total)
{
    *done = *total = 0;
    if (devAutotestIsEnabled()) {
        *total = gTestTotal;
        *done = gTestReady ? *total : gTestDone;
        return;
    }
#ifdef __ANDROID__
    const UpdateSnapshotCache& snap = refreshSnapshot();
    *done = snap.done;
    *total = snap.total;
#endif
}

long long appUpdateSpeedBytesPerSec()
{
    if (devAutotestIsEnabled()) {
        return gTestState == AppUpdateState::Downloading ? gTestSpeedBps : 0;
    }
#ifdef __ANDROID__
    return refreshSnapshot().speedBps;
#else
    return 0;
#endif
}

AppUpdateRoute appUpdateRoute()
{
    if (devAutotestIsEnabled()) {
        return (gTestState == AppUpdateState::Downloading || gTestState == AppUpdateState::Paused)
            ? gTestRoute
            : AppUpdateRoute::None;
    }
#ifdef __ANDROID__
    return refreshSnapshot().route;
#else
    return AppUpdateRoute::None;
#endif
}

bool appUpdateReady()
{
    if (devAutotestIsEnabled()) return gTestReady;
#ifdef __ANDROID__
    return refreshSnapshot().ready;
#else
    return false;
#endif
}

bool appUpdateHasRelease()
{
    return !appUpdateTag().empty();
}

void appUpdateCheck(bool manual)
{
    if (devAutotestIsEnabled()) {
        if (manual) gTestState = gTestTag.empty() ? AppUpdateState::UpToDate : gTestReady ? AppUpdateState::Downloaded
                                                                                          : AppUpdateState::Available;
        return;
    }
#ifdef __ANDROID__
    callBool(gMethods.check, manual);
#endif
}

void appUpdateDownload()
{
    if (devAutotestIsEnabled()) {
        gTestState = AppUpdateState::Downloading;
        return;
    }
#ifdef __ANDROID__
    callVoid(gMethods.download);
#endif
}

void appUpdatePause()
{
    if (devAutotestIsEnabled()) {
        if (gTestState == AppUpdateState::Downloading) {
            gTestState = AppUpdateState::Paused;
        }
        return;
    }
#ifdef __ANDROID__
    callVoid(gMethods.pause);
#endif
}

void appUpdateInstall()
{
    if (gGameLoaded) return;
    if (devAutotestIsEnabled()) {
        if (gTestActive && gTestReady) {
            gTestState = AppUpdateState::Installing;
            gTestInstalls++;
        }
        return;
    }
#ifdef __ANDROID__
    callVoid(gMethods.install);
#endif
}

void appUpdateCancel()
{
    if (devAutotestIsEnabled()) {
        gTestState = AppUpdateState::Available;
        gTestDone = 0;
        return;
    }
#ifdef __ANDROID__
    callVoid(gMethods.cancel);
#endif
}

void appUpdateDelete()
{
    if (devAutotestIsEnabled()) {
        gTestReady = false;
        gTestDone = 0;
        gTestState = AppUpdateState::Available;
        return;
    }
#ifdef __ANDROID__
    callVoid(gMethods.del);
#endif
}

void appUpdateSetActive(bool active)
{
    active = active && !gGameLoaded;
    if (devAutotestIsEnabled()) {
        gTestActive = active;
        return;
    }
#ifdef __ANDROID__
    callBool(gMethods.setActive, active);
#endif
}

void appUpdateTickBackgroundNotice()
{
    unsigned int now = SDL_GetTicks();
    if (gNoticeInitialized && (now - gLastNoticeTickMs) < kBackgroundNoticeIntervalMs) {
        return;
    }
    gLastNoticeTickMs = now;
    AppUpdateState current = appUpdateState();
    if (!gNoticeInitialized) {
        gLastNoticeState = current;
        gNoticeInitialized = true;
        return;
    }
    if (appUpdateShouldNotifyReady(gLastNoticeState, current, gGameLoaded)) {
        muiNotify(muiText(1867, "Update downloaded in background. Save and return to the main menu to install."), MuiNoticeKind::Log);
    }
    gLastNoticeState = current;
}

void appUpdateTestState(AppUpdateState state, const char* tag, AppUpdateError error)
{
    if (!devAutotestIsEnabled()) return;
    gTestState = state;
    gTestError = error;
    gTestTag = tag != nullptr ? tag : "";
    gTestReady = state == AppUpdateState::Downloaded || state == AppUpdateState::Permission;
    if (gTestReady) {
        gTestDone = gTestTotal;
    } else if (state == AppUpdateState::Downloading || state == AppUpdateState::Paused) {
        gTestDone = gTestTotal * 4 / 10;
    } else if (state == AppUpdateState::Available || state == AppUpdateState::Idle) {
        gTestDone = 0;
    }
}

void appUpdateTestProgress(long long done, long long total, long long speedBytesPerSec, AppUpdateRoute route)
{
    if (!devAutotestIsEnabled()) return;
    gTestDone = done;
    gTestTotal = total;
    gTestSpeedBps = speedBytesPerSec;
    gTestRoute = route;
}

int appUpdateTestInstalls()
{
    return gTestInstalls;
}

} // namespace fallout
