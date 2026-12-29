#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Font of the UI: smoothed proportional font instead of a pixel font.
// The characters 0x20..0xFF (Latin-1) are rasterized per style and line height on first use and packed into a
// gray-level atlas (coverage 0..255). The HudRenderer uploads changed rows of the atlas to the GPU.
// Per session there are only a few sizes (UI scale x 1..4), after that the atlas no longer changes.
//
// Rasterizing uses what the system brings along: GDI on Windows (Segoe UI, Georgia, Consolas), FreeType on Linux with the fonts
// fontconfig picks for "sans-serif" / "serif" / "monospace".
enum class FontStyle : uint8_t {
    Regular, // body text
    Bold,    // buttons, headings of small sections
    Title,   // large titles (serif font, bold)
    Mono,    // source code: every character has the same width
};

struct GlyphInfo {
    int16_t x = 0, y = 0;           // position in the atlas (pixels)
    int16_t w = 0, h = 0;           // size of the bitmap (pixels), 0 = nothing to draw (e.g. space)
    int16_t offsetX = 0, offsetY = 0; // bitmap relative to the pen (x) and the top of the text line (y)
    int16_t advance = 0;            // pen advance (pixels)
    bool    loaded = false;         // already rasterized (characters only go into the atlas when needed)
};

// One font size: Latin-1 characters for a text line of lineHeight pixels. Every character is only rasterized when it is
// needed (FontAtlas::glyph) – a large font (fullscreen in 4K, large UI) thus only occupies room for the characters that
// really occur, instead of all 224.
struct FontSize {
    FontStyle                  style = FontStyle::Regular;
    int                        lineHeight = 0;
    int                        emPixels = 0; // font size for the rasterizer
    int                        baseline = 0; // baseline from the top of the line (pixels)
    std::array<GlyphInfo, 256> glyphs{};
    std::map<uint32_t, GlyphInfo> keys; // pictures of keys that stand in texts
};

class FontAtlas {
public:
    static constexpr int kSize = 2048; // atlas: kSize x kSize bytes (4 MB)
    // Center of a white 4x4 block at the top left: rectangles read there, so everything works with one pipeline
    static constexpr float kWhiteUv = 2.0f / kSize;

    FontAtlas();
    ~FontAtlas();
    FontAtlas(const FontAtlas&) = delete;
    FontAtlas& operator=(const FontAtlas&) = delete;

    // Creates the size on the first call; the reference stays valid until the next resetIfFull
    FontSize& get(FontStyle style, int lineHeight);
    // Character c of this size (Latin-1, or the picture of a key: core/InputCode.h keyPictureOf); rasterizes it into the
    // atlas the first time
    const GlyphInfo& glyph(FontSize& size, uint32_t c);

    const std::vector<uint8_t>& pixels() const { return pixels_; }
    // Returns the rows [y0, y1) of the atlas changed since the last call; false if nothing changed
    bool takeDirtyRows(int& y0, int& y1);
    // If the atlas has run full (many window sizes over a long time), discard everything: the sizes in use are
    // rasterized anew afterwards. Only call between two frames (references from get() become invalid).
    void resetIfFull();

private:
    class Rasterizer; // per platform: GDI or FreeType (Font.cpp)

    void prepare(FontSize& size);                 // determine font size and baseline
    void rasterizeGlyph(FontSize& size, uint32_t c);
    const GlyphInfo& keyGlyph(FontSize& size, uint32_t c); // the picture of a key (KeyPictures.h)
    void store(GlyphInfo& info, const uint8_t* coverage, int w, int h); // into the atlas
    void useSize(FontStyle style, int emPixels); // only switch the rasterizer if necessary
    bool place(int w, int h, int& x, int& y); // find room in the atlas (shelves from left to right)

    std::unique_ptr<Rasterizer>                               rasterizer_;
    std::map<std::pair<FontStyle, int>, std::unique_ptr<FontSize>> sizes_;
    std::vector<uint8_t>                                      pixels_;
    int  shelfX_ = 0, shelfY_ = 0, shelfH_ = 0; // current shelf while packing
    int  dirtyY0_ = 0, dirtyY1_ = 0;            // rows changed since the last upload
    bool full_ = false;                         // overflowed: start over at the next resetIfFull
    FontStyle rasterStyle_ = FontStyle::Regular; // what the rasterizer is currently set to
    int       rasterEm_ = 0;
    std::string keyLanguage_; // of the words on the caps of the keys
};

// The one atlas of the game: Overlay (text widths, placing characters) and HudRenderer (texture) share it.
// Only use in the main thread of the game (the server needs no font).
FontAtlas& uiFont();
