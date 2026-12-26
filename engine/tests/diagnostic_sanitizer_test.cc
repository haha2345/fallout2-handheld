#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "diagnostic_sanitizer.h"
#include "proto_format_safe.h"

using fallout::cleanDiagnosticLine;
using fallout::diagnosticStackHasAppFrames;
using fallout::formatProtoMsg;
using fallout::mergeCrashStacks;
using fallout::ProtoFormatArg;
using fallout::sanitizeUtf8LogTail;

int main()
{
    // 1. Hex opcodes and addresses MUST be preserved verbatim (regression test
    //    against the old cleanLine() bug that masked 0x8202 -> "…").
    {
        std::string in = "gl_k_goris_derobing.int: Undefined opcode 0x8202 at 0x78ae35f53c (so+0x1a2b3c)";
        std::string out = cleanDiagnosticLine(in, 320);
        assert(out == in);
        assert(out.find("0x8202") != std::string::npos);
        assert(out.find("0x78ae35f53c") != std::string::npos);
        assert(out.find("so+0x1a2b3c") != std::string::npos);
    }

    // 2. Control characters collapse to single spaces and trailing spaces trim.
    {
        std::string in = "Script:\tbad\x07\x01\nopcode 0x81cf   \r\n";
        std::string out = cleanDiagnosticLine(in, 320);
        assert(out == "Script: bad opcode 0x81cf");
    }

    // 3. UTF-8 CJK truncation never splits a multi-byte character.
    {
        std::string cjk = "脚本错误0x8202中文测试";
        for (size_t limit = 1; limit <= cjk.size() + 4; limit++) {
            std::string out = cleanDiagnosticLine(cjk, limit);
            assert(out.size() <= limit);
            // Validate output is strictly valid UTF-8.
            const unsigned char* b = reinterpret_cast<const unsigned char*>(out.data());
            size_t i = 0;
            while (i < out.size()) {
                size_t seq = fallout::diagnosticUtf8SeqLen(b, out.size(), i);
                assert(seq >= 1 && i + seq <= out.size());
                i += seq;
            }
        }
    }

    // 4. Invalid UTF-8 bytes are replaced with '?' without crashing.
    {
        std::string bad = "ok \xFF\xFE 0x8158 \xC0\xAF end";
        std::string out = cleanDiagnosticLine(bad, 320);
        assert(out.find("0x8158") != std::string::npos);
        assert(out.find("??") != std::string::npos);
        const unsigned char* b = reinterpret_cast<const unsigned char*>(out.data());
        for (size_t i = 0; i < out.size();) {
            size_t seq = fallout::diagnosticUtf8SeqLen(b, out.size(), i);
            assert(seq >= 1);
            i += seq;
        }
    }

    // 5. Log tail sanitizer drops leading continuation bytes when skippedHead=true,
    //    strips '\r', keeps '\n' and hex values.
    {
        std::string raw = "\x80\xBFSignal: SIGSEGV\r\nStack #0: 0x78ae35f53c\r\n\xe4\xb8\xad\xe6\x96\x87\n";
        std::string out = sanitizeUtf8LogTail(raw.data(), raw.size(), true);
        assert(out == "Signal: SIGSEGV\nStack #0: 0x78ae35f53c\n中文\n");
    }

    // 6. Type-safe localized proto.msg formatter (P0-1 regression: #F2-261225-4EF4BC).
    {
        char buf[260];
        // English #535 + #547 order: Int, Int, Str, Int, Int, Str.
        formatProtoMsg(buf, sizeof(buf), "He has %d/%d hps and is wielding a %s with %d/%d shots of %s.", {
            ProtoFormatArg::makeInt(30),
            ProtoFormatArg::makeInt(45),
            ProtoFormatArg::makeStr("10mm Pistol"),
            ProtoFormatArg::makeInt(12),
            ProtoFormatArg::makeInt(12),
            ProtoFormatArg::makeStr("10mm JHP"),
        });
        assert(std::string(buf) == "He has 30/45 hps and is wielding a 10mm Pistol with 12/12 shots of 10mm JHP.");

        // Reordered Traditional Chinese template where %d/%d precedes %s (previously SIGSEGV fault=0xc).
        formatProtoMsg(buf, sizeof(buf), "他有 %d/%d 生命值，裝填 %d/%d 發，使用 %s（%s）", {
            ProtoFormatArg::makeInt(30),
            ProtoFormatArg::makeInt(45),
            ProtoFormatArg::makeStr("10mm 手槍"),
            ProtoFormatArg::makeInt(12),
            ProtoFormatArg::makeInt(12),
            ProtoFormatArg::makeStr("10mm 空尖彈"),
        });
        assert(std::string(buf) == "他有 30/45 生命值，裝填 12/12 發，使用 10mm 手槍（10mm 空尖彈）");

        // Extra specifiers, nullptr string, literal %%, trailing %, and tight truncation.
        formatProtoMsg(buf, sizeof(buf), "100%% %s %d/%d %s %d %", {
            ProtoFormatArg::makeStr(nullptr),
            ProtoFormatArg::makeInt(7),
        });
        assert(std::string(buf) == "100%  7/   %");

        char tiny[8];
        formatProtoMsg(tiny, sizeof(tiny), "Hello %s!", {
            ProtoFormatArg::makeStr("Wasteland"),
        });
        assert(std::string(tiny) == "Hello W");

        // Null format string writes empty string cleanly.
        formatProtoMsg(buf, sizeof(buf), nullptr, {});
        assert(std::string(buf).empty());
    }

    // 7. Crash stack app-frame detection & Tombstone merge (P1-3 regression: #F2-261223-A78D17).
    {
        std::vector<std::string> headerOnly = {
            "Lib base: 0x76f0f2b000 (libfallout2-ce.so)",
            "Signal: SIGSEGV (11), si_code=1, fault=0x778013bfe0",
        };
        assert(!diagnosticStackHasAppFrames(headerOnly));

        std::vector<std::string> handlerOnly = {
            "Lib base: 0x7c76856000 (libfallout2-ce.so)",
            "Stack #0: 0x7c76d81bcc (so+0x52bbcc)",
            "Stack #1: 0x7c76d816d4 (so+0x52b6d4)",
            "Stack #2: 0x7e8dfb1874",
        };
        assert(!diagnosticStackHasAppFrames(handlerOnly));

        std::vector<std::string> withAppFrame = {
            "Lib base: 0x70beb75000 (libfallout2-ce.so)",
            "Stack #0: 0x70bf0a0bcc (so+0x52bbcc)",
            "Stack #1: 0x70bf0a06d4 (so+0x52b6d4)",
            "Stack #9: 0x70bee84834 (so+0x30f834)",
        };
        assert(diagnosticStackHasAppFrames(withAppFrame));

        std::vector<std::string> tombstone = {
            "Signal: SIGSEGV (11), si_code=1, fault=0x778013bfe0",
            "Stack abc123: +0x30f834 libc.so+0x5e0f0",
        };
        std::vector<std::string> merged = mergeCrashStacks(headerOnly, tombstone);
        assert(merged.size() == 4);
        assert(merged[0] == headerOnly[0]);
        assert(merged[1] == headerOnly[1]);
        assert(merged[2] == "--- Android Tombstone ---");
        assert(merged[3] == tombstone[1]);
    }

    std::cout << "diagnostic_sanitizer_test: PASS\n";
    return 0;
}
