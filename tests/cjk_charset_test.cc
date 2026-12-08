// Traditional Chinese translations stay in Big5, as the original game does.
// The shared CJK decoder must preserve Big5 and GBK pairs and round-trip text
// through the mobile UI.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "cjk_charset.h"

using namespace fallout;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition);     \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (false)

namespace {

std::string bytes(std::initializer_list<unsigned char> values)
{
    std::string result;
    for (unsigned char value : values) {
        result.push_back(static_cast<char>(value));
    }
    return result;
}

} // namespace

int main()
{
    CHECK(cjkEncodingFromName("Big5") == CjkEncoding::Big5);
    CHECK(cjkEncodingFromName("CP950") == CjkEncoding::Big5);
    CHECK(cjkEncodingFromName("GBK") == CjkEncoding::Gbk);

    // "力量" in Big5.
    const std::string traditional = bytes({ 0xA4, 0x4F, 0xB6, 0x71 });
    CHECK(cjkDecodeString(traditional.c_str(), CjkEncoding::Big5) == U"力量");

    int length = 0;
    CHECK(cjkDecodeChar(traditional.c_str(), CjkEncoding::Big5, &length) == U'力');
    CHECK(length == 2);

    // Existing Simplified Chinese support must remain GBK.
    const std::string simplified = bytes({ 0xC1, 0xA6, 0xC1, 0xBF });
    CHECK(cjkDecodeString(simplified.c_str(), CjkEncoding::Gbk) == U"力量");

    CHECK(cjkEncodeString(U"力量", CjkEncoding::Big5) == traditional);
    CHECK(cjkEncodeString(U"力量", CjkEncoding::Gbk) == simplified);

    // A broken trailing lead byte must not read past the end of the string.
    const std::string broken = bytes({ 0xA4 });
    CHECK(cjkDecodeString(broken.c_str(), CjkEncoding::Big5) == U"\uFFFD");

    // 2-byte GBK sequences that happen to look like 2-byte UTF-8 ("讯息", "筛选")
    // must still decode as GBK rather than Latin/Cyrillic gibberish.
    const std::string gbkTwoByteCollision1 = bytes({ 0xD1, 0xB6, 0xCF, 0xA2 });
    const std::string gbkTwoByteCollision2 = bytes({ 0xC9, 0xB8, 0xD1, 0xA1 });
    CHECK(!cjkIsUtf8String(gbkTwoByteCollision1.c_str()));
    CHECK(!cjkIsUtf8String(gbkTwoByteCollision2.c_str()));
    CHECK(cjkDecodeString(gbkTwoByteCollision1.c_str(), CjkEncoding::Gbk) == U"讯息");
    CHECK(cjkDecodeString(gbkTwoByteCollision2.c_str(), CjkEncoding::Gbk) == U"筛选");

    // Pure UTF-8 strings (e.g. logs or UTF-8 mods) must be sniffed and decoded
    // accurately even when the configured codepage is GBK or Big5.
    const std::string utf8MixedDegree = "\xE4\xB8\xAD\xE6\x96\x87\xE6\x97\xA5\xE5\xBF\x97 37\xC2\xB0" "C";
    CHECK(cjkIsUtf8String(utf8MixedDegree.c_str()));
    CHECK(cjkDecodeString(utf8MixedDegree.c_str(), CjkEncoding::Gbk) == U"中文日志 37°C");
    CHECK(cjkDecodeString(utf8MixedDegree.c_str(), CjkEncoding::Big5) == U"中文日志 37°C");

    // Mixed GBK + UTF-8 within a single string must decode both segments cleanly.
    const std::string mixedGbkAndUtf8 = simplified + " \xE4\xB8\x96\xE7\x95\x8C";
    CHECK(!cjkIsUtf8String(mixedGbkAndUtf8.c_str()));
    CHECK(cjkDecodeString(mixedGbkAndUtf8.c_str(), CjkEncoding::Gbk) == U"力量 世界");

    printf("cjk_charset_test: ok\n");
    return 0;
}
