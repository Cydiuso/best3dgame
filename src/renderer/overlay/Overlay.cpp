#include "renderer/overlay/Overlay.h"

#include <algorithm>
#include <cmath>
#include <string>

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

// Latin-1 character that is drawn for a code point
uint32_t latin1Glyph(char32_t cp) {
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

// The light block (hud.frag reads it from the instances): quads of no area that carry numbers only. u0 12 marks them.
// [0]: screen pixels of the plane's origin and pixels per m (rect - append moves them with the rest), the number of
// lights and the depth (v0, u1, v1), the ambient light (fx); [1]: the direction towards the sun (v0, u1, v1) and its
// colour (fx), the shadow mask (w, h: its first column and row, angle, flags: its columns and rows, fx[3]: where its
// data quads begin, counted from [0]; 0 columns = none; two planes of bits one after the other, each a whole number
// of quads: what is solid, then what shades the sun only); then kMaxLights point lights: position and radius in pixels
// (rect), colour and strength (fx). Quads with u0 from 12 are never drawn (hud.vert)
int Overlay::lighting(const OverlayLighting& l) {
    const int block = (int)quads_.size() + 1;
    OverlayQuad head{l.originX, l.originY, l.pixelsPerMeter, 0, 12.0f, 0, l.depthTop, l.depthBottom, 0};
    std::copy(l.ambient, l.ambient + 3, head.fx);
    OverlayQuad sun{0, 0, 0, 0, 12.0f, l.sunDirection[0], l.sunDirection[1], l.sunDirection[2], 0};
    std::copy(l.sun, l.sun + 3, sun.fx);
    quads_.push_back(head);
    quads_.push_back(sun);
    for (int i = 0; i < kMaxLights; ++i) quads_.push_back({0, 0, 0, 0, 12.0f, 0, 0, 0, 0});
    return block;
}

void Overlay::shadowMask(int block, int col0, int row0, int cols, int rows, const std::vector<uint32_t>& solid,
                         const std::vector<uint32_t>& shade) {
    if (block <= 0 || (size_t)block + 1 + kMaxLights > quads_.size() || cols <= 0 || rows <= 0) return;
    const size_t count = (size_t)cols * (size_t)rows;
    if (solid.size() * 32 < count || shade.size() * 32 < count) return;
    const size_t first = quads_.size();
    // (13 numbers of a quad carry 16 bits each, as whole numbers - exact in a float; not u0 - the mark 13 -, the
    // colour - its bytes are turned for the GPU - nor light, which append moves)
    for (const std::vector<uint32_t>* plane : {&solid, &shade}) {
        const std::vector<uint32_t>& bits = *plane;
        for (size_t at = 0; at < count; at += kMaskBitsPerQuad) {
            float n[13] = {};
            for (int k = 0; k < 13; ++k) {
                uint32_t value = 0;
                for (int b = 0; b < 16; ++b) {
                    const size_t i = at + (size_t)(k * 16 + b);
                    if (i < count && (bits[i / 32] >> (i % 32) & 1u)) value |= 1u << b;
                }
                n[k] = (float)value;
            }
            OverlayQuad q{n[0], n[1], n[2], n[3], 13.0f, n[4], n[5], n[6], 0, n[7]};
            q.flags = n[8];
            std::copy(n + 9, n + 13, q.fx);
            quads_.push_back(q);
        }
    }
    OverlayQuad& sun = quads_[(size_t)block];
    sun.w = (float)col0;
    sun.h = (float)row0;
    sun.angle = (float)cols;
    sun.flags = (float)rows;
    sun.fx[3] = (float)(first - ((size_t)block - 1));
}

void Overlay::addLight(int block, float x, float y, float radius, const float color[3], float strength) {
    if (block <= 0 || (size_t)block + 1 + kMaxLights > quads_.size()) return;
    OverlayQuad& head = quads_[(size_t)block - 1];
    const int count = (int)head.v0;
    if (count >= kMaxLights || radius <= 0) return;
    OverlayQuad& light = quads_[(size_t)block + 1 + (size_t)count];
    light.x = x;
    light.y = y;
    light.w = radius;
    std::copy(color, color + 3, light.fx);
    light.fx[3] = strength;
    head.v0 = (float)(count + 1);
}
