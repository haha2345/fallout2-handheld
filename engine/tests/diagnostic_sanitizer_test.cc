#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

#include "diagnostic_sanitizer.h"

using fallout::cleanDiagnosticLine;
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

    std::cout << "diagnostic_sanitizer_test: PASS\n";
    return 0;
}
