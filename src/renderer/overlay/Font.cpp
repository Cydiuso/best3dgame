#include "renderer/overlay/Font.h"

#ifdef _WIN32
#include <windows.h>
#else
#ifndef __ANDROID__
#include <fontconfig/fontconfig.h>
#endif
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <array>
#include <filesystem>
#include <span>
#include <vector>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "core/InputCode.h"
#include "core/Log.h"
#include "core/Text.h"
#include "renderer/overlay/KeyPictures.h"

namespace {
// Font size (em) relative to the line height: this way the text looks about as large as the old pixel font
constexpr float kEmPerLine = 0.8f;
constexpr int   kPadding = 1; // pixels of spacing between the characters in the atlas (linear filtering bleeds otherwise)

// A rasterized character as the platform delivers it
struct RasterGlyph {
    int                  left = 0, top = 0; // bitmap relative to the pen: to the right / above the baseline (pixels)
    int                  w = 0, h = 0;
    int                  advance = 0;
    std::vector<uint8_t> coverage; // w * h, row by row from the top, 0..255
};
} // namespace

#ifdef _WIN32
// ---------------------------------------------------------------------------
// Windows: GDI delivers smoothed characters with 65 gray levels (GGO_GRAY8_BITMAP)
// ---------------------------------------------------------------------------
class FontAtlas::Rasterizer {
public:
    Rasterizer() {
        dc_ = CreateCompatibleDC(nullptr);
        if (!dc_) fatal("Could not create the font (GDI).");
    }
    ~Rasterizer() {
        SelectObject(dc_, GetStockObject(SYSTEM_FONT));
        if (font_) DeleteObject(font_);
        DeleteDC(dc_);
    }

    void setSize(FontStyle style, int emPixels) {
        // Segoe UI, Georgia and Consolas have been part of the system since Windows Vista
        const bool title = style == FontStyle::Title, mono = style == FontStyle::Mono;
        HFONT font = CreateFontW(-emPixels, 0, 0, 0, style == FontStyle::Regular || mono ? FW_NORMAL : FW_BOLD, FALSE, FALSE,
                                 FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                 (mono ? FIXED_PITCH : VARIABLE_PITCH) | (title ? FF_ROMAN : mono ? FF_MODERN : FF_SWISS),
                                 title ? L"Georgia" : mono ? L"Consolas" : L"Segoe UI");
        if (!font) fatal("Could not create the font (GDI).");
        SelectObject(dc_, font);
        if (font_) DeleteObject(font_);
        font_ = font;
    }

    bool render(char32_t c, RasterGlyph& out) {
        const MAT2 identity{{0, 1}, {0, 0}, {0, 0}, {0, 1}};
        GLYPHMETRICS gm{};
        const DWORD bytes = GetGlyphOutlineW(dc_, (UINT)c, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &identity);
        if (bytes == GDI_ERROR) return false;
        out.advance = gm.gmCellIncX;
        out.left = gm.gmptGlyphOrigin.x;
        out.top = gm.gmptGlyphOrigin.y;
        out.w = out.h = 0;
        out.coverage.clear();
        if (bytes == 0) return true; // space: only advance

        std::vector<uint8_t> raw(bytes);
        if (GetGlyphOutlineW(dc_, (UINT)c, GGO_GRAY8_BITMAP, &gm, bytes, raw.data(), &identity) == GDI_ERROR)
            return false;
        out.w = (int)gm.gmBlackBoxX;
        out.h = (int)gm.gmBlackBoxY;
        const int pitch = (out.w + 3) & ~3; // rows are aligned to 4 bytes
        out.coverage.resize((size_t)out.w * out.h);
        for (int y = 0; y < out.h; ++y)
            for (int x = 0; x < out.w; ++x)
                out.coverage[(size_t)y * out.w + x] = (uint8_t)((std::min)(255, raw[(size_t)y * pitch + x] * 255 / 64));
        return true;
    }

private:
    HDC   dc_ = nullptr;
    HFONT font_ = nullptr;
};

#else
// ---------------------------------------------------------------------------
// Linux: fontconfig finds the font file, FreeType rasterizes (light hinting: sharp but true to shape).
// Android: no fontconfig – the system fonts lie fixed in /system/fonts (Roboto, Noto Serif)
// ---------------------------------------------------------------------------
namespace {
struct FontFile {
    std::string path;
    int         index = 0;      // font collections (.ttc) contain several
    int         weight = 0;     // set a variable font (e.g. Roboto from Android 12 on) to this weight, 0 = leave as is
};

#ifdef __ANDROID__
FontFile findFontFile(FontStyle style) {
    // Candidates per style, preferred first; variable fonts get the weight via weight
    struct Candidate { const char* file; int weight; };
    static constexpr Candidate kRegular[] = {{"Roboto-Regular.ttf", 400}, {"RobotoStatic-Regular.ttf", 0},
                                             {"DroidSans.ttf", 0}};
    static constexpr Candidate kBold[] = {{"Roboto-Bold.ttf", 0}, {"RobotoStatic-Bold.ttf", 0},
                                          {"Roboto-Regular.ttf", 700}, {"DroidSans-Bold.ttf", 0}};
    static constexpr Candidate kTitle[] = {{"NotoSerif-Bold.ttf", 0}, {"NotoSerif-VF.ttf", 700},
                                           {"NotoSerif-Regular.ttf", 0}, {"Roboto-Regular.ttf", 700}};
    static constexpr Candidate kMono[] = {{"DroidSansMono.ttf", 0}, {"CutiveMono.ttf", 0}, {"Roboto-Regular.ttf", 400},
                                          {"RobotoStatic-Regular.ttf", 0}};
    const std::span<const Candidate> list = style == FontStyle::Regular ? std::span<const Candidate>(kRegular)
                                            : style == FontStyle::Bold  ? std::span<const Candidate>(kBold)
                                            : style == FontStyle::Mono  ? std::span<const Candidate>(kMono)
                                                                        : std::span<const Candidate>(kTitle);
    for (const Candidate& c : list) {
        const std::string path = std::string("/system/fonts/") + c.file;
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) return {path, 0, c.weight};
    }
    return {};
}
#else
FontFile findFontFile(FontStyle style) {
    const char* pattern = style == FontStyle::Regular ? "sans-serif"
                          : style == FontStyle::Bold  ? "sans-serif:bold"
                          : style == FontStyle::Mono  ? "monospace"
                                                      : "serif:bold";
    FontFile found;
    if (FcInit()) {
        FcPattern* p = FcNameParse(reinterpret_cast<const FcChar8*>(pattern));
        FcConfigSubstitute(nullptr, p, FcMatchPattern);
        FcDefaultSubstitute(p);
        FcResult result = FcResultNoMatch;
        if (FcPattern* match = FcFontMatch(nullptr, p, &result)) {
            FcChar8* path = nullptr;
            if (FcPatternGetString(match, FC_FILE, 0, &path) == FcResultMatch && path)
                found.path = reinterpret_cast<const char*>(path);
            FcPatternGetInteger(match, FC_INDEX, 0, &found.index);
            FcPatternDestroy(match);
        }
        FcPatternDestroy(p);
    }
    return found;
}
#endif

// Set a variable font to a weight (axis "wght"); other axes stay at the default
void setFontWeight(FT_Library library, FT_Face face, int weight) {
    if (weight <= 0 || !FT_HAS_MULTIPLE_MASTERS(face)) return;
    FT_MM_Var* mm = nullptr;
    if (FT_Get_MM_Var(face, &mm) != 0) return;
    std::vector<FT_Fixed> coords(mm->num_axis);
    for (FT_UInt i = 0; i < mm->num_axis; ++i) {
        const FT_Var_Axis& axis = mm->axis[i];
        coords[i] = axis.tag == FT_MAKE_TAG('w', 'g', 'h', 't')
                        ? std::clamp<FT_Fixed>((FT_Fixed)weight << 16, axis.minimum, axis.maximum)
                        : axis.def;
    }
    FT_Set_Var_Design_Coordinates(face, mm->num_axis, coords.data());
    FT_Done_MM_Var(library, mm);
}
} // namespace

class FontAtlas::Rasterizer {
public:
    Rasterizer() {
        if (FT_Init_FreeType(&library_) != 0) fatal("Could not initialize FreeType.");
    }
    ~Rasterizer() {
        for (FT_Face face : faces_)
            if (face) FT_Done_Face(face);
        FT_Done_FreeType(library_);
    }

    void setSize(FontStyle style, int emPixels) {
        FT_Face& face = faces_[(size_t)style];
        if (!face) face = openFace(style);
        if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)emPixels) != 0) fatal("Font size {} not possible.", emPixels);
        current_ = face;
    }

    bool render(char32_t c, RasterGlyph& out) {
        if (FT_Get_Char_Index(current_, (FT_ULong)c) == 0) return false;
        if (FT_Load_Char(current_, (FT_ULong)c, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT) != 0) return false;
        const FT_GlyphSlot slot = current_->glyph;
        const FT_Bitmap&   bm = slot->bitmap;
        out.advance = (int)std::lround(slot->advance.x / 64.0);
        out.left = slot->bitmap_left;
        out.top = slot->bitmap_top;
        out.w = (int)bm.width;
        out.h = (int)bm.rows;
        out.coverage.resize((size_t)out.w * out.h);
        for (int y = 0; y < out.h; ++y) {
            const unsigned char* line = bm.buffer + (ptrdiff_t)y * bm.pitch;
            for (int x = 0; x < out.w; ++x) {
                // Bitmap fonts deliver 1 bit per pixel, vector fonts 8 bits
                const bool mono = bm.pixel_mode == FT_PIXEL_MODE_MONO;
                out.coverage[(size_t)y * out.w + x] = mono ? ((line[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0) : line[x];
            }
        }
        return true;
    }

private:
    FT_Face openFace(FontStyle style) {
        const FontFile file = findFontFile(style);
        if (file.path.empty()) fatal("No font found (style {}).", (int)style);
        FT_Face face = nullptr;
        if (FT_New_Face(library_, file.path.c_str(), file.index, &face) != 0)
            fatal("Could not load font {}.", file.path);
        setFontWeight(library_, face, file.weight);
        logInfo("Font (style {}): {} {} ({})", (int)style, face->family_name ? face->family_name : "?",
                face->style_name ? face->style_name : "", file.path);
        return face;
    }

    FT_Library             library_ = nullptr;
    std::array<FT_Face, 4> faces_{}; // per FontStyle
    FT_Face                current_ = nullptr;
};
#endif

// ---------------------------------------------------------------------------
// Atlas
// ---------------------------------------------------------------------------
FontAtlas::FontAtlas() : rasterizer_(std::make_unique<Rasterizer>()), pixels_((size_t)kSize * kSize, 0) {
    // white block for rectangles (see kWhiteUv), characters start to the right of it
    for (int y = 0; y < 4; ++y) std::memset(&pixels_[(size_t)y * kSize], 255, 4);
    shelfX_ = 4 + kPadding;
    dirtyY0_ = 0;
    dirtyY1_ = 4;
}

void FontAtlas::resetIfFull() {
    if (!full_) return;
    logInfo("Font atlas was full - rebuilding it.");
    sizes_.clear();
    std::fill(pixels_.begin() + (ptrdiff_t)kSize * 4, pixels_.end(), (uint8_t)0); // white block stays
    for (int y = 0; y < 4; ++y) std::memset(&pixels_[(size_t)y * kSize + 4], 0, kSize - 4);
    shelfX_ = 4 + kPadding;
    shelfY_ = shelfH_ = 0;
    full_ = false;
    dirtyY0_ = 0; // upload everything anew (only once, afterwards only new rows again)
    dirtyY1_ = kSize;
}

FontAtlas::~FontAtlas() = default;

FontSize& FontAtlas::get(FontStyle style, int lineHeight) {
    lineHeight = std::max(lineHeight, 6);
    std::unique_ptr<FontSize>& entry = sizes_[{style, lineHeight}];
    if (!entry) {
        entry = std::make_unique<FontSize>();
        entry->style = style;
        entry->lineHeight = lineHeight;
        prepare(*entry);
    }
    return *entry;
}

const GlyphInfo& FontAtlas::glyph(FontSize& size, uint32_t c) {
    if (keyPictureOf(c).code) return keyGlyph(size, c);
    c &= 0xFF;
    if (!size.glyphs[c].loaded) rasterizeGlyph(size, c);
    return size.glyphs[c];
}

bool FontAtlas::takeDirtyRows(int& y0, int& y1) {
    if (dirtyY1_ <= dirtyY0_) return false;
    y0 = dirtyY0_;
    y1 = dirtyY1_;
    dirtyY0_ = dirtyY1_ = 0;
    return true;
}

bool FontAtlas::place(int w, int h, int& x, int& y) {
    if (shelfX_ + w > kSize) { // shelf full: start a new one below
        shelfY_ += shelfH_ + kPadding;
        shelfX_ = 0;
        shelfH_ = 0;
    }
    if (w > kSize || shelfY_ + h > kSize) return false;
    x = shelfX_;
    y = shelfY_;
    shelfX_ += w + kPadding;
    shelfH_ = std::max(shelfH_, h);
    return true;
}

void FontAtlas::useSize(FontStyle style, int emPixels) {
    if (rasterEm_ == emPixels && rasterStyle_ == style) return;
    rasterizer_->setSize(style, emPixels);
    rasterStyle_ = style;
    rasterEm_ = emPixels;
}

void FontAtlas::prepare(FontSize& size) {
    const int line = size.lineHeight;
    size.emPixels = std::max(4, (int)std::lround(line * kEmPerLine));
    useSize(size.style, size.emPixels);
    // Place the baseline so capital letters sit vertically centered in the line (buttons and labels then look balanced,
    // no matter which font the system delivers)
    RasterGlyph glyph;
    const int capHeight = rasterizer_->render(U'H', glyph) ? glyph.top : (int)std::lround(line * 0.55f);
    size.baseline = (line + capHeight + 1) / 2;
}

void FontAtlas::rasterizeGlyph(FontSize& size, uint32_t c) {
    GlyphInfo& info = size.glyphs[c];
    info.loaded = true;
    const bool control = c < 0x20 || (c >= 0x7F && c < 0xA0);
    useSize(size.style, size.emPixels);
    RasterGlyph raster;
    if (control || !rasterizer_->render((char32_t)c, raster)) {
        // Characters without a glyph in the font show '?'
        if (c != '?') info = FontAtlas::glyph(size, '?');
        return;
    }
    info.advance = (int16_t)raster.advance;
    info.offsetX = (int16_t)raster.left;
    info.offsetY = (int16_t)(size.baseline - raster.top);
    store(info, raster.coverage.data(), raster.w, raster.h);
}

void FontAtlas::store(GlyphInfo& info, const uint8_t* coverage, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x = 0, y = 0;
    if (!place(w, h, x, y)) {
        full_ = true; // this character is missing until the next frame, then the atlas is rebuilt
        return;
    }
    for (int row = 0; row < h; ++row)
        std::memcpy(&pixels_[(size_t)(y + row) * kSize + x], coverage + (size_t)row * w, (size_t)w);
    info.x = (int16_t)x;
    info.y = (int16_t)y;
    info.w = (int16_t)w;
    info.h = (int16_t)h;
    if (dirtyY1_ <= dirtyY0_) {
        dirtyY0_ = y;
        dirtyY1_ = y + h;
    } else {
        dirtyY0_ = std::min(dirtyY0_, y);
        dirtyY1_ = std::max(dirtyY1_, y + h);
    }
}

const GlyphInfo& FontAtlas::keyGlyph(FontSize& size, uint32_t c) {
    if (keyLanguage_ != currentLanguage()) { // (words stand on some caps)
        keyLanguage_ = currentLanguage();
        for (auto& [_, known] : sizes_) known->keys.clear();
    }
    GlyphInfo& info = size.keys[c];
    if (info.loaded) return info;
    info.loaded = true;
    // A word of the interface font as one bitmap, cut to its ink
    const KeyLetters letters = [this](std::string_view text, int em) {
        useSize(FontStyle::Bold, em);
        std::vector<RasterGlyph> glyphs;
        int pen = 0, left = 0, right = 0, top = -(1 << 20), bottom = 1 << 20; // (top and bottom above the baseline)
        for (size_t pos = 0; pos < text.size();) {
            char32_t letter = (unsigned char)text[pos++]; // (Latin-1 in UTF-8: two bytes at most)
            if (letter >= 0xC0 && pos < text.size()) letter = (letter & 0x1F) << 6 | ((unsigned char)text[pos++] & 0x3F);
            RasterGlyph g;
            if (!rasterizer_->render(letter, g)) continue;
            g.left += pen;
            pen += g.advance;
            if (g.w > 0) {
                left = glyphs.empty() ? g.left : std::min(left, g.left);
                right = std::max(right, g.left + g.w);
                top = std::max(top, g.top), bottom = std::min(bottom, g.top - g.h);
                glyphs.push_back(std::move(g));
            }
        }
        KeyBitmap word;
        if (glyphs.empty()) return word;
        word.w = right - left, word.h = top - bottom, word.below = std::max(0, -bottom);
        word.coverage.assign((size_t)(word.w * word.h), 0);
        for (const RasterGlyph& g : glyphs)
            for (int y = 0; y < g.h; ++y)
                for (int x = 0; x < g.w; ++x) {
                    uint8_t& pixel = word.coverage[(size_t)((top - g.top + y) * word.w + g.left - left + x)];
                    pixel = std::max(pixel, g.coverage[(size_t)(y * g.w + x)]);
                }
        return word;
    };
    const KeyBitmap picture = drawKeyPicture(keyPictureOf(c), size.lineHeight, letters);
    const int beside = std::max(1, (int)std::lround((float)size.lineHeight * 0.06f)); // a little room on both sides
    info.offsetX = (int16_t)beside;
    info.offsetY = (int16_t)((size.lineHeight - picture.h) / 2);
    info.advance = (int16_t)(picture.w + 2 * beside);
    store(info, picture.coverage.data(), picture.w, picture.h);
    return info;
}

FontAtlas& uiFont() {
    static FontAtlas atlas; // on first use (only then is a font searched)
    return atlas;
}
