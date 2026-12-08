// The default dialog buttons must use the game's Chinese translations rather
// than English literals when the game has no DBOX.MSG translation.

#include <stdio.h>
#include <stdlib.h>

#include <fstream>
#include <iterator>
#include <string>

#include "cjk_charset.h"

using namespace fallout;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition);  \
            exit(EXIT_FAILURE);                                             \
        }                                                                   \
    } while (false)

namespace {

std::string readFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

std::string messageText(const std::string& messages, int id)
{
    const std::string prefix = "{" + std::to_string(id) + "}{}{";
    const size_t start = messages.find(prefix);
    if (start == std::string::npos) {
        return {};
    }
    const size_t textStart = start + prefix.size();
    const size_t end = messages.find('}', textStart);
    return end == std::string::npos ? std::string() : messages.substr(textStart, end - textStart);
}

} // namespace

int main(int argc, char** argv)
{
    CHECK(argc == 4);

    const std::string source = readFile(argv[1]);
    CHECK(source.find("muiText(yesNo ? 1180 : 123") != std::string::npos);
    CHECK(source.find("muiText(1181, \"NO\")") != std::string::npos);

    const std::string traditional = readFile(argv[2]);
    CHECK(cjkDecodeString(messageText(traditional, 1180).c_str(), CjkEncoding::Big5) == U"是");
    CHECK(cjkDecodeString(messageText(traditional, 1181).c_str(), CjkEncoding::Big5) == U"否");

    const std::string simplified = readFile(argv[3]);
    CHECK(cjkDecodeString(messageText(simplified, 1180).c_str(), CjkEncoding::Gbk) == U"是");
    CHECK(cjkDecodeString(messageText(simplified, 1181).c_str(), CjkEncoding::Gbk) == U"否");

    printf("chinese_ui_localization_test: ok\n");
    return 0;
}
