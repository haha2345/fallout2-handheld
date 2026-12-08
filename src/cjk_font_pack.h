#ifndef FALLOUT_CJK_FONT_PACK_H_
#define FALLOUT_CJK_FONT_PACK_H_

#include <stddef.h>

#include <functional>

namespace fallout {

struct CjkFontPack {
    const char* configPath;
    const char* fontDir;
    bool builtIn;
};

using CjkFontPackLoader = std::function<bool(const CjkFontPack& pack)>;

// Tries [packs] in order until one reports that it loaded at least one usable
// font. Returns its index, or -1 when every pack failed.
int cjkFontPackLoadFirst(const CjkFontPack* packs, size_t count, const CjkFontPackLoader& loader);

} // namespace fallout

#endif /* FALLOUT_CJK_FONT_PACK_H_ */
