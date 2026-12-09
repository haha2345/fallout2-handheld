// The game's import on Android: ImportArchive for the app's Java side
// (os/android: com.alexbatalov.fallout2ce.NativeArchive). Exceptions of
// the Java callbacks (cancel, a failed write) stop the reading and go on to
// the Java caller.

#include <jni.h>

#include <string.h>

#include <algorithm>
#include <exception>
#include <new>

#include "import_archive.h"
#include "save_composition.h"

using fallout::ImportArchive;
using fallout::ImportArchiveError;

namespace {

// NewStringUTF wants modified UTF-8 and aborts ART on 4-byte UTF-8 or invalid
// byte sequences. Decode standard UTF-8 strictly to UTF-16 (replacing invalid
// bytes, surrogates, truncated sequences and > U+10FFFF with U+FFFD) and pass
// it to JNI NewString.
jstring newString(JNIEnv* env, const std::string& text)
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

void throwOutOfMemory(JNIEnv* env, const char* message)
{
    if (env->ExceptionCheck()) {
        return;
    }
    jclass oomClass = env->FindClass("java/lang/OutOfMemoryError");
    if (oomClass != nullptr) {
        env->ThrowNew(oomClass, message != nullptr ? message : "out of memory");
        env->DeleteLocalRef(oomClass);
    }
}

void throwIoException(JNIEnv* env, const std::string& message)
{
    if (env->ExceptionCheck()) {
        return;
    }
    jclass ioClass = env->FindClass("java/io/IOException");
    if (ioClass == nullptr) {
        return;
    }
    jmethodID constructor = env->GetMethodID(ioClass, "<init>", "(Ljava/lang/String;)V");
    if (constructor != nullptr) {
        jstring text = newString(env, message);
        if (text != nullptr && !env->ExceptionCheck()) {
            jobject exception = env->NewObject(ioClass, constructor, text);
            if (exception != nullptr) {
                env->Throw(static_cast<jthrowable>(exception));
                env->DeleteLocalRef(exception);
            }
        }
        if (text != nullptr) {
            env->DeleteLocalRef(text);
        }
    }
    env->DeleteLocalRef(ioClass);
}

void throwFailure(JNIEnv* env, ImportArchiveError error, const std::string& message)
{
    if (env->ExceptionCheck()) {
        return;
    }
    jclass failureClass = env->FindClass("com/alexbatalov/fallout2ce/NativeArchive$Failure");
    if (failureClass == nullptr) {
        return;
    }
    jmethodID constructor = env->GetMethodID(failureClass, "<init>", "(ILjava/lang/String;)V");
    if (constructor == nullptr) {
        env->DeleteLocalRef(failureClass);
        return;
    }
    jstring text = newString(env, message);
    if (text == nullptr || env->ExceptionCheck()) {
        if (text != nullptr) {
            env->DeleteLocalRef(text);
        }
        env->DeleteLocalRef(failureClass);
        return;
    }
    jobject failure = env->NewObject(failureClass, constructor, static_cast<jint>(error), text);
    env->DeleteLocalRef(text);
    env->DeleteLocalRef(failureClass);
    if (failure != nullptr) {
        env->Throw(static_cast<jthrowable>(failure));
        env->DeleteLocalRef(failure);
    }
}

ImportArchive* archiveOf(jlong handle)
{
    return reinterpret_cast<ImportArchive*>(static_cast<intptr_t>(handle));
}

class JavaSink final : public fallout::ImportArchiveSink {
public:
    JavaSink(JNIEnv* env, jobject sink, jbyteArray buffer)
        : _env(env)
        , _sink(sink)
        , _buffer(buffer)
        , _bufferSize(static_cast<size_t>(env->GetArrayLength(buffer)))
    {
        jclass sinkClass = env->GetObjectClass(sink);
        if (sinkClass != nullptr) {
            _begin = env->GetMethodID(sinkClass, "begin", "(I)V");
            if (!env->ExceptionCheck()) {
                _data = env->GetMethodID(sinkClass, "data", "([BI)V");
            }
            if (!env->ExceptionCheck()) {
                _end = env->GetMethodID(sinkClass, "end", "(I)V");
            }
            env->DeleteLocalRef(sinkClass);
        }
    }

    bool valid() const { return _begin != nullptr && _data != nullptr && _end != nullptr && _bufferSize > 0; }

    bool begin(size_t index) override
    {
        _env->CallVoidMethod(_sink, _begin, static_cast<jint>(index));
        return !_env->ExceptionCheck();
    }

    bool data(const uint8_t* bytes, size_t size) override
    {
        while (size > 0) {
            size_t chunk = std::min(size, _bufferSize);
            _env->SetByteArrayRegion(_buffer, 0, static_cast<jsize>(chunk), reinterpret_cast<const jbyte*>(bytes));
            _env->CallVoidMethod(_sink, _data, _buffer, static_cast<jint>(chunk));
            if (_env->ExceptionCheck()) {
                return false;
            }
            bytes += chunk;
            size -= chunk;
        }
        return true;
    }

    bool end(size_t index) override
    {
        _env->CallVoidMethod(_sink, _end, static_cast<jint>(index));
        return !_env->ExceptionCheck();
    }

private:
    JNIEnv* _env;
    jobject _sink;
    jbyteArray _buffer;
    size_t _bufferSize;
    jmethodID _begin = nullptr;
    jmethodID _data = nullptr;
    jmethodID _end = nullptr;
};

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_alexbatalov_fallout2ce_NativeArchive_nativeOpen(JNIEnv* env, jclass, jint fd, jobject progress)
{
    try {
        jmethodID update = nullptr;
        if (progress != nullptr) {
            jclass progressClass = env->GetObjectClass(progress);
            if (progressClass == nullptr) {
                return 0;
            }
            update = env->GetMethodID(progressClass, "update", "(JJ)V");
            env->DeleteLocalRef(progressClass);
            if (update == nullptr) {
                return 0;
            }
        }

        fallout::ImportArchiveProgress callback = [env, progress, update](uint64_t done, uint64_t total) {
            if (progress == nullptr) {
                return true;
            }
            env->CallVoidMethod(progress, update, static_cast<jlong>(done), static_cast<jlong>(total));
            return !env->ExceptionCheck();
        };

        ImportArchiveError error;
        std::string message;
        std::unique_ptr<ImportArchive> archive = ImportArchive::open(fd, callback, &error, &message);
        if (archive == nullptr) {
            // A cancel's exception is already pending.
            throwFailure(env, error, message);
            return 0;
        }
        return static_cast<jlong>(reinterpret_cast<intptr_t>(archive.release()));
    } catch (const std::bad_alloc&) {
        throwOutOfMemory(env, "native archive out of memory");
        return 0;
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "native archive error");
        return 0;
    }
}

JNIEXPORT jobjectArray JNICALL Java_com_alexbatalov_fallout2ce_NativeArchive_nativePaths(JNIEnv* env, jclass, jlong handle)
{
    try {
        ImportArchive* archive = archiveOf(handle);
        if (archive == nullptr) {
            throwIoException(env, "closed");
            return nullptr;
        }
        const auto& entries = archive->entries();
        jclass stringClass = env->FindClass("java/lang/String");
        if (stringClass == nullptr) {
            return nullptr;
        }
        jobjectArray paths = env->NewObjectArray(static_cast<jsize>(entries.size()), stringClass, nullptr);
        env->DeleteLocalRef(stringClass);
        if (paths == nullptr) {
            return nullptr;
        }
        for (size_t index = 0; index < entries.size(); index++) {
            jstring path = newString(env, entries[index].path);
            if (path == nullptr) {
                env->DeleteLocalRef(paths);
                return nullptr;
            }
            env->SetObjectArrayElement(paths, static_cast<jsize>(index), path);
            env->DeleteLocalRef(path);
        }
        return paths;
    } catch (const std::bad_alloc&) {
        throwOutOfMemory(env, "native archive out of memory");
        return nullptr;
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "native archive error");
        return nullptr;
    }
}

JNIEXPORT jlongArray JNICALL Java_com_alexbatalov_fallout2ce_NativeArchive_nativeSizes(JNIEnv* env, jclass, jlong handle)
{
    try {
        ImportArchive* archive = archiveOf(handle);
        if (archive == nullptr) {
            throwIoException(env, "closed");
            return nullptr;
        }
        const auto& entries = archive->entries();
        std::vector<jlong> values;
        values.reserve(entries.size());
        for (const auto& entry : entries) {
            values.push_back(static_cast<jlong>(entry.size));
        }
        jlongArray sizes = env->NewLongArray(static_cast<jsize>(values.size()));
        if (sizes != nullptr && !values.empty()) {
            env->SetLongArrayRegion(sizes, 0, static_cast<jsize>(values.size()), values.data());
        }
        return sizes;
    } catch (const std::bad_alloc&) {
        throwOutOfMemory(env, "native archive out of memory");
        return nullptr;
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "native archive error");
        return nullptr;
    }
}

// Per entry: 1 - encrypted, 2 - its compression method isn't supported.
JNIEXPORT jintArray JNICALL Java_com_alexbatalov_fallout2ce_NativeArchive_nativeFlags(JNIEnv* env, jclass, jlong handle)
{
    try {
        ImportArchive* archive = archiveOf(handle);
        if (archive == nullptr) {
            throwIoException(env, "closed");
            return nullptr;
        }
        const auto& entries = archive->entries();
        std::vector<jint> values;
        values.reserve(entries.size());
        for (const auto& entry : entries) {
            values.push_back((entry.encrypted ? 1 : 0) | (entry.supported ? 0 : 2));
        }
        jintArray flags = env->NewIntArray(static_cast<jsize>(values.size()));
        if (flags != nullptr && !values.empty()) {
            env->SetIntArrayRegion(flags, 0, static_cast<jsize>(values.size()), values.data());
        }
        return flags;
    } catch (const std::bad_alloc&) {
        throwOutOfMemory(env, "native archive out of memory");
        return nullptr;
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "native archive error");
        return nullptr;
    }
}

JNIEXPORT void JNICALL Java_com_alexbatalov_fallout2ce_NativeArchive_nativeRead(JNIEnv* env, jclass, jlong handle, jintArray indices, jbyteArray buffer, jobject sink)
{
    try {
        ImportArchive* archive = archiveOf(handle);
        if (archive == nullptr) {
            throwIoException(env, "closed");
            return;
        }
        jsize count = env->GetArrayLength(indices);
        std::vector<jint> values(static_cast<size_t>(count));
        if (count > 0) {
            env->GetIntArrayRegion(indices, 0, count, values.data());
        }

        std::vector<size_t> wanted;
        wanted.reserve(values.size());
        for (jint value : values) {
            if (value < 0 || static_cast<size_t>(value) >= archive->entries().size()) {
                throwFailure(env, ImportArchiveError::kCorrupt, "no such entry");
                return;
            }
            wanted.push_back(static_cast<size_t>(value));
        }

        JavaSink javaSink(env, sink, buffer);
        if (!javaSink.valid()) {
            return;
        }
        if (!archive->read(wanted, javaSink)) {
            // The sink's exception, if it stopped the reading, goes on as is.
            throwFailure(env, archive->error(), archive->message());
        }
    } catch (const std::bad_alloc&) {
        throwOutOfMemory(env, "native archive out of memory");
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "native archive error");
    }
}

JNIEXPORT void JNICALL Java_com_alexbatalov_fallout2ce_NativeArchive_nativeClose(JNIEnv* env, jclass, jlong handle)
{
    try {
        delete archiveOf(handle);
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "native archive close error");
    }
}

// A save made with [made] against the game made of [now]
// (save_composition.h): the level (SaveCompatibility), then each change as
// "kind<tab>name", one a line.
JNIEXPORT jstring JNICALL Java_com_alexbatalov_fallout2ce_SaveComposition_nativeCompare(JNIEnv* env, jclass, jstring made, jstring now)
{
    try {
        auto text = [env](jstring value) {
            std::string result;
            if (value != nullptr) {
                const char* chars = env->GetStringUTFChars(value, nullptr);
                if (chars != nullptr) {
                    result = chars;
                    env->ReleaseStringUTFChars(value, chars);
                }
            }
            return result;
        };

        std::vector<fallout::SaveCompatibilityChange> changes;
        fallout::SaveCompatibility level = fallout::saveCompositionCompare(text(made), text(now), &changes);
        std::string result = std::to_string(static_cast<int>(level));
        for (const auto& change : changes) {
            result += "\n" + std::to_string(static_cast<int>(change.kind)) + "\t" + change.name;
        }
        return newString(env, result);
    } catch (const std::bad_alloc&) {
        throwOutOfMemory(env, "save comparison out of memory");
        return nullptr;
    } catch (const std::exception& e) {
        throwIoException(env, e.what() != nullptr ? e.what() : "save comparison error");
        return nullptr;
    }
}

} // extern "C"
