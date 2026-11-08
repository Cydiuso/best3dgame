#include "renderer/Overlay.h"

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
        if ((c >> 6) != 0x2) break; // kein Folgebyte -> Zeichenanfang entfernt
    }
}

void Overlay::rect(float x, float y, float w, float h, uint32_t rgba) {
    if (w <= 0 || h <= 0 || (rgba & 0xFF) == 0) return;
    quads_.push_back({x, y, w, h, rgba, kSolid});
}

void Overlay::outline(float x, float y, float w, float h, float t, uint32_t rgba) {
    rect(x, y, w, t, rgba);
    rect(x, y + h - t, w, t, rgba);
    rect(x, y + t, t, h - 2 * t, rgba);
    rect(x + w - t, y + t, t, h - 2 * t, rgba);
}

float Overlay::textWidth(std::string_view utf8, float scale) {
    return (float)codepointCount(utf8) * kGlyphWidth * scale;
}

float Overlay::text(float x, float y, std::string_view utf8, uint32_t rgba, float scale, bool shadow) {
    // auf ganze Pixel, damit die Pixelschrift scharf bleibt
    x = std::round(x);
    y = std::round(y);
    const float w = kGlyphWidth * scale, h = kGlyphHeight * scale;
    const uint32_t alpha = rgba & 0xFF;
    const uint32_t shadowColor = (uint32_t)(alpha * 0.7f);

    float cx = x;
    for (size_t pos = 0; pos < utf8.size();) {
        char32_t cp = nextCodepoint(utf8, pos);
        // typografische Zeichen außerhalb von Latin-1 auf ähnliche abbilden
        switch (cp) {
        case 0x2013: case 0x2014: case 0x2212: cp = U'-'; break;  // Striche
        case 0x2018: case 0x2019: case 0x201A: cp = 0x27; break;  // einfache Anführungszeichen
        case 0x201C: case 0x201D: case 0x201E: cp = U'"'; break;  // doppelte Anführungszeichen
        case 0x2022: cp = 0xB7; break;                            // Aufzählungspunkt
        default: break;
        }
        uint32_t glyph = (cp >= 0x20 && cp < 0x7F) || (cp >= 0xA0 && cp <= 0xFF) ? (uint32_t)cp : (uint32_t)'?';
        if (glyph != ' ') {
            float off = std::max(1.0f, std::round(scale));
            if (shadow) quads_.push_back({cx + off, y + off, w, h, shadowColor, glyph});
            quads_.push_back({cx, y, w, h, rgba, glyph});
        }
        cx += w;
    }
    return cx - x;
}

float Overlay::textCentered(float centerX, float y, std::string_view utf8, uint32_t rgba, float scale, bool shadow) {
    return text(centerX - textWidth(utf8, scale) * 0.5f, y, utf8, rgba, scale, shadow);
}
