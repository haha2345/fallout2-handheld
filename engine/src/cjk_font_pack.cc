#include "cjk_font_pack.h"

namespace fallout {

int cjkFontPackLoadFirst(const CjkFontPack* packs, size_t count, const CjkFontPackLoader& loader)
{
    if (packs == nullptr || !loader) {
        return -1;
    }

    for (size_t index = 0; index < count; index++) {
        if (loader(packs[index])) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

} // namespace fallout
