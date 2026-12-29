#include "renderer/overlay/Overlay.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "core/InputCode.h"

char32_t nextCodepoint(std::string_view text, size_t& pos) {
    auto byte = [&](size_t i) { return i < text.size() ? (unsigned char)text[i] : 0u; };
    unsigned c = byte(pos);
    if (c < 0x80) {
        pos += 1;
        return c;
    }
    int len = (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    char32_t cp = len == 2 ? c & 0x1F : len == 3 ? c & 0x0F : c & 0x07;
    for (int k = 1; k < len; ++k) {
        unsigned b = byte(pos + k);
        if ((b >> 6) != 0x2) {
            pos += 1;
            return U'?';
        }
        cp = (cp << 6) | (b & 0x3F);
    }
    pos += len;
    return len == 1 ? U'?' : cp;
}

size_t codepointCount(std::string_view text) {
    size_t n = 0;
    for (size_t pos = 0; pos < text.size(); ++n) nextCodepoint(text, pos);
    return n;
}

void popLastCodepoint(std::string& text) {
    while (!text.empty()) {
        unsigned char c = (unsigned char)text.back();
        text.pop_back();
        if ((c >> 6) != 0x2) break; // no continuation byte -> remove the start of the character
    }
}

namespace {
// Pixel-exact line height of the rasterized font for a scale
// Pixel-exact line height of the rasterized font for a scale. Large fonts rounded to even pixels: the difference cannot
// be seen, but it saves sizes in the atlas
int pixelLineHeight(float scale) {
    const int px = (int)std::lround(Overlay::lineHeight(scale)); // with the font size factor
    return px > 24 ? px & ~1 : px;
}

// Latin-1 character that is drawn for a code point; the picture of a key stays what it is (core/InputCode.h)
uint32_t latin1Glyph(char32_t cp) {
    if (keyPictureOf(cp).code) return (uint32_t)cp;
    // map typographic characters outside Latin-1 onto similar ones
    switch (cp) {
    case 0x2013: case 0x2014: case 0x2212: cp = U'-'; break;  // dashes
    case 0x2018: case 0x2019: case 0x201A: cp = 0x27; break;  // single quotes
    case 0x201C: case 0x201D: case 0x201E: cp = U'"'; break;  // double quotes
    case 0x2022: cp = 0xB7; break;                            // bullet
    default: break;
    }
    return (cp >= 0x20 && cp < 0x7F) || (cp >= 0xA0 && cp <= 0xFF) ? (uint32_t)cp : (uint32_t)'?';
}
} // namespace

void Overlay::rect(float x, float y, float w, float h, uint32_t rgba) {
    if (w <= 0 || h <= 0 || (rgba & 0xFF) == 0) return;
    constexpr float uv = FontAtlas::kWhiteUv;
    push({x, y, w, h, uv, uv, uv, uv, rgba});
}

void Overlay::roundedRect(float x, float y, float w, float h, float radius, uint32_t rgba,
                          float stroke, float share) {
    if (w <= 0 || h <= 0 || share <= 0 || (rgba & 0xFF) == 0) return;
    const float half = std::min(w, h) * .5f;
    // A stroke covering the whole interior is a fill, including its centre.
    if (stroke >= half) stroke = 0;
    push({x, y, w, h, -1, std::clamp(radius, 0.f, half), stroke, std::min(1.f, share), rgba});
}

void Overlay::outline(float x, float y, float w, float h, float t, uint32_t rgba) {
    rect(x, y, w, t, rgba);
    rect(x, y + h - t, w, t, rgba);
    rect(x, y + t, t, h - 2 * t, rgba);
    rect(x + w - t, y + t, t, h - 2 * t, rgba);
}

void Overlay::gradientH(float x, float y, float w, float h, uint32_t leftRgba, uint32_t rightRgba, int steps) {
    auto channel = [](uint32_t c, int shift) { return (float)((c >> shift) & 0xFF); };
    const float stripW = w / (float)steps;
    for (int i = 0; i < steps; ++i) {
        const float t = ((float)i + 0.5f) / (float)steps;
        uint32_t c = 0;
        for (int shift = 0; shift < 32; shift += 8)
            c |= (uint32_t)std::lround(channel(leftRgba, shift) + (channel(rightRgba, shift) - channel(leftRgba, shift)) * t)
                 << shift;
        // Put the strips on whole pixels so no gaps flicker
        const float x0 = std::round(x + stripW * (float)i), x1 = std::round(x + stripW * (float)(i + 1));
        rect(x0, y, x1 - x0, h, c);
    }
}

void Overlay::gradientV(float x, float y, float w, float h, uint32_t topRgba, uint32_t bottomRgba, int steps) {
    auto channel = [](uint32_t c, int shift) { return (float)((c >> shift) & 0xFF); };
    const float stripH = h / (float)steps;
    for (int i = 0; i < steps; ++i) {
        const float t = ((float)i + 0.5f) / (float)steps;
        uint32_t c = 0;
        for (int shift = 0; shift < 32; shift += 8)
            c |= (uint32_t)std::lround(channel(topRgba, shift) + (channel(bottomRgba, shift) - channel(topRgba, shift)) * t)
                 << shift;
        const float y0 = std::round(y + stripH * (float)i), y1 = std::round(y + stripH * (float)(i + 1));
        rect(x, y0, w, y1 - y0, c);
    }
}

std::string Overlay::fitted(std::string_view utf8, float maxWidth, float scale, FontStyle style) {
    std::string shown(utf8);
    if (textWidth(shown, scale, style) <= maxWidth) return shown;
    while (!shown.empty() && textWidth(shown + "...", scale, style) > maxWidth) popLastCodepoint(shown);
    return shown + "...";
}

float Overlay::textWidth(std::string_view utf8, float scale, FontStyle style) {
    FontAtlas& atlas = uiFont();
    FontSize& font = atlas.get(style, pixelLineHeight(scale));
    float w = 0;
    for (size_t pos = 0; pos < utf8.size();) w += atlas.glyph(font, latin1Glyph(nextCodepoint(utf8, pos))).advance;
    return w;
}

float Overlay::text(float x, float y, std::string_view utf8, uint32_t rgba, float scale, bool shadow, FontStyle style) {
    FontAtlas& atlas = uiFont();
    FontSize& font = atlas.get(style, pixelLineHeight(scale));
    // on whole pixels so the characters come 1:1 from the atlas and stay sharp
    x = std::round(x);
    y = std::round(y);
    const uint32_t alpha = rgba & 0xFF;
    const uint32_t shadowColor = (uint32_t)(alpha * 0.75f);
    const float    off = std::max(1.0f, std::round(scale));
    constexpr float texel = 1.0f / FontAtlas::kSize;

    float cx = x;
    for (size_t pos = 0; pos < utf8.size();) {
        const GlyphInfo& g = atlas.glyph(font, latin1Glyph(nextCodepoint(utf8, pos)));
        if (g.w > 0) {
            const float gx = cx + g.offsetX, gy = y + g.offsetY;
            const float u0 = g.x * texel, v0 = g.y * texel, u1 = (g.x + g.w) * texel, v1 = (g.y + g.h) * texel;
            if (shadow && shadows_) quads_.push_back({gx + off, gy + off, (float)g.w, (float)g.h, u0, v0, u1, v1, shadowColor});
            quads_.push_back({gx, gy, (float)g.w, (float)g.h, u0, v0, u1, v1, rgba});
        }
        cx += g.advance;
    }
    return cx - x;
}

float Overlay::textCentered(float centerX, float y, std::string_view utf8, uint32_t rgba, float scale, bool shadow,
                            FontStyle style) {
    return text(centerX - textWidth(utf8, scale, style) * 0.5f, y, utf8, rgba, scale, shadow, style);
}
