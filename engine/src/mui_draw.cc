#include "mui_draw.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <tuple>

#include <string.h>

#include "art.h"
#include "chs_font_manager.h"
#include "color.h"
#include "db.h"
#include "debug.h"
#include "game_charset.h"
#include "mui_icons.h"
#include "settings.h"
#include "svga.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

namespace fallout {

namespace {

    // Fonts shipped in ce.dat: classic dialog font (Fallout Classic Dialog,
    // MIT, fonts/FalloutClassicDialog-LICENSE.txt), modern Latin font
    // (MiSans Latin Medium, Xiaomi MiSans Font License), and emphasis Latin
    // weight (MiSans Latin Demibold). Characters the classic one lacks come
    // from the modern one; CJK and fallback glyphs live in a separate gCjkFont.
    constexpr const char* kFontPaths[] = {
        "fonts\\FalloutClassicDialog.ttf",
        "fonts\\cjk\\MiSansLatin-Medium.ttf",
        "fonts\\cjk\\MiSansLatin-Demibold.ttf",
    };
    constexpr int kFontCount = sizeof(kFontPaths) / sizeof(kFontPaths[0]);
    constexpr int kClassicFont = 0;
    constexpr int kModernFont = 1;
    constexpr int kEmphasisFont = 2;
    constexpr const char* kFallbackCjkFontPath = "fonts\\cjk\\MiSans-Medium.ttf";

    constexpr int kDynamicAtlasSize = 1024;
    constexpr int kMaxDynamicAtlasPages = 8;
    constexpr int kDynamicGlyphPad = 1;

    // The classic font's glyphs at this much of a size in a Cyrillic game:
    // its Russian texts run 8% wider than PT Mono's (the UI's 11%), Latin
    // ones as wide (English, German, French, Polish: 0-2%), so it takes
    // about the same room (a bit less, chosen on the phone). The line stays
    // the size's.
    constexpr float kClassicCyrillicScale = 0.9f;

    // Glyph ranges packed into atlases: ASCII, Latin-1, Latin Extended-A,
    // Cyrillic, general punctuation, currency and letterlike symbols.
    struct GlyphRange {
        int first;
        int count;
    };

    constexpr GlyphRange kGlyphRanges[] = {
        { 0x20, 0x7F - 0x20 },
        { 0xA0, 0x180 - 0xA0 },
        { 0x400, 0x460 - 0x400 },
        { 0x490, 2 },
        { 0x2010, 0x2027 - 0x2010 + 1 },
        { 0x2030, 0x203A - 0x2030 + 1 },
        { 0x20AC, 1 },
        { 0x2116, 1 },
        { 0x2122, 1 },
        { 0x2212, 1 },
    };

    constexpr int kRangeCount = sizeof(kGlyphRanges) / sizeof(kGlyphRanges[0]);

    struct FontAtlas {
        SDL_Texture* texture = nullptr;
        int width = 0;
        int height = 0;
        std::vector<stbtt_packedchar> chars[kRangeCount];
        float ascent = 0.0f;
        float lineHeight = 0.0f;
    };

    SDL_Renderer* gRenderer = nullptr;

    struct Font {
        std::vector<unsigned char> data;
        stbtt_fontinfo info = {};
        bool loaded = false;
        bool failed = false;
    };

    struct DynamicAtlasPage {
        SDL_Texture* texture = nullptr;
        int cursorX = 0;
        int cursorY = 0;
        int rowHeight = 0;
        unsigned int lastUsedFrame = 0;
    };

    struct DynamicGlyph {
        int pageIndex = -1;
        SDL_Texture* texture = nullptr;
        int width = 0;
        int height = 0;
        int xOffset = 0;
        int yOffset = 0;
        float advance = 0.0f;
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 0.0f;
        float v1 = 0.0f;
    };

    Font gFonts[kFontCount];
    Font gCjkFont;
    bool gCjkLoadedFromChs = false;

    // `[touch] font` and CJK state the atlases are made with.
    int gFontChoice = 0;
    float gClassicScale = 1.0f;
    bool gLastChsActive = false;
    bool gLastCjkReady = false;

    // By pixel size.
    std::map<int, std::unique_ptr<FontAtlas>> gAtlases;
    std::vector<DynamicAtlasPage> gDynamicPages;
    std::map<std::pair<char32_t, int>, DynamicGlyph> gDynamicGlyphs;

    std::vector<SDL_Rect> gClipStack;

    struct ArtTexture {
        SDL_Texture* texture = nullptr;
        int width = 0;
        int height = 0;
        unsigned int paletteVersion = 0;
        // Art textures: `artCacheGeneration` when made.
        unsigned int artGeneration = 0;
        // The art isn't there (not looked up again).
        bool missing = false;
    };

    // By fid and frame.
    std::map<std::pair<int, int>, ArtTexture> gArtTextures;

    // Painted pictures by fid.
    // Named FRMs all have the same empty FID. Own the path in the key and
    // include its object type (relative interface path vs full asset path).
    std::map<std::tuple<int, int, std::string>, ArtTexture> gPictureTextures;

    // Line drawings (skilldex pictures) by fid.
    std::map<int, ArtTexture> gLineArtTextures;

    struct IndexedTexture {
        ArtTexture base;
        unsigned int version = 0;
    };
    std::map<std::string, IndexedTexture> gIndexedTextures;
    unsigned char gPalette[768];
    unsigned int gPaletteVersion = 0;
    unsigned int gPaletteCheckFrame = 0;
    unsigned int gFrame = 0;

    std::vector<SDL_Vertex> gVertices;

    float gLayerAlpha = 1.0f;

    // The scene fade (`muiSceneFadeBegin`).
    constexpr unsigned int kSceneFadeInMs = 250;
    float gSceneAlpha = 1.0f;
    float gSceneFrom = 1.0f;
    float gSceneTo = 1.0f;
    unsigned int gSceneStart = 0;
    unsigned int gSceneDuration = 0;
    // Black after a fade, waiting for something to fade in.
    bool gSceneWaiting = false;
    bool gSceneReleased = false;

    Uint8 layered(Uint8 alpha)
    {
        return static_cast<Uint8>(alpha * gLayerAlpha * gSceneAlpha);
    }

    void clearStaticAtlases()
    {
        for (auto& entry : gAtlases) {
            if (entry.second->texture != nullptr) {
                SDL_DestroyTexture(entry.second->texture);
            }
        }
        gAtlases.clear();
    }

    void clearDynamicAtlas()
    {
        for (DynamicAtlasPage& page : gDynamicPages) {
            if (page.texture != nullptr) {
                SDL_DestroyTexture(page.texture);
            }
        }
        gDynamicPages.clear();
        gDynamicGlyphs.clear();
    }

    Font* loadCjkFont()
    {
        bool chsActive = chsFontsActive();
        if (gCjkFont.loaded && gCjkLoadedFromChs == chsActive) {
            return &gCjkFont;
        }
        if (gCjkFont.loaded && gCjkLoadedFromChs != chsActive) {
            gCjkFont = Font {};
        }
        if (gCjkFont.failed && gCjkLoadedFromChs == chsActive) {
            return nullptr;
        }

        gCjkLoadedFromChs = chsActive;

        if (chsActive) {
            int size = 0;
            const unsigned char* data = chsFontData(&size);
            if (data != nullptr && size > 12) {
                gCjkFont.data.assign(data, data + size);
                int fontOffset = stbtt_GetFontOffsetForIndex(gCjkFont.data.data(), 0);
                if (fontOffset >= 0 && stbtt_InitFont(&gCjkFont.info, gCjkFont.data.data(), fontOffset)) {
                    gCjkFont.loaded = true;
                    gCjkFont.failed = false;
                    return &gCjkFont;
                }
                gCjkFont.data.clear();
            }
        }

        File* stream = fileOpen(kFallbackCjkFontPath, "rb");
        if (stream == nullptr) {
            debugPrint("MUI: can't open CJK font %s\n", kFallbackCjkFontPath);
            gCjkFont.failed = true;
            return nullptr;
        }

        int size = fileGetSize(stream);
        if (size <= 0) {
            fileClose(stream);
            gCjkFont.failed = true;
            return nullptr;
        }

        gCjkFont.data.resize(static_cast<size_t>(size));
        size_t read = fileRead(gCjkFont.data.data(), 1, static_cast<size_t>(size), stream);
        fileClose(stream);

        int cjkFontOffset = (static_cast<int>(read) == size && size > 12)
            ? stbtt_GetFontOffsetForIndex(gCjkFont.data.data(), 0)
            : -1;
        if (cjkFontOffset < 0 || !stbtt_InitFont(&gCjkFont.info, gCjkFont.data.data(), cjkFontOffset)) {
            debugPrint("MUI: can't read CJK font %s\n", kFallbackCjkFontPath);
            gCjkFont.data.clear();
            gCjkFont.failed = true;
            return nullptr;
        }

        gCjkFont.loaded = true;
        gCjkFont.failed = false;
        return &gCjkFont;
    }

    Font* loadFont(int index)
    {
        Font& font = gFonts[index];
        if (font.loaded) {
            return &font;
        }

        if (font.failed) {
            return nullptr;
        }

        const char* path = kFontPaths[index];
        File* stream = fileOpen(path, "rb");
        if (stream == nullptr) {
            debugPrint("MUI: can't open font %s\n", path);
            font.failed = true;
            return nullptr;
        }

        int size = fileGetSize(stream);
        if (size <= 0) {
            fileClose(stream);
            font.failed = true;
            return nullptr;
        }
        font.data.resize(static_cast<size_t>(size));
        size_t read = fileRead(font.data.data(), 1, static_cast<size_t>(size), stream);
        fileClose(stream);

        int fontOffset = (static_cast<int>(read) == size && size > 12)
            ? stbtt_GetFontOffsetForIndex(font.data.data(), 0)
            : -1;
        if (fontOffset < 0 || !stbtt_InitFont(&font.info, font.data.data(), fontOffset)) {
            debugPrint("MUI: can't read font %s\n", path);
            font.data.clear();
            font.failed = true;
            return nullptr;
        }

        font.loaded = true;
        return &font;
    }

    // The chosen Western font, falling back to MiSans Latin Medium.
    Font* mainFont()
    {
        if (gFontChoice == kEmphasisFont) {
            Font* emphasis = loadFont(kEmphasisFont);
            if (emphasis != nullptr) {
                return emphasis;
            }
        }
        if (gFontChoice == kModernFont) {
            Font* modern = loadFont(kModernFont);
            if (modern != nullptr) {
                return modern;
            }
        }
        Font* classic = loadFont(kClassicFont);
        return classic != nullptr ? classic : loadFont(kModernFont);
    }

    FontAtlas* atlasForSize(float size)
    {
        // The font setting, alphabet, or CJK font availability changed:
        // rebuild static atlases and purge dynamic glyph pages.
        float classicScale = gameCharsetIsCyrillic() ? kClassicCyrillicScale : 1.0f;
        bool chsActive = chsFontsActive();
        if (chsActive && !gCjkFont.loaded && !gCjkFont.failed) {
            loadCjkFont();
        }
        bool cjkReady = gCjkFont.loaded;
        if (settings.touch.font != gFontChoice || classicScale != gClassicScale
            || chsActive != gLastChsActive || cjkReady != gLastCjkReady) {
            clearStaticAtlases();
            clearDynamicAtlas();
            if (chsActive != gCjkLoadedFromChs) {
                gCjkFont = Font {};
                if (chsActive) {
                    loadCjkFont();
                    cjkReady = gCjkFont.loaded;
                }
            }
            gFontChoice = settings.touch.font;
            gClassicScale = classicScale;
            gLastChsActive = chsActive;
            gLastCjkReady = cjkReady;
        }

        int pixelSize = std::max(static_cast<int>(std::lround(size)), 6);
        auto it = gAtlases.find(pixelSize);
        if (it != gAtlases.end()) {
            return it->second.get();
        }

        Font* main = mainFont();
        if (gRenderer == nullptr || main == nullptr) {
            return nullptr;
        }
        Font* fallback = main != &gFonts[kModernFont] ? loadFont(kModernFont) : nullptr;
        float glyphSize = fallback != nullptr ? pixelSize * gClassicScale : static_cast<float>(pixelSize);

        auto atlas = std::make_unique<FontAtlas>();

        // Grow atlas until all glyphs fit.
        std::vector<unsigned char> pixels;
        for (int dimension = 512; dimension <= 4096; dimension *= 2) {
            pixels.assign(static_cast<size_t>(dimension) * dimension, 0);

            stbtt_pack_context context;
            if (!stbtt_PackBegin(&context, pixels.data(), dimension, dimension, 0, 1, nullptr)) {
                return nullptr;
            }

            stbtt_PackSetOversampling(&context, 2, 1);

            // Each range's characters from the main font, the ones it
            // lacks from the fallback (when that has them), each part of a
            // range its own call: stb_truetype (v1.26) gives a character
            // the font lacks the data of the first one it lacked, by that
            // one's index - an index into the range it was in, read from
            // the current range's array (past its end when that's shorter:
            // 0x2010.. then 0x2030..). In one call that index stays in
            // its range.
            bool packed = true;
            for (int index = 0; index < kRangeCount && packed; index++) {
                const GlyphRange& range = kGlyphRanges[index];
                atlas->chars[index].assign(range.count, stbtt_packedchar {});

                std::vector<int> own;
                std::vector<int> borrowed;
                for (int codepoint = range.first; codepoint < range.first + range.count; codepoint++) {
                    bool lacks = stbtt_FindGlyphIndex(&main->info, codepoint) == 0;
                    if (lacks && fallback != nullptr && stbtt_FindGlyphIndex(&fallback->info, codepoint) != 0) {
                        borrowed.push_back(codepoint);
                    } else {
                        own.push_back(codepoint);
                    }
                }

                for (int part = 0; part < 2 && packed; part++) {
                    std::vector<int>& codepoints = part == 0 ? own : borrowed;
                    Font* font = part == 0 ? main : fallback;
                    if (codepoints.empty()) {
                        continue;
                    }

                    std::vector<stbtt_packedchar> chars(codepoints.size());
                    stbtt_pack_range pack {};
                    pack.font_size = glyphSize;
                    pack.array_of_unicode_codepoints = codepoints.data();
                    pack.num_chars = static_cast<int>(codepoints.size());
                    pack.chardata_for_range = chars.data();
                    packed = stbtt_PackFontRanges(&context, font->data.data(), 0, &pack, 1) != 0;
                    for (size_t at = 0; at < codepoints.size(); at++) {
                        atlas->chars[index][codepoints[at] - range.first] = chars[at];
                    }
                }
            }
            stbtt_PackEnd(&context);

            if (packed) {
                atlas->width = dimension;
                atlas->height = dimension;
                break;
            }
        }

        if (atlas->width == 0) {
            return nullptr;
        }

        // White glyphs with coverage in alpha, colored by vertex color.
        std::vector<Uint32> argb(pixels.size());
        for (size_t index = 0; index < pixels.size(); index++) {
            argb[index] = (static_cast<Uint32>(pixels[index]) << 24) | 0x00FFFFFF;
        }

        atlas->texture = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, atlas->width, atlas->height);
        if (atlas->texture == nullptr) {
            return nullptr;
        }

        SDL_UpdateTexture(atlas->texture, nullptr, argb.data(), atlas->width * 4);
        SDL_SetTextureBlendMode(atlas->texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(atlas->texture, SDL_ScaleModeLinear);

        // A line is the main font's ascent and descent at the size, without
        // its line gap: both fonts sit in a line the same way (the same cap
        // and x heights at a size), the screens' layouts fit either. Smaller
        // glyphs are centered in it.
        float scale = stbtt_ScaleForPixelHeight(&main->info, static_cast<float>(pixelSize));
        float glyphScale = stbtt_ScaleForPixelHeight(&main->info, glyphSize);
        int ascent;
        int descent;
        int lineGap;
        stbtt_GetFontVMetrics(&main->info, &ascent, &descent, &lineGap);
        atlas->lineHeight = (ascent - descent) * scale;
        atlas->ascent = ascent * glyphScale + (atlas->lineHeight - (ascent - descent) * glyphScale) / 2.0f;

        FontAtlas* result = atlas.get();
        gAtlases[pixelSize] = std::move(atlas);
        return result;
    }

    const stbtt_packedchar* findGlyph(FontAtlas* atlas, char32_t codepoint, int* rangeIndex, int* charIndex)
    {
        for (int index = 0; index < kRangeCount; index++) {
            int offset = static_cast<int>(codepoint) - kGlyphRanges[index].first;
            if (offset >= 0 && offset < kGlyphRanges[index].count) {
                *rangeIndex = index;
                *charIndex = offset;
                return &(atlas->chars[index][offset]);
            }
        }
        return nullptr;
    }

    Font* fontForDynamicGlyph(char32_t codepoint)
    {
        if (codepoint >= 0x2E80) {
            Font* cjk = loadCjkFont();
            if (cjk != nullptr && stbtt_FindGlyphIndex(&cjk->info, static_cast<int>(codepoint)) != 0) {
                return cjk;
            }
        }

        Font* primary = mainFont();
        if (primary != nullptr && stbtt_FindGlyphIndex(&primary->info, static_cast<int>(codepoint)) != 0) {
            return primary;
        }

        Font* modern = loadFont(kModernFont);
        if (modern != nullptr && stbtt_FindGlyphIndex(&modern->info, static_cast<int>(codepoint)) != 0) {
            return modern;
        }

        Font* cjk = loadCjkFont();
        if (cjk != nullptr && stbtt_FindGlyphIndex(&cjk->info, static_cast<int>(codepoint)) != 0) {
            return cjk;
        }

        return nullptr;
    }

    bool tryPackInPage(DynamicAtlasPage& page, int slotW, int slotH, int* outX, int* outY)
    {
        if (page.cursorX + slotW <= kDynamicAtlasSize
            && page.cursorY + std::max(page.rowHeight, slotH) <= kDynamicAtlasSize) {
            *outX = page.cursorX;
            *outY = page.cursorY;
            page.cursorX += slotW;
            page.rowHeight = std::max(page.rowHeight, slotH);
            return true;
        }
        if (page.cursorY + page.rowHeight + slotH <= kDynamicAtlasSize) {
            page.cursorY += page.rowHeight;
            page.cursorX = slotW;
            page.rowHeight = slotH;
            *outX = 0;
            *outY = page.cursorY;
            return true;
        }
        return false;
    }

    void evictDynamicGlyphsForPage(int pageIndex)
    {
        for (auto it = gDynamicGlyphs.begin(); it != gDynamicGlyphs.end();) {
            if (it->second.pageIndex == pageIndex) {
                it = gDynamicGlyphs.erase(it);
            } else {
                ++it;
            }
        }
    }

    bool packIntoDynamicAtlas(int width, int height, const std::vector<unsigned char>& alpha, DynamicGlyph* glyph)
    {
        int slotW = width + kDynamicGlyphPad * 2;
        int slotH = height + kDynamicGlyphPad * 2;
        if (gRenderer == nullptr || slotW > kDynamicAtlasSize || slotH > kDynamicAtlasSize) {
            return false;
        }

        int targetPage = -1;
        int slotX = 0;
        int slotY = 0;
        for (size_t index = 0; index < gDynamicPages.size(); index++) {
            if (gDynamicPages[index].texture != nullptr
                && tryPackInPage(gDynamicPages[index], slotW, slotH, &slotX, &slotY)) {
                targetPage = static_cast<int>(index);
                break;
            }
        }

        if (targetPage == -1) {
            if (static_cast<int>(gDynamicPages.size()) < kMaxDynamicAtlasPages) {
                SDL_Texture* texture = SDL_CreateTexture(
                    gRenderer,
                    SDL_PIXELFORMAT_ARGB8888,
                    SDL_TEXTUREACCESS_STREAMING,
                    kDynamicAtlasSize,
                    kDynamicAtlasSize);
                if (texture == nullptr) {
                    return false;
                }
                SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);

                DynamicAtlasPage page;
                page.texture = texture;
                tryPackInPage(page, slotW, slotH, &slotX, &slotY);
                gDynamicPages.push_back(page);
                targetPage = static_cast<int>(gDynamicPages.size()) - 1;
            } else {
                int victimIndex = 0;
                unsigned int oldestFrame = gDynamicPages[0].lastUsedFrame;
                for (int index = 1; index < static_cast<int>(gDynamicPages.size()); index++) {
                    if (gDynamicPages[index].lastUsedFrame < oldestFrame) {
                        oldestFrame = gDynamicPages[index].lastUsedFrame;
                        victimIndex = index;
                    }
                }
                evictDynamicGlyphsForPage(victimIndex);
                DynamicAtlasPage& page = gDynamicPages[victimIndex];
                page.cursorX = 0;
                page.cursorY = 0;
                page.rowHeight = 0;
                if (!tryPackInPage(page, slotW, slotH, &slotX, &slotY)) {
                    return false;
                }
                targetPage = victimIndex;
            }
        }

        // White RGB with 1px transparent white border so linear filtering never bleeds.
        std::vector<Uint32> argb(static_cast<size_t>(slotW) * slotH, 0x00FFFFFF);
        for (int row = 0; row < height; row++) {
            for (int col = 0; col < width; col++) {
                unsigned char a = alpha[static_cast<size_t>(row) * width + col];
                argb[static_cast<size_t>(row + kDynamicGlyphPad) * slotW + (col + kDynamicGlyphPad)] =
                    (static_cast<Uint32>(a) << 24) | 0x00FFFFFF;
            }
        }

        SDL_Rect uploadRect = { slotX, slotY, slotW, slotH };
        DynamicAtlasPage& page = gDynamicPages[targetPage];
        if (SDL_UpdateTexture(page.texture, &uploadRect, argb.data(), slotW * 4) != 0) {
            return false;
        }
        page.lastUsedFrame = gFrame;

        glyph->pageIndex = targetPage;
        glyph->texture = page.texture;
        glyph->u0 = static_cast<float>(slotX + kDynamicGlyphPad) / kDynamicAtlasSize;
        glyph->v0 = static_cast<float>(slotY + kDynamicGlyphPad) / kDynamicAtlasSize;
        glyph->u1 = static_cast<float>(slotX + kDynamicGlyphPad + width) / kDynamicAtlasSize;
        glyph->v1 = static_cast<float>(slotY + kDynamicGlyphPad + height) / kDynamicAtlasSize;
        return true;
    }

    DynamicGlyph* dynamicGlyphFor(char32_t codepoint, int pixelSize)
    {
        auto key = std::make_pair(codepoint, pixelSize);
        auto found = gDynamicGlyphs.find(key);
        if (found != gDynamicGlyphs.end()) {
            int pageIndex = found->second.pageIndex;
            if (pageIndex >= 0 && pageIndex < static_cast<int>(gDynamicPages.size())) {
                gDynamicPages[pageIndex].lastUsedFrame = gFrame;
            }
            return &(found->second);
        }

        Font* font = fontForDynamicGlyph(codepoint);
        if (font == nullptr || gRenderer == nullptr) {
            return nullptr;
        }

        float scale = stbtt_ScaleForPixelHeight(&font->info, static_cast<float>(pixelSize));
        int advance = 0;
        int bearing = 0;
        stbtt_GetCodepointHMetrics(&font->info, static_cast<int>(codepoint), &advance, &bearing);

        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        stbtt_GetCodepointBitmapBox(&font->info, static_cast<int>(codepoint), scale, scale, &x0, &y0, &x1, &y1);

        DynamicGlyph glyph;
        glyph.width = std::max(0, x1 - x0);
        glyph.height = std::max(0, y1 - y0);
        glyph.xOffset = x0;
        glyph.yOffset = y0;
        glyph.advance = advance * scale;

        if (glyph.width > 0 && glyph.height > 0) {
            std::vector<unsigned char> alpha(static_cast<size_t>(glyph.width) * glyph.height, 0);
            stbtt_MakeCodepointBitmap(&font->info, alpha.data(), glyph.width, glyph.height, glyph.width, scale, scale, static_cast<int>(codepoint));
            if (!packIntoDynamicAtlas(glyph.width, glyph.height, alpha, &glyph)) {
                return nullptr;
            }
        }

        auto inserted = gDynamicGlyphs.emplace(key, glyph);
        return &(inserted.first->second);
    }

    SDL_Vertex vertex(float x, float y, MuiColor color, float u = 0.0f, float v = 0.0f)
    {
        SDL_Vertex result;
        result.position.x = x;
        result.position.y = y;
        result.color = { color.r, color.g, color.b, layered(color.a) };
        result.tex_coord.x = u;
        result.tex_coord.y = v;
        return result;
    }

    // Outline of a rounded rect, clockwise.
    int roundRectSegments(float radius)
    {
        return std::clamp(static_cast<int>(radius / 2.0f), 3, 12);
    }

    // The left corners' radius [left], the right ones' [right].
    void roundRectOutline(const MuiRect& rect, float left, float right, std::vector<SDL_FPoint>& points, int segments)
    {
        float limit = std::min(rect.w, rect.h) / 2.0f;
        left = std::max(std::min(left, limit), 0.0f);
        right = std::max(std::min(right, limit), 0.0f);

        struct Corner {
            float cx;
            float cy;
            float radius;
            float start;
        };

        const float pi = 3.14159265f;
        Corner corners[4] = {
            { rect.x + rect.w - right, rect.y + right, right, -pi / 2.0f },
            { rect.x + rect.w - right, rect.y + rect.h - right, right, 0.0f },
            { rect.x + left, rect.y + rect.h - left, left, pi / 2.0f },
            { rect.x + left, rect.y + left, left, pi },
        };

        points.clear();
        for (const Corner& corner : corners) {
            for (int step = 0; step <= segments; step++) {
                float angle = corner.start + (pi / 2.0f) * step / segments;
                points.push_back({ corner.cx + std::cos(angle) * corner.radius, corner.cy + std::sin(angle) * corner.radius });
            }
        }
    }

    void roundRectOutline(const MuiRect& rect, float radius, std::vector<SDL_FPoint>& points, int segments)
    {
        roundRectOutline(rect, radius, radius, points, segments);
    }

    void fillPolygon(const std::vector<SDL_FPoint>& points, float centerX, float centerY, MuiColor color)
    {
        gVertices.clear();
        size_t count = points.size();
        for (size_t index = 0; index < count; index++) {
            const SDL_FPoint& a = points[index];
            const SDL_FPoint& b = points[(index + 1) % count];
            gVertices.push_back(vertex(centerX, centerY, color));
            gVertices.push_back(vertex(a.x, a.y, color));
            gVertices.push_back(vertex(b.x, b.y, color));
        }
        SDL_RenderGeometry(gRenderer, nullptr, gVertices.data(), static_cast<int>(gVertices.size()), nullptr, 0);
    }

    void strokePolygons(const std::vector<SDL_FPoint>& outer, const std::vector<SDL_FPoint>& inner, MuiColor color)
    {
        gVertices.clear();
        size_t count = std::min(outer.size(), inner.size());
        for (size_t index = 0; index < count; index++) {
            size_t next = (index + 1) % count;
            gVertices.push_back(vertex(outer[index].x, outer[index].y, color));
            gVertices.push_back(vertex(outer[next].x, outer[next].y, color));
            gVertices.push_back(vertex(inner[index].x, inner[index].y, color));
            gVertices.push_back(vertex(inner[index].x, inner[index].y, color));
            gVertices.push_back(vertex(outer[next].x, outer[next].y, color));
            gVertices.push_back(vertex(inner[next].x, inner[next].y, color));
        }
        SDL_RenderGeometry(gRenderer, nullptr, gVertices.data(), static_cast<int>(gVertices.size()), nullptr, 0);
    }

    void circleOutline(float centerX, float centerY, float radius, std::vector<SDL_FPoint>& points)
    {
        int segments = std::clamp(static_cast<int>(radius), 16, 96);
        points.clear();
        for (int step = 0; step < segments; step++) {
            float angle = 2.0f * 3.14159265f * step / segments;
            points.push_back({ centerX + std::cos(angle) * radius, centerY + std::sin(angle) * radius });
        }
    }

} // namespace

void muiDrawBegin(SDL_Renderer* renderer)
{
    gRenderer = renderer;
    gClipStack.clear();
    gFrame++;
    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_BLEND);
}

void muiDrawEnd()
{
    if (gRenderer != nullptr) {
        SDL_RenderSetClipRect(gRenderer, nullptr);
    }
    gClipStack.clear();
}

static unsigned int gDrawGeneration = 1;

unsigned int muiDrawGeneration()
{
    return gDrawGeneration;
}

SDL_BlendMode muiPremultipliedBlendMode()
{
    return SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
}

void muiDrawReset()
{
    gDrawGeneration++;

    for (auto& entry : gIndexedTextures) {
        if (entry.second.base.texture != nullptr) {
            SDL_DestroyTexture(entry.second.base.texture);
        }
    }
    gIndexedTextures.clear();

    for (auto& entry : gArtTextures) {
        if (entry.second.texture != nullptr) {
            SDL_DestroyTexture(entry.second.texture);
        }
    }
    gArtTextures.clear();

    for (auto& entry : gPictureTextures) {
        if (entry.second.texture != nullptr) {
            SDL_DestroyTexture(entry.second.texture);
        }
    }
    gPictureTextures.clear();

    for (auto& entry : gLineArtTextures) {
        if (entry.second.texture != nullptr) {
            SDL_DestroyTexture(entry.second.texture);
        }
    }
    gLineArtTextures.clear();

    clearStaticAtlases();
    clearDynamicAtlas();
    muiIconsReset();
    gRenderer = nullptr;
}

SDL_Renderer* muiDrawGetRenderer()
{
    return gRenderer;
}

void muiFillRect(const MuiRect& rect, MuiColor color)
{
    SDL_FRect frect = { rect.x, rect.y, rect.w, rect.h };
    SDL_SetRenderDrawColor(gRenderer, color.r, color.g, color.b, layered(color.a));
    SDL_RenderFillRectF(gRenderer, &frect);
}

void muiDrawScanlines(const MuiRect& rect, float step, float lineH, MuiColor color)
{
    if (gRenderer == nullptr || rect.w <= 0.0f || rect.h <= 0.0f || step <= 0.0f || lineH <= 0.0f || color.a == 0) {
        return;
    }

    constexpr int kMaxScanlines = 160;
    float effectiveStep = std::max(step, rect.h / static_cast<float>(kMaxScanlines));
    float clampedLineH = std::min(lineH, effectiveStep);

    gVertices.clear();
    for (float y = rect.y + effectiveStep * 0.5f; y < rect.bottom(); y += effectiveStep) {
        float y0 = y;
        float y1 = std::min(y + clampedLineH, rect.bottom());
        if (y1 <= y0) {
            continue;
        }
        gVertices.push_back(vertex(rect.x, y0, color));
        gVertices.push_back(vertex(rect.right(), y0, color));
        gVertices.push_back(vertex(rect.right(), y1, color));
        gVertices.push_back(vertex(rect.x, y0, color));
        gVertices.push_back(vertex(rect.right(), y1, color));
        gVertices.push_back(vertex(rect.x, y1, color));
    }

    if (!gVertices.empty()) {
        SDL_RenderGeometry(gRenderer, nullptr, gVertices.data(), static_cast<int>(gVertices.size()), nullptr, 0);
    }
}

void muiFillRoundRect(const MuiRect& rect, float radius, MuiColor color)
{
    if (radius < 1.0f) {
        muiFillRect(rect, color);
        return;
    }

    std::vector<SDL_FPoint> points;
    roundRectOutline(rect, radius, points, roundRectSegments(radius));
    fillPolygon(points, rect.centerX(), rect.centerY(), color);
}

void muiFillRoundRect(const MuiRect& rect, float left, float right, MuiColor color)
{
    std::vector<SDL_FPoint> points;
    roundRectOutline(rect, left, right, points, roundRectSegments(std::max(left, right)));
    fillPolygon(points, rect.centerX(), rect.centerY(), color);
}

void muiStrokeRoundRect(const MuiRect& rect, float left, float right, float thickness, MuiColor color)
{
    int segments = roundRectSegments(std::max(left, right));
    std::vector<SDL_FPoint> outer;
    std::vector<SDL_FPoint> inner;
    roundRectOutline(rect, left, right, outer, segments);
    roundRectOutline(rect.inset(thickness), std::max(left - thickness, 0.0f), std::max(right - thickness, 0.0f), inner, segments);
    strokePolygons(outer, inner, color);
}

void muiStrokeRoundRect(const MuiRect& rect, float radius, float thickness, MuiColor color)
{
    // Same segment count, so outlines have the same point count.
    int segments = roundRectSegments(radius);
    std::vector<SDL_FPoint> outer;
    std::vector<SDL_FPoint> inner;
    roundRectOutline(rect, radius, outer, segments);
    roundRectOutline(rect.inset(thickness), std::max(radius - thickness, 0.0f), inner, segments);
    strokePolygons(outer, inner, color);
}

void muiFillCircle(float centerX, float centerY, float radius, MuiColor color)
{
    std::vector<SDL_FPoint> points;
    circleOutline(centerX, centerY, radius, points);
    fillPolygon(points, centerX, centerY, color);
}

void muiStrokeCircle(float centerX, float centerY, float radius, float thickness, MuiColor color)
{
    std::vector<SDL_FPoint> outer;
    std::vector<SDL_FPoint> inner;
    circleOutline(centerX, centerY, radius, outer);
    circleOutline(centerX, centerY, radius, inner);
    for (size_t index = 0; index < inner.size(); index++) {
        inner[index].x = centerX + (inner[index].x - centerX) * (radius - thickness) / radius;
        inner[index].y = centerY + (inner[index].y - centerY) * (radius - thickness) / radius;
    }
    strokePolygons(outer, inner, color);
}

void muiFillHorizontalGradient(const MuiRect& rect, MuiColor left, MuiColor right)
{
    muiFillGradient(rect, left, right, right, left);
}

void muiFillGradient(const MuiRect& rect, MuiColor topLeft, MuiColor topRight, MuiColor bottomRight, MuiColor bottomLeft)
{
    if (rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }

    gVertices.clear();
    gVertices.push_back(vertex(rect.x, rect.y, topLeft));
    gVertices.push_back(vertex(rect.right(), rect.y, topRight));
    gVertices.push_back(vertex(rect.right(), rect.bottom(), bottomRight));
    gVertices.push_back(vertex(rect.x, rect.y, topLeft));
    gVertices.push_back(vertex(rect.right(), rect.bottom(), bottomRight));
    gVertices.push_back(vertex(rect.x, rect.bottom(), bottomLeft));
    SDL_RenderGeometry(gRenderer, nullptr, gVertices.data(), static_cast<int>(gVertices.size()), nullptr, 0);
}

void muiDrawLine(float x1, float y1, float x2, float y2, float thickness, MuiColor color)
{
    float dx = x2 - x1;
    float dy = y2 - y1;
    float length = std::sqrt(dx * dx + dy * dy);
    if (length <= 0.0f) {
        return;
    }

    // Quad around the segment.
    float nx = -dy / length * thickness / 2.0f;
    float ny = dx / length * thickness / 2.0f;
    gVertices.clear();
    gVertices.push_back(vertex(x1 + nx, y1 + ny, color));
    gVertices.push_back(vertex(x2 + nx, y2 + ny, color));
    gVertices.push_back(vertex(x2 - nx, y2 - ny, color));
    gVertices.push_back(vertex(x1 + nx, y1 + ny, color));
    gVertices.push_back(vertex(x2 - nx, y2 - ny, color));
    gVertices.push_back(vertex(x1 - nx, y1 - ny, color));
    SDL_RenderGeometry(gRenderer, nullptr, gVertices.data(), static_cast<int>(gVertices.size()), nullptr, 0);
}

void muiFillConvex(const std::vector<SDL_FPoint>& points, MuiColor color)
{
    if (points.size() < 3) {
        return;
    }

    float centerX = 0.0f;
    float centerY = 0.0f;
    for (const SDL_FPoint& point : points) {
        centerX += point.x;
        centerY += point.y;
    }
    fillPolygon(points, centerX / points.size(), centerY / points.size(), color);
}

void muiDrawPolyline(const std::vector<SDL_FPoint>& points, float thickness, MuiColor color, bool closed)
{
    size_t count = points.size();
    size_t segments = closed ? count : count - 1;
    for (size_t index = 0; count > 1 && index < segments; index++) {
        const SDL_FPoint& a = points[index];
        const SDL_FPoint& b = points[(index + 1) % count];
        muiDrawLine(a.x, a.y, b.x, b.y, thickness, color);
    }

    for (const SDL_FPoint& point : points) {
        muiFillCircle(point.x, point.y, thickness / 2.0f, color);
    }
}

std::vector<unsigned char> muiRasterizeContours(const std::vector<std::vector<SDL_FPoint>>& contours, int width, int height)
{
    std::vector<unsigned char> coverage(static_cast<size_t>(std::max(width, 0)) * std::max(height, 0), 0);
    if (width <= 0 || height <= 0) {
        return coverage;
    }

    // stb_truetype's glyph rasterizer: short coordinates, so in 1/16 px.
    constexpr float kSubpixels = 16.0f;
    std::vector<stbtt_vertex> vertices;
    for (const std::vector<SDL_FPoint>& contour : contours) {
        if (contour.size() < 3) {
            continue;
        }
        for (size_t index = 0; index < contour.size(); index++) {
            stbtt_vertex vertex = {};
            vertex.type = index == 0 ? STBTT_vmove : STBTT_vline;
            vertex.x = static_cast<stbtt_vertex_type>(std::lround(contour[index].x * kSubpixels));
            vertex.y = static_cast<stbtt_vertex_type>(std::lround(contour[index].y * kSubpixels));
            vertices.push_back(vertex);
        }
    }

    if (!vertices.empty()) {
        stbtt__bitmap bitmap = { width, height, width, coverage.data() };
        stbtt_Rasterize(&bitmap, 0.35f, vertices.data(), static_cast<int>(vertices.size()), 1.0f / kSubpixels, 1.0f / kSubpixels, 0.0f, 0.0f, 0, 0, 0, nullptr);
    }
    return coverage;
}

void muiSetLayerAlpha(float alpha)
{
    gLayerAlpha = std::clamp(alpha, 0.0f, 1.0f);
}

float muiLayerAlpha()
{
    return gLayerAlpha * gSceneAlpha;
}

void muiSceneFadeBegin(float from, float to, unsigned int durationMs)
{
    gSceneWaiting = false;
    gSceneReleased = false;
    // Already partly back (the next screen fading in by itself) or gone:
    // from there.
    gSceneFrom = to > from ? std::max(from, gSceneAlpha) : std::min(from, gSceneAlpha);
    gSceneTo = to;
    gSceneStart = SDL_GetTicks();
    gSceneDuration = std::max(durationMs, 1u);
    gSceneAlpha = gSceneFrom;
}

void muiSceneFadeHide()
{
    gSceneAlpha = 0.0f;
    gSceneDuration = 0;
    gSceneWaiting = true;
    gSceneReleased = false;
}

void muiSceneFadeEnd()
{
    gSceneAlpha = gSceneTo;
    gSceneDuration = 0;
    gSceneWaiting = gSceneTo == 0.0f;
}

void muiSceneFadeRelease()
{
    if (gSceneWaiting) {
        gSceneReleased = true;
    }
}

void muiSceneFadeUpdate(unsigned int now, bool reduceMotion, bool covered)
{
    if (gSceneWaiting && (covered || gSceneReleased)) {
        gSceneWaiting = false;
        gSceneReleased = false;
        if (reduceMotion) {
            gSceneAlpha = 1.0f;
            return;
        }
        gSceneFrom = 0.0f;
        gSceneTo = 1.0f;
        gSceneStart = now;
        gSceneDuration = kSceneFadeInMs;
    }

    if (gSceneDuration != 0) {
        float progress = std::min(static_cast<float>(now - gSceneStart) / gSceneDuration, 1.0f);
        gSceneAlpha = gSceneFrom + (gSceneTo - gSceneFrom) * progress;
        if (progress >= 1.0f) {
            gSceneDuration = 0;
        }
    }
}

void muiPushClip(const MuiRect& rect)
{
    SDL_Rect clip = {
        static_cast<int>(std::floor(rect.x)),
        static_cast<int>(std::floor(rect.y)),
        static_cast<int>(std::ceil(rect.w)),
        static_cast<int>(std::ceil(rect.h)),
    };

    if (!gClipStack.empty()) {
        SDL_Rect intersection;
        if (!SDL_IntersectRect(&clip, &gClipStack.back(), &intersection)) {
            intersection = { clip.x, clip.y, 0, 0 };
        }
        clip = intersection;
    }

    gClipStack.push_back(clip);
    SDL_RenderSetClipRect(gRenderer, &clip);
}

void muiPopClip()
{
    if (!gClipStack.empty()) {
        gClipStack.pop_back();
    }

    SDL_RenderSetClipRect(gRenderer, gClipStack.empty() ? nullptr : &gClipStack.back());
}

std::u32string muiDecodeGameText(const char* text)
{
    return gameCharsetDecodeString(text);
}

float muiFitTextSize(const std::u32string& text, float width, float size, float minSize)
{
    while (size > minSize && muiTextWidth(text, size) > width) {
        size -= 0.5f;
    }
    return size;
}

std::string muiEncodeGameText(const std::u32string& text)
{
    return gameCharsetEncodeString(text);
}

std::u32string muiDecodeUtf8(const char* text)
{
    std::u32string result;
    if (text == nullptr) {
        return result;
    }

    const unsigned char* ch = reinterpret_cast<const unsigned char*>(text);
    while (*ch != '\0') {
        char32_t codepoint;
        int extra;
        if (*ch < 0x80) {
            codepoint = *ch;
            extra = 0;
        } else if ((*ch & 0xE0) == 0xC0) {
            codepoint = *ch & 0x1F;
            extra = 1;
        } else if ((*ch & 0xF0) == 0xE0) {
            codepoint = *ch & 0x0F;
            extra = 2;
        } else {
            codepoint = *ch & 0x07;
            extra = 3;
        }
        ch++;
        for (int index = 0; index < extra && *ch != '\0'; index++, ch++) {
            codepoint = (codepoint << 6) | (*ch & 0x3F);
        }
        result.push_back(codepoint);
    }
    return result;
}

float muiLineHeight(float size)
{
    FontAtlas* atlas = atlasForSize(size);
    return atlas != nullptr ? atlas->lineHeight : size * 1.2f;
}

float muiTextWidth(const std::u32string& text, float size)
{
    FontAtlas* atlas = atlasForSize(size);
    if (atlas == nullptr) {
        return 0.0f;
    }

    int pixelSize = std::max(static_cast<int>(std::lround(size)), 6);
    float width = 0.0f;
    for (char32_t codepoint : text) {
        int rangeIndex;
        int charIndex;
        const stbtt_packedchar* glyph = findGlyph(atlas, codepoint, &rangeIndex, &charIndex);
        DynamicGlyph* dynamic = glyph == nullptr ? dynamicGlyphFor(codepoint, pixelSize) : nullptr;
        if (dynamic != nullptr) {
            width += dynamic->advance;
            continue;
        }
        if (glyph == nullptr) {
            glyph = findGlyph(atlas, U'?', &rangeIndex, &charIndex);
        }
        if (glyph != nullptr) {
            width += glyph->xadvance;
        }
    }
    return width;
}

void muiDrawText(const std::u32string& text, float x, float y, float size, MuiColor color)
{
    FontAtlas* atlas = atlasForSize(size);
    if (atlas == nullptr || gRenderer == nullptr || text.empty()) {
        return;
    }

    int pixelSize = std::max(static_cast<int>(std::lround(size)), 6);

    // Pre-warm dynamic atlas pages before vertex batching so LRU eviction
    // cannot invalidate a page while its vertices are still queued.
    for (char32_t codepoint : text) {
        int rangeIndex;
        int charIndex;
        if (findGlyph(atlas, codepoint, &rangeIndex, &charIndex) == nullptr) {
            dynamicGlyphFor(codepoint, pixelSize);
        }
    }

    gVertices.clear();
    SDL_Texture* currentTexture = nullptr;

    // Snap baseline to pixels for crisp text.
    float penX = std::round(x);
    float penY = std::round(y + atlas->ascent);
    auto flush = [&currentTexture]() {
        if (!gVertices.empty() && currentTexture != nullptr) {
            SDL_RenderGeometry(gRenderer, currentTexture, gVertices.data(), static_cast<int>(gVertices.size()), nullptr, 0);
            gVertices.clear();
        }
    };

    for (char32_t codepoint : text) {
        int rangeIndex;
        int charIndex;
        const stbtt_packedchar* glyph = findGlyph(atlas, codepoint, &rangeIndex, &charIndex);
        if (glyph != nullptr) {
            if (atlas->texture != currentTexture) {
                flush();
                currentTexture = atlas->texture;
            }
            stbtt_aligned_quad quad;
            stbtt_GetPackedQuad(atlas->chars[rangeIndex].data(), atlas->width, atlas->height, charIndex, &penX, &penY, &quad, 0);

            gVertices.push_back(vertex(quad.x0, quad.y0, color, quad.s0, quad.t0));
            gVertices.push_back(vertex(quad.x1, quad.y0, color, quad.s1, quad.t0));
            gVertices.push_back(vertex(quad.x1, quad.y1, color, quad.s1, quad.t1));
            gVertices.push_back(vertex(quad.x0, quad.y0, color, quad.s0, quad.t0));
            gVertices.push_back(vertex(quad.x1, quad.y1, color, quad.s1, quad.t1));
            gVertices.push_back(vertex(quad.x0, quad.y1, color, quad.s0, quad.t1));
            continue;
        }

        auto dynIt = gDynamicGlyphs.find(std::make_pair(codepoint, pixelSize));
        DynamicGlyph* dynamic = dynIt != gDynamicGlyphs.end() ? &(dynIt->second) : nullptr;
        if (dynamic == nullptr) {
            // Only possible if a huge string evicted an earlier glyph during pre-warm.
            flush();
            currentTexture = nullptr;
            dynamic = dynamicGlyphFor(codepoint, pixelSize);
        }
        if (dynamic != nullptr) {
            if (dynamic->texture != nullptr) {
                if (dynamic->texture != currentTexture) {
                    flush();
                    currentTexture = dynamic->texture;
                }
                float x0 = std::round(penX + dynamic->xOffset);
                float y0 = std::round(y + atlas->ascent + dynamic->yOffset);
                float x1 = x0 + static_cast<float>(dynamic->width);
                float y1 = y0 + static_cast<float>(dynamic->height);

                gVertices.push_back(vertex(x0, y0, color, dynamic->u0, dynamic->v0));
                gVertices.push_back(vertex(x1, y0, color, dynamic->u1, dynamic->v0));
                gVertices.push_back(vertex(x1, y1, color, dynamic->u1, dynamic->v1));
                gVertices.push_back(vertex(x0, y0, color, dynamic->u0, dynamic->v0));
                gVertices.push_back(vertex(x1, y1, color, dynamic->u1, dynamic->v1));
                gVertices.push_back(vertex(x0, y1, color, dynamic->u0, dynamic->v1));
            }
            if (dynamic->pageIndex >= 0 && dynamic->pageIndex < static_cast<int>(gDynamicPages.size())) {
                gDynamicPages[dynamic->pageIndex].lastUsedFrame = gFrame;
            }
            penX += dynamic->advance;
            continue;
        }

        glyph = findGlyph(atlas, U'?', &rangeIndex, &charIndex);
        if (glyph == nullptr) {
            continue;
        }
        if (atlas->texture != currentTexture) {
            flush();
            currentTexture = atlas->texture;
        }
        stbtt_aligned_quad quad;
        stbtt_GetPackedQuad(atlas->chars[rangeIndex].data(), atlas->width, atlas->height, charIndex, &penX, &penY, &quad, 0);

        gVertices.push_back(vertex(quad.x0, quad.y0, color, quad.s0, quad.t0));
        gVertices.push_back(vertex(quad.x1, quad.y0, color, quad.s1, quad.t0));
        gVertices.push_back(vertex(quad.x1, quad.y1, color, quad.s1, quad.t1));
        gVertices.push_back(vertex(quad.x0, quad.y0, color, quad.s0, quad.t0));
        gVertices.push_back(vertex(quad.x1, quad.y1, color, quad.s1, quad.t1));
        gVertices.push_back(vertex(quad.x0, quad.y1, color, quad.s0, quad.t1));
    }

    flush();
}

void muiDrawTextAligned(const std::u32string& text, const MuiRect& rect, float size, MuiColor color, MuiAlign horizontal, MuiAlign vertical)
{
    float width = muiTextWidth(text, size);
    float height = muiLineHeight(size);

    float x = rect.x;
    if (horizontal == MuiAlign::Center) {
        x = rect.x + (rect.w - width) / 2.0f;
    } else if (horizontal == MuiAlign::End) {
        x = rect.right() - width;
    }

    float y = rect.y;
    if (vertical == MuiAlign::Center) {
        y = rect.y + (rect.h - height) / 2.0f;
    } else if (vertical == MuiAlign::End) {
        y = rect.bottom() - height;
    }

    muiDrawText(text, x, y, size, color);
}

void muiDrawTextShadowed(const std::u32string& text, float x, float y, float size, MuiColor color, MuiColor shadowColor)
{
    if (text.empty()) {
        return;
    }

    MuiColor effectiveShadow = shadowColor;
    if (color.a < 255) {
        effectiveShadow.a = static_cast<Uint8>(static_cast<int>(shadowColor.a) * color.a / 255);
    }
    float offset = std::max(1.0f, std::round(size * 0.08f));
    muiDrawText(text, x + offset, y + offset, size, effectiveShadow);
    muiDrawText(text, x, y, size, color);
}

void muiDrawTextPill(const std::u32string& text, float centerX, float bottomY, float size, MuiColor textColor, MuiColor bgColor, MuiColor borderColor)
{
    if (text.empty()) {
        return;
    }

    float textW = muiTextWidth(text, size);
    float lineH = muiLineHeight(size);
    float padX = std::max(6.0f, size * 0.55f);
    float padY = std::max(3.0f, size * 0.25f);
    float w = std::round(textW + padX * 2.0f);
    float h = std::round(lineH + padY * 2.0f);
    MuiRect pill = { std::round(centerX - w * 0.5f), std::round(bottomY - h), w, h };
    float radius = std::min(h * 0.5f, std::max(4.0f, size * 0.45f));

    MuiColor effectiveBg = bgColor;
    MuiColor effectiveBorder = borderColor;
    if (textColor.a < 255) {
        effectiveBg.a = static_cast<Uint8>(static_cast<int>(bgColor.a) * textColor.a / 255);
        effectiveBorder.a = static_cast<Uint8>(static_cast<int>(borderColor.a) * textColor.a / 255);
    }

    muiFillRoundRect(pill, radius, effectiveBg);
    if (effectiveBorder.a > 0) {
        muiStrokeRoundRect(pill, radius, 1.0f, effectiveBorder);
    }
    muiDrawTextAligned(text, pill, size, textColor, MuiAlign::Center, MuiAlign::Center);
}

// Palette changes (fades, other palettes), textures follow it.
static void checkPalette()
{
    if (gPaletteCheckFrame != gFrame) {
        gPaletteCheckFrame = gFrame;
        unsigned char* palette = directDrawGetPalette();
        if (memcmp(palette, gPalette, sizeof(gPalette)) != 0) {
            memcpy(gPalette, palette, sizeof(gPalette));
            gPaletteVersion++;
        }
    }
}

// Converts 8-bit image to texture [entry] (created or reused).
static bool uploadIndexed(ArtTexture& entry, const unsigned char* data, int width, int height)
{
    std::vector<Uint32> pixels(static_cast<size_t>(width) * height);
    for (size_t index = 0; index < pixels.size(); index++) {
        unsigned char color = data[index];
        if (color == 0) {
            pixels[index] = 0;
        } else {
            // Palette is 6 bits per channel.
            Uint32 r = gPalette[color * 3] << 2;
            Uint32 g = gPalette[color * 3 + 1] << 2;
            Uint32 b = gPalette[color * 3 + 2] << 2;
            pixels[index] = 0xFF000000 | (r << 16) | (g << 8) | b;
        }
    }

    if (entry.texture != nullptr && (entry.width != width || entry.height != height)) {
        SDL_DestroyTexture(entry.texture);
        entry.texture = nullptr;
    }

    if (entry.texture == nullptr) {
        entry.texture = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, width, height);
        if (entry.texture == nullptr) {
            return false;
        }
        SDL_SetTextureBlendMode(entry.texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(entry.texture, SDL_ScaleModeNearest);
    }

    SDL_UpdateTexture(entry.texture, nullptr, pixels.data(), width * 4);
    entry.width = width;
    entry.height = height;
    entry.paletteVersion = gPaletteVersion;
    return true;
}

SDL_Texture* muiIndexedTexture(const std::string& key, const unsigned char* data, int width, int height, unsigned int version)
{
    if (gRenderer == nullptr || data == nullptr || width <= 0 || height <= 0) {
        return nullptr;
    }

    checkPalette();

    IndexedTexture& entry = gIndexedTextures[key];
    if (entry.base.texture != nullptr && entry.version == version && entry.base.paletteVersion == gPaletteVersion
        && entry.base.width == width && entry.base.height == height) {
        return entry.base.texture;
    }

    if (!uploadIndexed(entry.base, data, width, height)) {
        return nullptr;
    }
    entry.version = version;
    return entry.base.texture;
}

SDL_Texture* muiRgbaTexture(const std::string& key, const unsigned char* data, int width, int height, unsigned int version)
{
    if (gRenderer == nullptr || data == nullptr || width <= 0 || height <= 0) {
        return nullptr;
    }

    IndexedTexture& entry = gIndexedTextures["rgba." + key];
    if (entry.base.texture != nullptr && entry.version == version && entry.base.width == width && entry.base.height == height) {
        return entry.base.texture;
    }

    if (entry.base.texture != nullptr && (entry.base.width != width || entry.base.height != height)) {
        SDL_DestroyTexture(entry.base.texture);
        entry.base.texture = nullptr;
    }

    if (entry.base.texture == nullptr) {
        entry.base.texture = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, width, height);
        if (entry.base.texture == nullptr) {
            return nullptr;
        }
        SDL_SetTextureBlendMode(entry.base.texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(entry.base.texture, SDL_ScaleModeNearest);
    }

    SDL_UpdateTexture(entry.base.texture, nullptr, data, width * 4);
    entry.base.width = width;
    entry.base.height = height;
    entry.version = version;
    return entry.base.texture;
}

SDL_Texture* muiArtTexture(const FrmId& frmId, int frame, int* width, int* height, int rotation)
{
    if (gRenderer == nullptr) {
        return nullptr;
    }

    checkPalette();

    auto key = std::make_pair(frmId.fid(), frame * 8 + rotation);
    ArtTexture& entry = gArtTextures[key];
    if (entry.texture != nullptr && entry.paletteVersion == gPaletteVersion && entry.artGeneration == artCacheGeneration()) {
        *width = entry.width;
        *height = entry.height;
        return entry.texture;
    }

    CacheEntry* handle;
    Art* art = artLock(frmId, &handle);
    if (art == nullptr) {
        return nullptr;
    }

    Rotation artRotation = static_cast<Rotation>(rotation);
    int artWidth = artGetWidth(art, frame, artRotation);
    int artHeight = artGetHeight(art, frame, artRotation);
    unsigned char* data = artGetFrameData(art, frame, artRotation);
    if (data == nullptr || artWidth <= 0 || artHeight <= 0) {
        artUnlock(handle);
        return nullptr;
    }

    bool uploaded = uploadIndexed(entry, data, artWidth, artHeight);
    artUnlock(handle);
    if (!uploaded) {
        return nullptr;
    }
    entry.artGeneration = artCacheGeneration();

    *width = artWidth;
    *height = artHeight;
    return entry.texture;
}

SDL_Texture* muiPictureTexture(const FrmId& frmId, int* width, int* height)
{
    *width = 0;
    *height = 0;
    if (gRenderer == nullptr) {
        return nullptr;
    }
    const char* path = frmId.hasFid() ? nullptr : frmId.filePath();
    if (!frmId.hasFid() && path == nullptr) {
        return nullptr;
    }

    checkPalette();

    auto key = std::make_tuple(frmId.fid(), static_cast<int>(frmId.objectType()),
        path != nullptr ? std::string(path) : std::string());
    ArtTexture& entry = gPictureTextures[key];
    if (entry.missing) {
        return nullptr;
    }
    if (entry.texture != nullptr && entry.paletteVersion == gPaletteVersion) {
        *width = entry.width;
        *height = entry.height;
        return entry.texture;
    }

    // Path based art too (high resolution pictures of f2_res.dat).
    FrmImage image;
    if (!image.lock(frmId)) {
        // Asked every frame (a fallback follows): the files aren't searched
        // again.
        entry.missing = true;
        return nullptr;
    }

    int artWidth = image.getWidth();
    int artHeight = image.getHeight();
    unsigned char* data = image.getData();
    bool uploaded = data != nullptr && artWidth > 0 && artHeight > 0 && uploadIndexed(entry, data, artWidth, artHeight);
    if (!uploaded) {
        return nullptr;
    }

    SDL_SetTextureScaleMode(entry.texture, SDL_ScaleModeLinear);
    *width = artWidth;
    *height = artHeight;
    return entry.texture;
}

bool muiPictureRgba(const FrmId& frmId, std::vector<unsigned char>& rgba, int* width, int* height)
{
    *width = 0;
    *height = 0;

    FrmImage image;
    if (!image.lock(frmId)) {
        return false;
    }
    int artWidth = image.getWidth();
    int artHeight = image.getHeight();
    unsigned char* data = image.getData();
    if (data == nullptr || artWidth <= 0 || artHeight <= 0) {
        return false;
    }

    // The game's palette as loaded (the screen's may be faded out: the
    // menu fades in). Opaque: the transparent color is the black around it.
    rgba.resize(static_cast<size_t>(artWidth) * artHeight * 4);
    for (size_t index = 0; index < static_cast<size_t>(artWidth) * artHeight; index++) {
        unsigned char color = data[index];
        rgba[index * 4] = color != 0 ? static_cast<unsigned char>(_cmap[color * 3] << 2) : 0;
        rgba[index * 4 + 1] = color != 0 ? static_cast<unsigned char>(_cmap[color * 3 + 1] << 2) : 0;
        rgba[index * 4 + 2] = color != 0 ? static_cast<unsigned char>(_cmap[color * 3 + 2] << 2) : 0;
        rgba[index * 4 + 3] = 255;
    }
    *width = artWidth;
    *height = artHeight;
    return true;
}

SDL_Texture* muiLineArtTexture(const FrmId& frmId, int* width, int* height)
{
    if (gRenderer == nullptr) {
        return nullptr;
    }

    ArtTexture& entry = gLineArtTextures[frmId.fid()];
    if (entry.texture != nullptr) {
        *width = entry.width;
        *height = entry.height;
        return entry.texture;
    }

    CacheEntry* handle;
    Art* art = artLock(frmId, &handle);
    if (art == nullptr) {
        return nullptr;
    }

    int artWidth = artGetWidth(art, 0, ROTATION_NE);
    int artHeight = artGetHeight(art, 0, ROTATION_NE);
    unsigned char* data = artGetFrameData(art, 0, ROTATION_NE);
    if (data == nullptr || artWidth <= 0 || artHeight <= 0) {
        artUnlock(handle);
        return nullptr;
    }

    // Ink is what is much darker than the paper (the game's color table, so
    // fades don't matter): opaque below the paper's darkest tones, fading
    // out towards them.
    constexpr float kInk = 27.0f;
    constexpr float kPaper = 72.0f;
    Uint32 colors[256];
    colors[0] = 0;
    for (int index = 1; index < 256; index++) {
        float r = _cmap[index * 3] * 4.0f;
        float g = _cmap[index * 3 + 1] * 4.0f;
        float b = _cmap[index * 3 + 2] * 4.0f;
        float luminance = 0.299f * r + 0.587f * g + 0.114f * b;
        float alpha = std::clamp((kPaper - luminance) / (kPaper - kInk), 0.0f, 1.0f);
        colors[index] = (static_cast<Uint32>(alpha * 255.0f + 0.5f) << 24) | 0x00FFFFFF;
    }

    std::vector<Uint32> pixels(static_cast<size_t>(artWidth) * artHeight);
    for (size_t index = 0; index < pixels.size(); index++) {
        pixels[index] = colors[data[index]];
    }
    artUnlock(handle);

    entry.texture = SDL_CreateTexture(gRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, artWidth, artHeight);
    if (entry.texture == nullptr) {
        return nullptr;
    }
    SDL_SetTextureBlendMode(entry.texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(entry.texture, SDL_ScaleModeLinear);
    SDL_UpdateTexture(entry.texture, nullptr, pixels.data(), artWidth * 4);

    entry.width = artWidth;
    entry.height = artHeight;
    *width = artWidth;
    *height = artHeight;
    return entry.texture;
}

void muiDrawTexture(SDL_Texture* texture, const MuiRect& rect, MuiColor tint)
{
    if (texture == nullptr) {
        return;
    }

    SDL_SetTextureColorMod(texture, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(texture, layered(tint.a));
    SDL_FRect dest = { rect.x, rect.y, rect.w, rect.h };
    SDL_RenderCopyF(gRenderer, texture, nullptr, &dest);
}

void muiDrawTexturePart(SDL_Texture* texture, const SDL_Rect& source, const MuiRect& rect, MuiColor tint)
{
    if (texture == nullptr || source.w <= 0 || source.h <= 0) {
        return;
    }

    SDL_SetTextureColorMod(texture, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(texture, layered(tint.a));
    SDL_FRect dest = { rect.x, rect.y, rect.w, rect.h };
    SDL_RenderCopyF(gRenderer, texture, &source, &dest);
}

void muiDrawTextureCover(SDL_Texture* texture, const MuiRect& rect, MuiColor tint)
{
    if (texture == nullptr || rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }

    int width;
    int height;
    if (SDL_QueryTexture(texture, nullptr, nullptr, &width, &height) != 0 || width <= 0 || height <= 0) {
        return;
    }

    float sourceAspect = static_cast<float>(width) / height;
    float targetAspect = rect.w / rect.h;
    SDL_Rect source = { 0, 0, width, height };
    if (sourceAspect > targetAspect) {
        source.w = std::max(1, static_cast<int>(std::round(height * targetAspect)));
        source.x = (width - source.w) / 2;
    } else if (sourceAspect < targetAspect) {
        source.h = std::max(1, static_cast<int>(std::round(width / targetAspect)));
        source.y = (height - source.h) / 2;
    }

    SDL_SetTextureColorMod(texture, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(texture, layered(tint.a));
    SDL_FRect dest = { rect.x, rect.y, rect.w, rect.h };
    SDL_RenderCopyF(gRenderer, texture, &source, &dest);
}

MuiRect muiFitRect(const MuiRect& rect, float width, float height)
{
    if (width <= 0.0f || height <= 0.0f) {
        return rect;
    }

    float scale = std::min(rect.w / width, rect.h / height);
    float w = width * scale;
    float h = height * scale;
    return { rect.x + (rect.w - w) / 2.0f, rect.y + (rect.h - h) / 2.0f, w, h };
}

std::vector<std::u32string> muiWrapText(const std::u32string& text, float width, float size)
{
    std::vector<std::u32string> lines;

    // Explicit line breaks first.
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(U'\n', start);
        std::u32string paragraph = text.substr(start, end == std::u32string::npos ? std::u32string::npos : end - start);

        if (width <= 0.0f || paragraph.empty()) {
            lines.push_back(paragraph);
        } else {
            size_t lineStart = 0;
            size_t lastBreak = 0;
            bool hasBreak = false;
            size_t index = 0;

            while (index < paragraph.size()) {
                std::u32string candidate = paragraph.substr(lineStart, index - lineStart + 1);
                if (index > lineStart && muiTextWidth(candidate, size) > width) {
                    size_t splitAt = hasBreak ? lastBreak : index;
                    if (splitAt == index && chsIsNoStartChar(paragraph[index]) && index > lineStart + 1) {
                        splitAt = index - 1;
                    }
                    std::u32string line = paragraph.substr(lineStart, splitAt - lineStart);
                    while (!line.empty() && line.back() == U' ') {
                        line.pop_back();
                    }
                    lines.push_back(line);
                    lineStart = splitAt;
                    while (lineStart < paragraph.size() && paragraph[lineStart] == U' ') {
                        lineStart++;
                    }
                    hasBreak = false;
                    index = std::max(index, lineStart);
                    continue;
                }

                char32_t ch = paragraph[index];
                bool nextNoStart = (index + 1 < paragraph.size()) && chsIsNoStartChar(paragraph[index + 1]);
                bool canBreakAfter = (ch == U' ' || ch == U'-' || ch == U'\t')
                    || ((ch >= 0x2E80) && !chsIsNoEndChar(ch));
                if (canBreakAfter && !nextNoStart) {
                    lastBreak = index + 1;
                    hasBreak = true;
                }
                index++;
            }

            if (lineStart < paragraph.size()) {
                lines.push_back(paragraph.substr(lineStart));
            }
        }

        if (end == std::u32string::npos) {
            break;
        }
        start = end + 1;
    }

    return lines;
}

} // namespace fallout
