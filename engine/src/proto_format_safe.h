#ifndef FALLOUT_PROTO_FORMAT_SAFE_H_
#define FALLOUT_PROTO_FORMAT_SAFE_H_

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace fallout {

struct ProtoFormatArg {
    enum class Kind {
        Int,
        Str,
    };

    Kind kind = Kind::Int;
    int intVal = 0;
    const char* strVal = nullptr;

    static ProtoFormatArg makeInt(int value)
    {
        ProtoFormatArg arg;
        arg.kind = Kind::Int;
        arg.intVal = value;
        return arg;
    }

    static ProtoFormatArg makeStr(const char* value)
    {
        ProtoFormatArg arg;
        arg.kind = Kind::Str;
        arg.strVal = value != nullptr ? value : "";
        return arg;
    }
};

// Type-safe formatter for localized Fallout message templates (e.g. proto.msg).
// Consumes integer (%d/%i/%u/%x/%X) and string (%s) arguments from separate
// typed cursors so reordered or truncated translations can never pass an integer
// where snprintf expects a const char* pointer.
inline size_t formatLocalizedMessageSafe(
    char* dst,
    size_t dstSize,
    const char* fmt,
    const ProtoFormatArg* args,
    size_t argCount)
{
    if (dst == nullptr || dstSize == 0) {
        return 0;
    }
    dst[0] = '\0';
    if (fmt == nullptr) {
        return 0;
    }

    const size_t maxOut = dstSize - 1;
    size_t out = 0;
    size_t nextIntIdx = 0;
    size_t nextStrIdx = 0;

    auto appendBytes = [&](const char* data, size_t len) {
        if (data == nullptr || len == 0 || out >= maxOut) {
            return;
        }
        size_t avail = maxOut - out;
        size_t copyLen = len < avail ? len : avail;
        memcpy(dst + out, data, copyLen);
        out += copyLen;
        dst[out] = '\0';
    };

    auto appendChar = [&](char ch) {
        if (out < maxOut) {
            dst[out++] = ch;
            dst[out] = '\0';
        }
    };

    auto consumeArg = [&](ProtoFormatArg::Kind kind, size_t& cursor) -> const ProtoFormatArg* {
        if (args == nullptr) {
            return nullptr;
        }
        while (cursor < argCount) {
            const size_t idx = cursor++;
            if (args[idx].kind == kind) {
                return &args[idx];
            }
        }
        return nullptr;
    };

    const char* p = fmt;
    while (*p != '\0' && out < maxOut) {
        if (*p != '%') {
            appendChar(*p++);
            continue;
        }

        const char* specStart = p++;
        if (*p == '\0') {
            appendChar('%');
            break;
        }
        if (*p == '%') {
            appendChar('%');
            p++;
            continue;
        }

        // Parse optional flags: '-', '+', ' ', '#', '0'.
        while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0') {
            p++;
        }
        // Parse optional width digits.
        while (*p >= '0' && *p <= '9') {
            p++;
        }
        // Parse optional precision digits.
        if (*p == '.') {
            p++;
            while (*p >= '0' && *p <= '9') {
                p++;
            }
        }
        // Parse optional length modifiers: 'l', 'h', 'z'.
        while (*p == 'l' || *p == 'h' || *p == 'z') {
            p++;
        }

        const char conv = *p;
        if (conv == '\0') {
            appendBytes(specStart, static_cast<size_t>(p - specStart));
            break;
        }

        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' || conv == 'X') {
            const ProtoFormatArg* arg = consumeArg(ProtoFormatArg::Kind::Int, nextIntIdx);
            const size_t specLen = static_cast<size_t>((p - specStart) + 1);
            if (arg != nullptr && specLen < 32) {
                char specBuf[32];
                memcpy(specBuf, specStart, specLen);
                specBuf[specLen] = '\0';
                char tmp[64];
                int written = snprintf(tmp, sizeof(tmp), specBuf, arg->intVal);
                if (written > 0) {
                    size_t tmpLen = static_cast<size_t>(written);
                    if (tmpLen >= sizeof(tmp)) {
                        tmpLen = sizeof(tmp) - 1;
                    }
                    appendBytes(tmp, tmpLen);
                }
            }
            p++;
            continue;
        }

        if (conv == 's') {
            const ProtoFormatArg* arg = consumeArg(ProtoFormatArg::Kind::Str, nextStrIdx);
            if (arg != nullptr && arg->strVal != nullptr) {
                appendBytes(arg->strVal, strlen(arg->strVal));
            }
            p++;
            continue;
        }

        // Unsupported/untrusted specifier (e.g. %n, %p, %f, stray %): emit verbatim.
        appendBytes(specStart, static_cast<size_t>((p - specStart) + 1));
        p++;
    }

    dst[out] = '\0';
    return out;
}

inline size_t formatProtoMsg(
    char* dst,
    size_t dstSize,
    const char* fmt,
    std::initializer_list<ProtoFormatArg> args)
{
    return formatLocalizedMessageSafe(dst, dstSize, fmt, args.begin(), args.size());
}

} // namespace fallout

#endif /* FALLOUT_PROTO_FORMAT_SAFE_H_ */
