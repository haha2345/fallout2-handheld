#include "chs_font_manager.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <unordered_map>
#include <vector>

#include "cjk_charset.h"
#include "cjk_font_pack.h"
#include "game_language.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

#include "color.h"
#include "config.h"
#include "db.h"
#include "debug.h"
#include "platform_compat.h"
#include "settings.h"
#include "text_font.h"
#include "word_wrap.h"

namespace fallout {

namespace {

    // Same font ids the stock AAF manager uses. Registering ours first makes
    // fontSetCurrent(100..110) resolve to the Chinese glyphs.
    constexpr int kChsFontBase = 100;
    constexpr int kChsFontCount = 16;
    constexpr int kChsFontMax = 110;

    constexpr char kChsConfigPath[] = "fonts\\chs\\font.ini";
    constexpr char kChsFontDir[] = "fonts\\chs\\";
    constexpr char kCjkConfigPath[] = "fonts\\cjk\\font.ini";
    constexpr char kCjkFontDir[] = "fonts\\cjk\\";
    constexpr char kChtConfigPath[] = "fonts\\cht\\font.ini";
    constexpr char kChtFontDir[] = "fonts\\cht\\";
    constexpr char kChtLegacyConfigPath[] = "fonts\\traditional-chinese\\font.ini";
    constexpr char kChtLegacyFontDir[] = "fonts\\traditional-chinese\\";

    // Most Chinese distributions of Fallout 2 CE (yahooboby's pack, which is
    // what Chinese players usually drop into the game folder) keep font.ini
    // and the TTFs directly in fonts\ instead of fonts\chs\. Accept both
    // layouts, so an existing installation works without moving files around.
    constexpr char kChsLegacyConfigPath[] = "fonts\\font.ini";
    constexpr char kChsLegacyFontDir[] = "fonts\\";

    // Directory of the pack that was actually loaded. Empty until a config is
    // read; used to resolve relative fileName entries.
    char gChsActiveFontDir[COMPAT_MAX_PATH] = "";
    char gChsActiveFontFile[COMPAT_MAX_PATH] = "";
    constexpr char kFallbackFontFile[] = "MiSans-Medium.ttf";

    // 0x95 is the original engine's "conversation knob" glyph. It is inserted
    // in front of dialogue options and display-monitor messages. GBK also uses
    // 0x95 as a (very rare) lead byte, so only treat it as the knob when the
    // following byte cannot be a plausible GBK trail.
    constexpr unsigned char kChsKnob = 0x95;
    // The 5x7 knob bitmap from fallout1-ce-chs, kept for pixel parity with the
    // original game's bullet marker.
    constexpr int kKnobWidth = 5;
    constexpr int kKnobHeight = 7;
    const unsigned char kKnobDump[kKnobWidth * kKnobHeight] = {
        0x34,
        0x82,
        0xB6,
        0x82,
        0x34,
        0x82,
        0xB6,
        0xB6,
        0xB6,
        0x82,
        0xB6,
        0xB6,
        0xB6,
        0xB6,
        0xB6,
        0x82,
        0xB6,
        0xB6,
        0xB6,
        0x82,
        0x34,
        0x82,
        0xB6,
        0x82,
        0x34,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
    };

    struct ChsGlyph {
        int width = 0;
        int height = 0;
        int xOffset = 0;
        int yOffset = 0;
        int advance = 0;
        std::vector<unsigned char> pixels;
    };

    struct ChsFontDescriptor {
        bool loaded = false;
        int maxHeight = 0;
        int maxWidth = 0;
        int letterSpacing = 0;
        int wordSpacing = 0;
        int lineSpacing = 0;
        int heightOffset = 0;
        int warpMode = 0;
        int baseline = 0;
        CjkEncoding encoding = CjkEncoding::Gbk;
        stbtt_fontinfo fontInfo = {};
        std::shared_ptr<const std::vector<unsigned char>> fileBuffer;
        std::unordered_map<char32_t, ChsGlyph> glyphs;
    };

    constexpr size_t kMaxCachedGlyphsPerFont = 4096;

    ChsFontDescriptor gChsFonts[kChsFontCount];
    std::unordered_map<std::string, std::shared_ptr<const std::vector<unsigned char>>> gChsFontFileCache;
    ChsFontDescriptor* gChsCurrentFont = nullptr;
    int gChsCurrentFontIndex = -1;
    bool gChsActive = false;
    CjkEncoding gChsEncoding = CjkEncoding::Gbk;

    FontManager gChsFontManager;

    struct SavedFontCallbacks {
        bool valid = false;
        int font = -1;
        FontManagerDrawTextProc* drawText = nullptr;
        FontManagerGetLineHeightProc* getLineHeight = nullptr;
        FontManagerGetStringWidthProc* getStringWidth = nullptr;
        FontManagerGetCharacterWidthProc* getCharacterWidth = nullptr;
        FontManagerGetMonospacedStringWidthProc* getMonospacedStringWidth = nullptr;
        FontManagerGetLetterSpacingProc* getLetterSpacing = nullptr;
        FontManagerGetBufferSizeProc* getBufferSize = nullptr;
        FontManagerGetMonospacedCharacterWidth* getMonospacedCharacterWidth = nullptr;
        FontManagerWordWrapProc* wordWrap = nullptr;
    };

    SavedFontCallbacks gPrevFontCallbacks;
    int gChsFontManagerCountAfterAdd = -1;

    bool languageUsesCjk()
    {
        const char* language = settings.system.language.c_str();
        return gameLanguageIsChinese(language)
            || gameLanguageIsTraditionalChinese(language);
    }

    bool languageUsesTraditionalChinese()
    {
        return gameLanguageIsTraditionalChinese(settings.system.language.c_str());
    }

    int scaledMetric(int value, int percent)
    {
        if (value == 0) {
            return 0;
        }
        int safePercent = std::max(1, percent);
        if (value < 0) {
            return -std::max(1, (-value * safePercent + 50) / 100);
        }
        return std::max(1, (value * safePercent + 50) / 100);
    }

    // --- Forward declarations --------------------------------------------

    static void chsSetCurrentImpl(int font);
    static void chsDrawImpl(unsigned char* buf, const char* string, int length, int pitch, ColorWithFlags color);
    static int chsGetLineHeightImpl();
    static int chsGetStringWidthImpl(const char* string);
    static int chsGetCharacterWidthImpl(int ch);
    static int chsGetMonospacedStringWidthImpl(const char* string);
    static int chsGetLetterSpacingImpl();
    static int chsGetBufferSizeImpl(const char* string);
    static int chsGetMonospacedCharacterWidthImpl();

    // --- Encoding ---------------------------------------------------------

    CjkEncoding effectiveStringEncoding(const char* text)
    {
        if (gChsEncoding != CjkEncoding::Utf8 && cjkIsUtf8String(text)) {
            return CjkEncoding::Utf8;
        }
        return gChsEncoding;
    }

    int decodeNextWithEncoding(const char* text, CjkEncoding encoding, char32_t* codepoint)
    {
        if (text == nullptr || *text == '\0') {
            *codepoint = 0;
            return 0;
        }

        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(text);
        unsigned char b0 = bytes[0];

        if (b0 == kChsKnob) {
            if (encoding != CjkEncoding::Utf8 && cjkCharLength(text, encoding) == 1) {
                *codepoint = kChsKnob;
                return 1;
            }
        }

        int length = 0;
        *codepoint = cjkDecodeChar(text, encoding, &length);
        return length;
    }

    int decodeNext(const char* text, char32_t* codepoint)
    {
        return decodeNextWithEncoding(text, gChsEncoding, codepoint);
    }

    // --- Glyphs -----------------------------------------------------------

    ChsGlyph makeKnobGlyph()
    {
        ChsGlyph glyph;
        glyph.width = kKnobWidth;
        glyph.height = kKnobHeight;
        glyph.xOffset = 0;
        glyph.yOffset = gChsCurrentFont != nullptr ? -(gChsCurrentFont->maxHeight / 2) : -4;
        glyph.advance = kKnobWidth + 2;
        glyph.pixels.assign(kKnobDump, kKnobDump + sizeof(kKnobDump));
        return glyph;
    }

    const ChsGlyph* getGlyph(char32_t codepoint)
    {
        if (gChsCurrentFont == nullptr) {
            return nullptr;
        }

        auto found = gChsCurrentFont->glyphs.find(codepoint);
        if (found != gChsCurrentFont->glyphs.end()) {
            return &(found->second);
        }

        ChsGlyph glyph;
        if (codepoint == kChsKnob) {
            glyph = makeKnobGlyph();
        } else {
            float scale = stbtt_ScaleForPixelHeight(&(gChsCurrentFont->fontInfo), static_cast<float>(gChsCurrentFont->maxHeight));
            int x0 = 0;
            int y0 = 0;
            int x1 = 0;
            int y1 = 0;
            stbtt_GetCodepointBitmapBox(&(gChsCurrentFont->fontInfo), static_cast<int>(codepoint), scale, scale, &x0, &y0, &x1, &y1);

            glyph.width = std::max(0, x1 - x0);
            glyph.height = std::max(0, y1 - y0);
            glyph.xOffset = x0;
            glyph.yOffset = y0;

            if (glyph.width > 0 && glyph.height > 0) {
                glyph.pixels.assign(static_cast<size_t>(glyph.width) * glyph.height, 0);
                stbtt_MakeCodepointBitmap(&(gChsCurrentFont->fontInfo), glyph.pixels.data(), glyph.width, glyph.height, glyph.width, scale, scale, static_cast<int>(codepoint));
            }

            int advance = 0;
            int leftSideBearing = 0;
            stbtt_GetCodepointHMetrics(&(gChsCurrentFont->fontInfo), static_cast<int>(codepoint), &advance, &leftSideBearing);
            glyph.advance = static_cast<int>(advance * scale + 0.5f);
            if (glyph.advance <= 0) {
                glyph.advance = glyph.width;
            }
        }

        if (gChsCurrentFont->glyphs.size() >= kMaxCachedGlyphsPerFont) {
            gChsCurrentFont->glyphs.clear();
        }
        auto inserted = gChsCurrentFont->glyphs.emplace(codepoint, std::move(glyph));
        return &(inserted.first->second);
    }

    int characterAdvance(char32_t codepoint)
    {
        if (gChsCurrentFont == nullptr) {
            return 0;
        }

        if (codepoint == U' ') {
            return gChsCurrentFont->wordSpacing + gChsCurrentFont->letterSpacing;
        }
        if (codepoint == U'\n' || codepoint == U'\r') {
            return 0;
        }
        const ChsGlyph* glyph = getGlyph(codepoint);
        int width = glyph != nullptr ? glyph->advance : gChsCurrentFont->wordSpacing;
        return width + gChsCurrentFont->letterSpacing;
    }

    // --- Loading ----------------------------------------------------------

    std::string normalizeFontCacheKey(const char* path)
    {
        std::string key;
        if (path == nullptr) {
            return key;
        }
        key.reserve(strlen(path));
        bool prevSlash = false;
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(path); *p != '\0'; p++) {
            char ch = static_cast<char>(*p);
            if (ch == '\\' || ch == '/') {
                if (!prevSlash) {
                    key.push_back('/');
                    prevSlash = true;
                }
                continue;
            }
            prevSlash = false;
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
            key.push_back(ch);
        }
        return key;
    }

    std::shared_ptr<const std::vector<unsigned char>> loadFontData(const char* fileName)
    {
        if (fileName == nullptr || fileName[0] == '\0') {
            return nullptr;
        }

        char path[COMPAT_MAX_PATH];

        // Try the directory of the pack that was loaded first, then the other
        // known layouts (including bundled fonts\cjk\ inside ce.dat), so a
        // config placed in fonts\chs\ can still fall back to MiSans-Medium.ttf.
        const char* directories[4];
        int directoryCount = 0;
        if (fileName[0] == '/' || fileName[0] == '\\' || (fileName[0] != '\0' && fileName[1] == ':')) {
            directories[directoryCount++] = "";
        } else {
            auto addDir = [&](const char* dir) {
                for (int i = 0; i < directoryCount; i++) {
                    if (compat_stricmp(directories[i], dir) == 0) {
                        return;
                    }
                }
                directories[directoryCount++] = dir;
            };
            addDir(gChsActiveFontDir[0] != '\0' ? gChsActiveFontDir : kChsFontDir);
            addDir(kChsFontDir);
            addDir(kCjkFontDir);
            addDir(kChsLegacyFontDir);
        }

        // fileOpen() goes through the VFS (master.dat / critter.dat / data dir
        // / ce.dat), so a font dropped next to the game files just works.
        File* stream = nullptr;
        std::string resolvedKey;
        for (int index = 0; index < directoryCount && stream == nullptr; index++) {
            int written = snprintf(path, sizeof(path), "%s%s", directories[index], fileName);
            if (written <= 0 || static_cast<size_t>(written) >= sizeof(path)) {
                continue;
            }
            std::string key = normalizeFontCacheKey(path);
            auto cached = gChsFontFileCache.find(key);
            if (cached != gChsFontFileCache.end() && cached->second && !cached->second->empty()) {
                return cached->second;
            }
            stream = fileOpen(path, "rb");
            if (stream != nullptr) {
                resolvedKey = std::move(key);
            }
        }

        if (stream == nullptr) {
            snprintf(path, sizeof(path), "%s%s", kChsFontDir, fileName);
            debugPrint("CHS: cannot open font %s\n", path);
            return nullptr;
        }

        int size = fileGetSize(stream);
        if (size <= 0) {
            fileClose(stream);
            return nullptr;
        }

        auto buffer = std::make_shared<std::vector<unsigned char>>(static_cast<size_t>(size));
        size_t read = fileRead(buffer->data(), 1, static_cast<size_t>(size), stream);
        fileClose(stream);

        if (static_cast<int>(read) != size) {
            return nullptr;
        }

        std::shared_ptr<const std::vector<unsigned char>> shared = std::move(buffer);
        gChsFontFileCache.emplace(std::move(resolvedKey), shared);
        return shared;
    }

    bool loadFont(int index, Config* config)
    {
        ChsFontDescriptor* desc = &(gChsFonts[index]);
        desc->loaded = false;
        desc->fileBuffer.reset();

        char section[32];
        snprintf(section, sizeof(section), "font%d", index);

        if (!configGetInt(config, section, "maxHeight", &(desc->maxHeight)) || desc->maxHeight <= 0) {
            return false;
        }
        // Only maxHeight and fileName are mandatory; the rest mirror the
        // fallout1-ce-chs font.ini keys but have sane defaults.
        configGetInt(config, section, "lineSpacing", &(desc->lineSpacing), 2);
        configGetInt(config, section, "wordSpacing", &(desc->wordSpacing), desc->maxHeight / 2);
        configGetInt(config, section, "letterSpacing", &(desc->letterSpacing), 0);
        configGetInt(config, section, "heightOffset", &(desc->heightOffset), 0);
        configGetInt(config, section, "warpMode", &(desc->warpMode), 0);
        configGetInt(config, section, "maxWidth", &(desc->maxWidth), desc->maxHeight);

        // The bundled font is the default Chinese reading experience. Enlarge
        // its glyphs and spacing together so dialogue remains comfortable
        // without double-scaling the surrounding mobile UI.
        if (compat_stricmp(gChsActiveFontDir, kCjkFontDir) == 0) {
            int percent = settings.touch.game_text_scale;
            desc->maxHeight = scaledMetric(desc->maxHeight, percent);
            desc->maxWidth = scaledMetric(desc->maxWidth, percent);
            desc->wordSpacing = scaledMetric(desc->wordSpacing, percent);
            desc->lineSpacing = scaledMetric(desc->lineSpacing, percent);
            desc->letterSpacing = scaledMetric(desc->letterSpacing, percent);
            desc->heightOffset = scaledMetric(desc->heightOffset, percent);
        }
        desc->maxHeight = std::max(1, desc->maxHeight);
        if (desc->maxWidth <= 0) {
            desc->maxWidth = desc->maxHeight;
        }
        if (desc->wordSpacing <= 0) {
            desc->wordSpacing = std::max(1, desc->maxHeight / 2);
        }
        if (desc->lineSpacing + desc->maxHeight + desc->heightOffset < 1) {
            desc->heightOffset = 1 - desc->maxHeight - desc->lineSpacing;
        }

        char* encodingName = nullptr;
        configGetString(config, section, "encoding", &encodingName, "GBK");
        desc->encoding = compat_stricmp(gChsActiveFontDir, kCjkFontDir) == 0
            ? (languageUsesTraditionalChinese() ? CjkEncoding::Big5 : CjkEncoding::Gbk)
            : cjkEncodingFromName(encodingName);

        char* fileName = nullptr;
        if (!configGetString(config, section, "fileName", &fileName) || fileName == nullptr || fileName[0] == '\0') {
            return false;
        }

        const char* selectedFile = fileName;
        if (compat_stricmp(gChsActiveFontDir, kCjkFontDir) == 0) {
            selectedFile = kFallbackFontFile;
        }

        desc->fileBuffer = loadFontData(selectedFile);
        if (!desc->fileBuffer || desc->fileBuffer->empty()) {
            if (compat_stricmp(selectedFile, kFallbackFontFile) != 0) {
                desc->fileBuffer = loadFontData(kFallbackFontFile);
                if (desc->fileBuffer && !desc->fileBuffer->empty()) {
                    debugPrint("CHS: font '%s' unavailable, falling back to %s\n", selectedFile, kFallbackFontFile);
                    selectedFile = kFallbackFontFile;
                } else {
                    return false;
                }
            } else {
                return false;
            }
        }
        if (gChsActiveFontFile[0] == '\0') {
            snprintf(gChsActiveFontFile, sizeof(gChsActiveFontFile), "%s", selectedFile);
        }

        int fontOffset = desc->fileBuffer->size() >= 12
            ? stbtt_GetFontOffsetForIndex(desc->fileBuffer->data(), 0)
            : -1;
        if (fontOffset < 0 || !stbtt_InitFont(&(desc->fontInfo), desc->fileBuffer->data(), fontOffset)) {
            debugPrint("CHS: font%d is not a usable TrueType font\n", index);
            desc->fileBuffer.reset();
            return false;
        }

        int ascent = 0;
        int descent = 0;
        int lineGap = 0;
        stbtt_GetFontVMetrics(&(desc->fontInfo), &ascent, &descent, &lineGap);
        float scale = stbtt_ScaleForPixelHeight(&(desc->fontInfo), static_cast<float>(desc->maxHeight));
        desc->baseline = static_cast<int>(ascent * scale + 0.5f);

        desc->loaded = true;
        return true;
    }

    void releaseFonts()
    {
        for (int index = 0; index < kChsFontCount; index++) {
            gChsFonts[index].glyphs.clear();
            gChsFonts[index].fileBuffer.reset();
            gChsFonts[index].loaded = false;
            gChsFonts[index].fontInfo = {};
        }
        gChsFontFileCache.clear();
        gChsCurrentFont = nullptr;
        gChsCurrentFontIndex = -1;
    }

    // --- FontManager callbacks -------------------------------------------

    void chsSetCurrentImpl(int font)
    {
        int index = font - kChsFontBase;
        if (index < 0 || index >= kChsFontCount) {
            return;
        }

        if (!gChsFonts[index].loaded) {
            // The engine asks for font numbers that a font pack may not
            // define. Pick the closest defined size instead of silently
            // keeping the previous one.
            int nearest = -1;
            int bestDistance = kChsFontCount;
            for (int candidate = 0; candidate < kChsFontCount; candidate++) {
                if (!gChsFonts[candidate].loaded) {
                    continue;
                }
                int distance = candidate > index ? candidate - index : index - candidate;
                if (distance < bestDistance) {
                    bestDistance = distance;
                    nearest = candidate;
                }
            }
            if (nearest == -1) {
                return;
            }
            index = nearest;
        }

        gChsCurrentFontIndex = index;
        gChsCurrentFont = &(gChsFonts[index]);
        gChsEncoding = gChsCurrentFont->encoding;
    }

    int chsGetStringWidthImpl(const char* string)
    {
        if (string == nullptr || gChsCurrentFont == nullptr) {
            return 0;
        }

        CjkEncoding encoding = effectiveStringEncoding(string);
        int width = 0;
        const char* p = string;
        while (*p != '\0') {
            char32_t cp;
            int length = decodeNextWithEncoding(p, encoding, &cp);
            if (length <= 0) {
                break;
            }
            width += characterAdvance(cp);
            p += length;
        }
        return width;
    }

    int chsGetLineHeightImpl()
    {
        if (gChsCurrentFont == nullptr) {
            return 0;
        }
        return std::max(1, gChsCurrentFont->lineSpacing + gChsCurrentFont->maxHeight + gChsCurrentFont->heightOffset);
    }

    int chsGetCharacterWidthImpl(int ch)
    {
        if (gChsCurrentFont == nullptr) {
            return 0;
        }

        // Callers pass a single byte here. For a GBK lead byte the full
        // character is two bytes wide, so report the full-width spacing.
        unsigned char byte = static_cast<unsigned char>(ch);
        if (byte == ' ') {
            return gChsCurrentFont->wordSpacing;
        }
        return gChsCurrentFont->wordSpacing + gChsCurrentFont->letterSpacing;
    }

    int chsGetMonospacedStringWidthImpl(const char* string)
    {
        return chsGetStringWidthImpl(string);
    }

    int chsGetLetterSpacingImpl()
    {
        return gChsCurrentFont != nullptr ? gChsCurrentFont->letterSpacing : 0;
    }

    int chsGetBufferSizeImpl(const char* string)
    {
        return chsGetStringWidthImpl(string) * chsGetLineHeightImpl();
    }

    int chsGetMonospacedCharacterWidthImpl()
    {
        if (gChsCurrentFont == nullptr) {
            return 0;
        }
        return std::max(1, gChsCurrentFont->lineSpacing + gChsCurrentFont->maxHeight);
    }

    void chsDrawImpl(unsigned char* buf, const char* string, int length, int pitch, ColorWithFlags color)
    {
        if (buf == nullptr || string == nullptr || length <= 0 || pitch <= 0 || gChsCurrentFont == nullptr) {
            return;
        }

        // The original font managers render the shadow by recursing with the
        // shadowed flag cleared, then continue with the main glyphs.
        if ((color & DRAW_TEXT_FLAG_SHADOWED) != 0) {
            int flags = static_cast<int>(color) & ~0xFF & ~static_cast<int>(DRAW_TEXT_FLAG_SHADOWED);
            ColorWithFlags shadowColor = COLOR_BLACK | static_cast<DrawTextFlags>(flags);
            chsDrawImpl(buf + pitch + 1, string, length, pitch, shadowColor);
        }

        Color paletteIndex = static_cast<Color>(static_cast<int>(color) & 0xFF);
        Color* palette = _getColorBlendTable(paletteIndex);
        if (palette == nullptr) {
            return;
        }

        CjkEncoding encoding = effectiveStringEncoding(string);
        int lineHeight = chsGetLineHeightImpl();
        int x = 0;
        const char* p = string;
        while (*p != '\0') {
            char32_t cp;
            int charLength = decodeNextWithEncoding(p, encoding, &cp);
            if (charLength <= 0) {
                break;
            }
            p += charLength;

            if (cp == U'\n' || cp == U'\r') {
                continue;
            }

            int advance = characterAdvance(cp);
            if (x + advance > length) {
                break;
            }

            if (cp != U' ') {
                const ChsGlyph* glyph = getGlyph(cp);
                if (glyph != nullptr && !glyph->pixels.empty()) {
                    int glyphX = x + glyph->xOffset;
                    int glyphY = gChsCurrentFont->baseline + glyph->yOffset;
                    for (int row = 0; row < glyph->height; row++) {
                        int y = glyphY + row;
                        if (y < 0 || y >= lineHeight) {
                            continue;
                        }
                        for (int column = 0; column < glyph->width; column++) {
                            int px = glyphX + column;
                            if (px < 0 || px >= length) {
                                continue;
                            }
                            unsigned char alpha = glyph->pixels[static_cast<size_t>(row) * glyph->width + column];
                            if (alpha == 0) {
                                continue;
                            }
                            unsigned char* dest = buf + static_cast<size_t>(y) * pitch + px;
                            *dest = palette[((alpha / 26) << 8) + *dest];
                        }
                    }
                }
            }

            x += advance;
        }

        if ((color & DRAW_TEXT_FLAG_UNDERLINED) != 0) {
            int underlineY = std::min(lineHeight - 1, gChsCurrentFont->maxHeight - 1);
            int underlineWidth = std::clamp(x, 0, length);
            if (underlineY >= 0 && lineHeight > 0 && underlineWidth > 0) {
                unsigned char* underlinePtr = buf + static_cast<size_t>(underlineY) * pitch;
                for (int index = 0; index < underlineWidth; index++) {
                    *underlinePtr++ = static_cast<unsigned char>(static_cast<int>(color) & 0xFF);
                }
            }
        }

        _freeColorBlendTable(paletteIndex);
    }

    // --- Kinsoku (禁则) ---------------------------------------------------
    //
    // Two typographic rules make or break Chinese line breaking:
    //   * 行首禁则 - a closing punctuation mark may not start a line.
    //   * 行尾禁则 - an opening bracket may not end a line.
    // Without them you get a lone "，" dangling at the left margin, which is
    // the single most obvious "this was translated by a script" tell.

    bool isNoStartChar(char32_t cp)
    {
        switch (cp) {
        // Full-width closing punctuation.
        case 0x3001: // 、
        case 0x3002: // 。
        case 0x3009: // 〉
        case 0x300B: // 》
        case 0x300D: // 」
        case 0x300F: // 』
        case 0x3011: // 】
        case 0x3015: // 〕
        case 0x3017: // 〗
        case 0xFF01: // ！
        case 0xFF09: // ）
        case 0xFF0C: // ，
        case 0xFF0E: // ．
        case 0xFF1A: // ：
        case 0xFF1B: // ；
        case 0xFF1F: // ？
        case 0xFF3D: // ］
        case 0xFF5D: // ｝
        case 0xFF05: // ％
        case 0x2019: // ’
        case 0x201D: // ”
        case 0x00B7: // ·
        case 0x2026: // …
        case 0x2014: // —
        case 0xFF5E: // ～
            return true;
        // The same marks in ASCII, for mixed text.
        case U',':
        case U'.':
        case U'!':
        case U'?':
        case U':':
        case U';':
        case U')':
        case U']':
        case U'}':
        case U'%':
        case U'\'':
        case U'"':
            return true;
        default:
            return false;
        }
    }

    bool isNoEndChar(char32_t cp)
    {
        switch (cp) {
        case 0x3008: // 〈
        case 0x300A: // 《
        case 0x300C: // 「
        case 0x300E: // 『
        case 0x3010: // 【
        case 0x3014: // 〔
        case 0x3016: // 〖
        case 0xFF08: // （
        case 0xFF3B: // ［
        case 0xFF5B: // ｛
        case 0x2018: // ‘
        case 0x201C: // “
        case U'(':
        case U'[':
        case U'{':
            return true;
        default:
            return false;
        }
    }

    // Start offset of the character that ends right before [offset]. Walks
    // forward from [lineStart] because GBK cannot be scanned backwards.
    int charStartBefore(const char* text, int lineStart, int offset, CjkEncoding encoding)
    {
        int lastStart = lineStart;
        int scan = lineStart;
        while (scan < offset) {
            char32_t cp;
            int length = decodeNextWithEncoding(text + scan, encoding, &cp);
            if (length <= 0) {
                break;
            }
            lastStart = scan;
            scan += length;
        }
        return lastStart;
    }

    // Nudges a line break so it does not violate the rules above. Returns a
    // position within (lineStart, breakAt].
    int kinsokuAdjust(const char* text, int lineStart, int breakAt, CjkEncoding encoding)
    {
        int guard = 4;
        while (breakAt > lineStart && guard-- > 0) {
            char32_t next = 0;
            int nextLength = decodeNextWithEncoding(text + breakAt, encoding, &next);

            int lastStart = charStartBefore(text, lineStart, breakAt, encoding);
            char32_t last = 0;
            decodeNextWithEncoding(text + lastStart, encoding, &last);

            bool badNext = nextLength > 0 && isNoStartChar(next);
            bool badLast = lastStart < breakAt && isNoEndChar(last);

            if (!badNext && !badLast) {
                break;
            }

            // Either pull the preceding character down so the punctuation is
            // no longer first on the next line, or pull a dangling opening
            // bracket down. Both are "break one character earlier".
            if (lastStart <= lineStart) {
                break;
            }
            breakAt = lastStart;
        }
        return breakAt;
    }

    bool isBreakOpportunity(char32_t cp, int charLength)
    {
        if (cp == U' ' || cp == U'-' || cp == U'\t') {
            return true;
        }
        // Breaking right after an opening bracket would leave it dangling at
        // the end of the line.
        if (isNoEndChar(cp)) {
            return false;
        }
        // CJK ideographs, kana, hangul and full-width punctuation can be
        // broken after any character. Latin runs are kept together.
        if (charLength > 1 || (cp >= 0x2E80 && cp <= 0xFEFF) || (cp >= 0xFF00 && cp <= 0xFFEF)) {
            return true;
        }
        return false;
    }

} // namespace

// --- Public API -----------------------------------------------------------

static bool loadFontPack(const CjkFontPack& pack)
{
    releaseFonts();
    snprintf(gChsActiveFontDir, sizeof(gChsActiveFontDir), "%s", pack.fontDir);

    Config config;
    if (!configInit(&config)) {
        return false;
    }

    if (!configRead(&config, pack.configPath, true)) {
        configFree(&config);
        return false;
    }

    int firstFont = -1;
    for (int index = 0; index < kChsFontCount; index++) {
        if (loadFont(index, &config) && firstFont == -1) {
            firstFont = index;
        }
    }
    configFree(&config);

    if (firstFont == -1) {
        debugPrint("CHS: font.ini found but no font could be loaded: %s\n", pack.configPath);
        releaseFonts();
        return false;
    }

    gChsCurrentFontIndex = firstFont;
    gChsCurrentFont = &(gChsFonts[firstFont]);
    gChsEncoding = gChsCurrentFont->encoding;
    return true;
}

static bool loadBuiltinFallbackFontPack()
{
    releaseFonts();
    snprintf(gChsActiveFontDir, sizeof(gChsActiveFontDir), "%s", kCjkFontDir);
    gChsActiveFontFile[0] = '\0';

    ChsFontDescriptor* desc = &(gChsFonts[1]);
    int percent = settings.touch.game_text_scale;
    desc->maxHeight = scaledMetric(13, percent);
    desc->maxWidth = scaledMetric(13, percent);
    desc->wordSpacing = std::max(desc->maxHeight / 2, 1);
    desc->lineSpacing = scaledMetric(2, percent);
    desc->letterSpacing = 0;
    desc->heightOffset = 0;
    desc->warpMode = 0;
    desc->encoding = languageUsesTraditionalChinese() ? CjkEncoding::Big5 : CjkEncoding::Gbk;

    desc->fileBuffer = loadFontData(kFallbackFontFile);
    if (!desc->fileBuffer || desc->fileBuffer->empty()) {
        releaseFonts();
        return false;
    }

    int fontOffset = desc->fileBuffer->size() >= 12
        ? stbtt_GetFontOffsetForIndex(desc->fileBuffer->data(), 0)
        : -1;
    if (fontOffset < 0 || stbtt_InitFont(&(desc->fontInfo), desc->fileBuffer->data(), fontOffset) == 0) {
        releaseFonts();
        return false;
    }

    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    stbtt_GetFontVMetrics(&(desc->fontInfo), &ascent, &descent, &lineGap);
    float scale = stbtt_ScaleForPixelHeight(&(desc->fontInfo), static_cast<float>(desc->maxHeight));
    desc->baseline = static_cast<int>(ascent * scale + 0.5f);
    desc->loaded = true;
    snprintf(gChsActiveFontFile, sizeof(gChsActiveFontFile), "%s", kFallbackFontFile);

    gChsCurrentFontIndex = 1;
    gChsCurrentFont = desc;
    gChsEncoding = desc->encoding;
    debugPrint("CHS: font.ini pack unavailable, using fallback TTF %s\n", kFallbackFontFile);
    return true;
}

int chsFontsInit()
{
    gChsActiveFontDir[0] = '\0';
    gChsActiveFontFile[0] = '\0';
    releaseFonts();

    CjkFontPack packs[4];
    size_t packCount = 0;
    if (languageUsesTraditionalChinese()) {
        packs[packCount++] = { kChtConfigPath, kChtFontDir, false };
        packs[packCount++] = { kChtLegacyConfigPath, kChtLegacyFontDir, false };
    } else if (languageUsesCjk()) {
        packs[packCount++] = { kChsConfigPath, kChsFontDir, false };
    }
    packs[packCount++] = { kChsLegacyConfigPath, kChsLegacyFontDir, false };
    if (languageUsesCjk()) {
        packs[packCount++] = { kCjkConfigPath, kCjkFontDir, true };
    }

    int selected = cjkFontPackLoadFirst(packs, packCount, loadFontPack);
    if (selected == -1 && !(languageUsesCjk() && loadBuiltinFallbackFontPack())) {
        debugPrint("CHS: no usable Chinese font pack\n");
        return -1; // No Chinese font pack installed - stock behaviour.
    }

    SavedFontCallbacks prevCallbacks;
    prevCallbacks.valid = true;
    prevCallbacks.font = gCurrentFont;
    prevCallbacks.drawText = fontDrawTextPtr;
    prevCallbacks.getLineHeight = fontGetLineHeight;
    prevCallbacks.getStringWidth = fontGetStringWidth;
    prevCallbacks.getCharacterWidth = fontGetCharacterWidth;
    prevCallbacks.getMonospacedStringWidth = fontGetMonospacedStringWidth;
    prevCallbacks.getLetterSpacing = fontGetLetterSpacing;
    prevCallbacks.getBufferSize = fontGetBufferSize;
    prevCallbacks.getMonospacedCharacterWidth = fontGetMonospacedCharacterWidth;
    prevCallbacks.wordWrap = fontWordWrap;

    gChsFontManager = {
        kChsFontBase,
        kChsFontMax,
        chsSetCurrentImpl,
        chsDrawImpl,
        chsGetLineHeightImpl,
        chsGetStringWidthImpl,
        chsGetCharacterWidthImpl,
        chsGetMonospacedStringWidthImpl,
        chsGetLetterSpacingImpl,
        chsGetBufferSizeImpl,
        chsGetMonospacedCharacterWidthImpl,
        chsWordWrap,
    };

    if (fontManagerAdd(&gChsFontManager) != 0) {
        debugPrint("CHS: could not register font manager\n");
        releaseFonts();
        return -1;
    }

    gPrevFontCallbacks = prevCallbacks;
    gChsFontManagerCountAfterAdd = gFontManagersCount;
    gChsActive = true;
    debugPrint("CHS: Chinese TrueType fonts enabled (encoding %s, dir %s, file %s)\n",
        gChsEncoding == CjkEncoding::Utf8 ? "UTF-8" : (gChsEncoding == CjkEncoding::Big5 ? "Big5" : "GBK"),
        gChsActiveFontDir,
        gChsActiveFontFile[0] != '\0' ? gChsActiveFontFile : "unknown");
    return 0;
}

void chsFontsExit()
{
    if (!gChsActive) {
        return;
    }
    gChsActive = false;

    if (gChsFontManagerCountAfterAdd > 0 && gFontManagersCount == gChsFontManagerCountAfterAdd) {
        gFontManagersCount--;
    }
    gChsFontManagerCountAfterAdd = -1;

    bool callbacksPointToChs = (fontDrawTextPtr == chsDrawImpl)
        || (fontGetLineHeight == chsGetLineHeightImpl)
        || (fontGetStringWidth == chsGetStringWidthImpl)
        || (fontGetCharacterWidth == chsGetCharacterWidthImpl)
        || (fontGetMonospacedStringWidth == chsGetMonospacedStringWidthImpl)
        || (fontGetLetterSpacing == chsGetLetterSpacingImpl)
        || (fontGetBufferSize == chsGetBufferSizeImpl)
        || (fontGetMonospacedCharacterWidth == chsGetMonospacedCharacterWidthImpl)
        || (fontWordWrap == chsWordWrap);

    if (callbacksPointToChs) {
        if (gPrevFontCallbacks.valid && gPrevFontCallbacks.font >= 0 && gPrevFontCallbacks.font < kChsFontBase) {
            fontSetCurrent(gPrevFontCallbacks.font);
        }
        if (fontDrawTextPtr == chsDrawImpl) {
            fontDrawTextPtr = (gPrevFontCallbacks.valid && gPrevFontCallbacks.drawText != chsDrawImpl) ? gPrevFontCallbacks.drawText : nullptr;
        }
        if (fontGetLineHeight == chsGetLineHeightImpl) {
            fontGetLineHeight = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getLineHeight != chsGetLineHeightImpl) ? gPrevFontCallbacks.getLineHeight : nullptr;
        }
        if (fontGetStringWidth == chsGetStringWidthImpl) {
            fontGetStringWidth = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getStringWidth != chsGetStringWidthImpl) ? gPrevFontCallbacks.getStringWidth : nullptr;
        }
        if (fontGetCharacterWidth == chsGetCharacterWidthImpl) {
            fontGetCharacterWidth = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getCharacterWidth != chsGetCharacterWidthImpl) ? gPrevFontCallbacks.getCharacterWidth : nullptr;
        }
        if (fontGetMonospacedStringWidth == chsGetMonospacedStringWidthImpl) {
            fontGetMonospacedStringWidth = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getMonospacedStringWidth != chsGetMonospacedStringWidthImpl) ? gPrevFontCallbacks.getMonospacedStringWidth : nullptr;
        }
        if (fontGetLetterSpacing == chsGetLetterSpacingImpl) {
            fontGetLetterSpacing = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getLetterSpacing != chsGetLetterSpacingImpl) ? gPrevFontCallbacks.getLetterSpacing : nullptr;
        }
        if (fontGetBufferSize == chsGetBufferSizeImpl) {
            fontGetBufferSize = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getBufferSize != chsGetBufferSizeImpl) ? gPrevFontCallbacks.getBufferSize : nullptr;
        }
        if (fontGetMonospacedCharacterWidth == chsGetMonospacedCharacterWidthImpl) {
            fontGetMonospacedCharacterWidth = (gPrevFontCallbacks.valid && gPrevFontCallbacks.getMonospacedCharacterWidth != chsGetMonospacedCharacterWidthImpl) ? gPrevFontCallbacks.getMonospacedCharacterWidth : nullptr;
        }
        if (fontWordWrap == chsWordWrap) {
            fontWordWrap = (gPrevFontCallbacks.valid && gPrevFontCallbacks.wordWrap != chsWordWrap) ? gPrevFontCallbacks.wordWrap : nullptr;
        }
        if (gCurrentFont >= kChsFontBase && gCurrentFont <= kChsFontMax) {
            gCurrentFont = (gPrevFontCallbacks.valid && gPrevFontCallbacks.font < kChsFontBase) ? gPrevFontCallbacks.font : -1;
        }
    }

    gPrevFontCallbacks = SavedFontCallbacks {};
    gChsFontManager = FontManager {};
    releaseFonts();
}

bool chsFontsActive()
{
    return gChsActive;
}

bool chsFontsTraditional()
{
    return gChsActive && gChsEncoding == CjkEncoding::Big5;
}

const char* chsFontEncodingName()
{
    return gChsEncoding == CjkEncoding::Big5 ? "Big5" : (gChsEncoding == CjkEncoding::Utf8 ? "UTF-8" : "GBK");
}

int chsCharLength(const char* text)
{
    char32_t cp;
    return decodeNext(text, &cp);
}

char32_t chsDecodeChar(const char* text, int* length)
{
    char32_t cp = 0;
    int consumed = decodeNext(text, &cp);
    if (length != nullptr) {
        *length = consumed;
    }
    return consumed == 0 ? 0 : cp;
}

std::u32string chsDecodeString(const char* text)
{
    std::u32string result;
    if (text == nullptr) {
        return result;
    }

    CjkEncoding encoding = effectiveStringEncoding(text);
    const char* p = text;
    while (*p != '\0') {
        char32_t cp;
        int consumed = decodeNextWithEncoding(p, encoding, &cp);
        if (consumed <= 0) {
            break;
        }
        if (cp == kChsKnob) {
            cp = 0x2022; // bullet
        }
        result.push_back(cp);
        p += consumed;
    }
    return result;
}

std::string chsEncodeString(const std::u32string& text)
{
    return cjkEncodeString(text, gChsEncoding);
}

size_t chsBuildLine(const char* text, int maxWidth, char* out, size_t outSize)
{
    if (text == nullptr || out == nullptr || outSize == 0) {
        return 0;
    }

    CjkEncoding encoding = effectiveStringEncoding(text);
    out[0] = '\0';
    size_t used = 0;
    const char* p = text;
    // Start of the character currently at the end of `out`, and where that
    // character begins inside `out`. Needed to undo one character for kinsoku.
    const char* prevCharSrc = text;
    size_t prevCharOut = 0;
    bool havePrev = false;

    while (*p != '\0') {
        char32_t cp;
        int charLength = decodeNextWithEncoding(p, encoding, &cp);
        if (charLength <= 0) {
            break;
        }
        if (used + static_cast<size_t>(charLength) + 1 > outSize) {
            break;
        }

        size_t outStart = used;
        const char* srcStart = p;

        memcpy(out + used, p, static_cast<size_t>(charLength));
        used += static_cast<size_t>(charLength);
        out[used] = '\0';

        if (maxWidth > 0 && fontGetStringWidth(out) > maxWidth) {
            // This character does not fit. By default it starts the next line.
            used = outStart;
            out[used] = '\0';

            if (isNoStartChar(cp) && havePrev) {
                // ...but a closing mark may not start a line, so the previous
                // character comes down with it.
                used = prevCharOut;
                out[used] = '\0';
            }

            if (used == 0) {
                // A single character wider than the available space: keep it
                // anyway so the caller always makes progress.
                const char* restart = p;
                if (isNoStartChar(cp) && havePrev) {
                    restart = prevCharSrc;
                }
                char32_t restartCp;
                int restartLength = decodeNextWithEncoding(restart, encoding, &restartCp);
                if (restartLength <= 0) {
                    restartLength = charLength;
                }
                memcpy(out, restart, static_cast<size_t>(restartLength));
                used = static_cast<size_t>(restartLength);
                out[used] = '\0';
                p = restart + restartLength;
            } else if (isNoStartChar(cp) && havePrev) {
                // Resume from the character we just moved down.
                p = prevCharSrc;
            }
            break;
        }

        prevCharSrc = srcStart;
        prevCharOut = outStart;
        havePrev = true;
        p += charLength;
    }

    return static_cast<size_t>(p - text);
}

int chsWordWrap(const char* string, int width, short* breakpoints, short* breakpointsLengthPtr)
{
    if (breakpoints == nullptr || breakpointsLengthPtr == nullptr) {
        return -1;
    }

    breakpoints[0] = 0;
    *breakpointsLengthPtr = 1;
    for (int index = 1; index < WORD_WRAP_MAX_COUNT; index++) {
        breakpoints[index] = -1;
    }

    if (string == nullptr || width <= 0) {
        breakpoints[1] = 0;
        *breakpointsLengthPtr = 2;
        return 0;
    }

    CjkEncoding encoding = effectiveStringEncoding(string);
    constexpr int kMaxBreakpointOffset = std::numeric_limits<short>::max();
    size_t rawLength = strlen(string);
    bool truncated = false;
    int length = 0;
    if (rawLength > static_cast<size_t>(kMaxBreakpointOffset)) {
        truncated = true;
        int scan = 0;
        while (scan < kMaxBreakpointOffset) {
            char32_t cp = 0;
            int charLen = decodeNextWithEncoding(string + scan, encoding, &cp);
            if (charLen <= 0 || scan + charLen > kMaxBreakpointOffset) {
                break;
            }
            scan += charLen;
        }
        length = scan;
    } else {
        length = static_cast<int>(rawLength);
    }

    if (!truncated && chsGetStringWidthImpl(string) <= width) {
        breakpoints[1] = static_cast<short>(length);
        *breakpointsLengthPtr = 2;
        return 0;
    }

    int accum = 0;
    int lastBreak = -1;
    int position = 0;

    while (position < length) {
        char32_t cp;
        int charLength = decodeNextWithEncoding(string + position, encoding, &cp);
        if (charLength <= 0 || position + charLength > length) {
            break;
        }

        int advance = characterAdvance(cp);
        int previousPosition = position;
        int lineStart = breakpoints[*breakpointsLengthPtr - 1];

        if (accum + advance > width) {
            if (*breakpointsLengthPtr == WORD_WRAP_MAX_COUNT) {
                return -1;
            }

            int breakAt = lastBreak > lineStart ? lastBreak : previousPosition;
            if (breakAt <= lineStart) {
                // Nothing fits on this line: consume one whole character.
                breakAt = previousPosition + charLength;
            } else {
                // Keep closing punctuation off the left margin and opening
                // brackets off the right one.
                breakAt = kinsokuAdjust(string, lineStart, breakAt, encoding);
            }

            breakpoints[*breakpointsLengthPtr] = static_cast<short>(breakAt);
            *breakpointsLengthPtr += 1;
            position = breakAt;
            accum = 0;
            lastBreak = -1;
            continue;
        }

        accum += advance;
        position += charLength;

        if (isBreakOpportunity(cp, charLength) && !(gChsCurrentFont != nullptr && gChsCurrentFont->warpMode == 1 && cp != U' ')) {
            lastBreak = position;
        }
    }

    if (*breakpointsLengthPtr == WORD_WRAP_MAX_COUNT) {
        return -1;
    }

    breakpoints[*breakpointsLengthPtr] = static_cast<short>(length);
    *breakpointsLengthPtr += 1;
    return truncated ? -1 : 0;
}

bool chsIsNoStartChar(char32_t codepoint)
{
    return isNoStartChar(codepoint);
}

bool chsIsNoEndChar(char32_t codepoint)
{
    return isNoEndChar(codepoint);
}

const unsigned char* chsFontData(int* size)
{
    if (!gChsActive || gChsCurrentFont == nullptr || !gChsCurrentFont->fileBuffer || gChsCurrentFont->fileBuffer->empty()) {
        if (size != nullptr) {
            *size = 0;
        }
        return nullptr;
    }
    if (size != nullptr) {
        *size = static_cast<int>(gChsCurrentFont->fileBuffer->size());
    }
    return gChsCurrentFont->fileBuffer->data();
}

} // namespace fallout
