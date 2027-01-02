#ifndef PREVIEW_PNG_FAST_H_
#define PREVIEW_PNG_FAST_H_

#include <vector>

#include <lodepng.h>

namespace fallout {

// Fast deterministic RGBA8 preview PNG encoder.
// Avoids lodepng's default auto_convert palette/bit-depth exhaustive search,
// 5-filter per-row heuristics, and lazy matching: takes tens of ms instead of
// 1-3s on handheld ARM while producing standard lossless RGBA8 PNG bytes.
inline bool previewPngEncodeFast(const std::vector<unsigned char>& rgba, unsigned width, unsigned height, std::vector<unsigned char>& out)
{
    if (width == 0 || height == 0 || rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) {
        return false;
    }

    lodepng::State state;
    state.encoder.auto_convert = 0;
    state.info_png.color.colortype = LCT_RGBA;
    state.info_png.color.bitdepth = 8;
    state.info_raw.colortype = LCT_RGBA;
    state.info_raw.bitdepth = 8;
    state.encoder.filter_palette_zero = 0;
    state.encoder.filter_strategy = LFS_ZERO;
    state.encoder.zlibsettings.btype = 1; // fixed Huffman: no tree construction per block
    state.encoder.zlibsettings.use_lz77 = 1;
    state.encoder.zlibsettings.lazymatching = 0;
    state.encoder.zlibsettings.nicematch = 8;
    return lodepng::encode(out, rgba, width, height, state) == 0;
}

} // namespace fallout

#endif // PREVIEW_PNG_FAST_H_
