#include "preview_png_fast.h"

#include <lodepng.h>

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <vector>

int main()
{
    using namespace fallout;

    int failures = 0;
    // Build a palette-friendly 64x32 RGBA image (only 4 gray shades): default
    // lodepng auto_convert would convert it to palette/grayscale color type.
    const unsigned w = 64, h = 32;
    std::vector<unsigned char> rgba(w * h * 4, 255);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        unsigned char g = static_cast<unsigned char>((i % 4) * 85);
        rgba[i * 4 + 0] = g;
        rgba[i * 4 + 1] = g;
        rgba[i * 4 + 2] = g;
        rgba[i * 4 + 3] = 255;
    }

    std::vector<unsigned char> out;
    if (!previewPngEncodeFast(rgba, w, h, out)) {
        fprintf(stderr, "preview_png_fast_test: encode returned false\n");
        ++failures;
    }

    if (out.size() >= 29) {
        // Signature check
        const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
        if (memcmp(out.data(), sig, 8) != 0) {
            fprintf(stderr, "preview_png_fast_test: invalid PNG signature\n");
            ++failures;
        }
        // IHDR: width (16..19), height (20..23), bitdepth (24), color type (25)
        if (out[24] != 8) {
            fprintf(stderr, "preview_png_fast_test: expected 8-bit depth, got %u\n", (unsigned)out[24]);
            ++failures;
        }
        if (out[25] != 6) { // 6 = RGBA truecolor
            fprintf(stderr, "preview_png_fast_test: expected RGBA color type 6, got %u\n", (unsigned)out[25]);
            ++failures;
        }
    }

    // Lossless round-trip: decoded RGBA must equal original pixel-for-pixel.
    std::vector<unsigned char> decoded;
    unsigned dw = 0, dh = 0;
    unsigned err = lodepng::decode(decoded, dw, dh, out, LCT_RGBA, 8);
    if (err != 0) {
        fprintf(stderr, "preview_png_fast_test: decode failed err=%u\n", err);
        ++failures;
    } else if (dw != w || dh != h || decoded != rgba) {
        fprintf(stderr, "preview_png_fast_test: decoded pixels do not match input (w=%u h=%u)\n", dw, dh);
        ++failures;
    }

    // Invalid input guards
    std::vector<unsigned char> dummy;
    if (previewPngEncodeFast(rgba, 0, h, dummy) || previewPngEncodeFast(rgba, w, 0, dummy)) {
        fprintf(stderr, "preview_png_fast_test: zero dimension not rejected\n");
        ++failures;
    }
    std::vector<unsigned char> badSize(10, 0);
    if (previewPngEncodeFast(badSize, w, h, dummy)) {
        fprintf(stderr, "preview_png_fast_test: mismatched buffer size not rejected\n");
        ++failures;
    }

    if (failures != 0) {
        fprintf(stderr, "preview_png_fast_test: %d check(s) FAILED\n", failures);
        return EXIT_FAILURE;
    }
    printf("preview_png_fast_test: ok\n");
    return EXIT_SUCCESS;
}
