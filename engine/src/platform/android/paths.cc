#include "paths.h"

#include <jni.h>
#include <stdint.h>

#include <SDL.h>

#include <string>

namespace fallout {

namespace {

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

    // GetStringUTFChars returns modified UTF-8 (supplementary code points are
    // encoded as surrogate pairs). Read UTF-16 via GetStringChars and encode
    // standard UTF-8 cleanly.
    std::string jstringToUtf8(JNIEnv* env, jstring value)
    {
        std::string result;
        const jchar* chars = env->GetStringChars(value, nullptr);
        if (chars == nullptr) {
            return result;
        }
        jsize length = env->GetStringLength(value);
        result.reserve(static_cast<size_t>(length));
        for (jsize index = 0; index < length; index++) {
            unsigned int cp = chars[index];
            if (cp >= 0xD800 && cp <= 0xDBFF && index + 1 < length
                && chars[index + 1] >= 0xDC00 && chars[index + 1] <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (chars[++index] - 0xDC00);
            } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                cp = 0xFFFD;
            }
            if (cp < 0x80) {
                result += static_cast<char>(cp);
            } else if (cp < 0x800) {
                result += static_cast<char>(0xC0 | (cp >> 6));
                result += static_cast<char>(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                result += static_cast<char>(0xE0 | (cp >> 12));
                result += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                result += static_cast<char>(0x80 | (cp & 0x3F));
            } else {
                result += static_cast<char>(0xF0 | (cp >> 18));
                result += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                result += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                result += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }
        env->ReleaseStringChars(value, chars);
        return result;
    }

    // MainActivity's [method]: a path, or empty.
    std::string activityPath(const char* method)
    {
        std::string result;
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
        if (env == nullptr || activity == nullptr) {
            return result;
        }
        jclass activityClass = env->GetObjectClass(activity);
        jmethodID methodId = activityClass != nullptr ? env->GetMethodID(activityClass, method, "()Ljava/lang/String;") : nullptr;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            methodId = nullptr;
        }
        jstring value = methodId != nullptr ? static_cast<jstring>(env->CallObjectMethod(activity, methodId)) : nullptr;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (value != nullptr) {
                env->DeleteLocalRef(value);
                value = nullptr;
            }
        }
        if (value != nullptr) {
            result = jstringToUtf8(env, value);
            env->DeleteLocalRef(value);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (activityClass != nullptr) {
            env->DeleteLocalRef(activityClass);
        }
        env->DeleteLocalRef(activity);
        return result;
    }

    // The app's answer, else [fallback] (an app without games' folders).
    std::string pathOr(const char* method, const char* fallback)
    {
        std::string path = activityPath(method);
        if (path.empty() && fallback != nullptr) {
            path = fallback;
        }
        return path;
    }

} // namespace

const std::string& androidGameFolder()
{
    static const std::string path = pathOr("gameFolder", SDL_AndroidGetExternalStoragePath());
    return path;
}

const std::string& androidGameDataFolder()
{
    static const std::string path = pathOr("gameDataFolder", SDL_AndroidGetInternalStoragePath());
    return path;
}

std::string androidAppFile(const char* name)
{
    const char* folder = SDL_AndroidGetExternalStoragePath();
    if (folder == nullptr || folder[0] == '\0') {
        folder = SDL_AndroidGetInternalStoragePath();
    }
    if (folder == nullptr || folder[0] == '\0') {
        return name;
    }
    return std::string(folder) + "/" + name;
}

std::string androidInternalAppFile(const char* name)
{
    const char* folder = SDL_AndroidGetInternalStoragePath();
    if (folder == nullptr || folder[0] == '\0') {
        return std::string();
    }
    return std::string(folder) + "/" + name;
}

const std::string& androidLogsFolder()
{
    static const std::string path = []() {
        std::string p = activityPath("logsFolder");
        if (p.empty()) {
            const char* ext = SDL_AndroidGetExternalStoragePath();
            if (ext != nullptr) {
                p = std::string(ext) + "/logs";
            }
        }
        return p;
    }();
    return path;
}

const std::string& androidPublicLogsFolder()
{
    static const std::string path = activityPath("publicLogsFolder");
    return path;
}

void androidShareLogs(const std::string& reportText)
{
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (env == nullptr || activity == nullptr) {
        return;
    }
    jclass activityClass = env->GetObjectClass(activity);
    jmethodID methodId = activityClass != nullptr ? env->GetMethodID(activityClass, "shareLogs", "(Ljava/lang/String;)V") : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        methodId = nullptr;
    }
    if (methodId != nullptr) {
        jstring value = newJniString(env, reportText);
        if (value != nullptr && !env->ExceptionCheck()) {
            env->CallVoidMethod(activity, methodId, value);
        }
        if (value != nullptr) {
            env->DeleteLocalRef(value);
        }
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (activityClass != nullptr) {
        env->DeleteLocalRef(activityClass);
    }
    env->DeleteLocalRef(activity);
}

} // namespace fallout
