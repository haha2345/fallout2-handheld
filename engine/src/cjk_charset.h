#ifndef FALLOUT_CJK_CHARSET_H_
#define FALLOUT_CJK_CHARSET_H_

#include <string>

namespace fallout {

enum class CjkEncoding {
    Gbk,
    Big5,
    Utf8,
};

CjkEncoding cjkEncodingFromName(const char* name);
bool cjkIsUtf8String(const char* text);
int cjkCharLength(const char* text, CjkEncoding encoding);
char32_t cjkDecodeChar(const char* text, CjkEncoding encoding, int* length = nullptr);
std::u32string cjkDecodeString(const char* text, CjkEncoding encoding);
std::string cjkEncodeString(const std::u32string& text, CjkEncoding encoding);

} // namespace fallout

#endif /* FALLOUT_CJK_CHARSET_H_ */
