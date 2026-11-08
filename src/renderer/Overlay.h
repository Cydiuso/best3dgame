#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// 2D-Oberfläche über der 3D-Szene: Rechtecke und Text in Bildschirmpixeln (oben links = 0, 0).
// Das Spiel füllt sie pro Frame, der HudRenderer zeichnet sie in Reihenfolge.
// Farben sind sRGB als 0xRRGGBBAA.
struct OverlayQuad {
    float    x, y, w, h;
    uint32_t color;
    uint32_t glyph; // Latin-1-Zeichencode oder kSolid
};

class Overlay {
public:
    static constexpr int      kGlyphWidth = 8;   // Zeichenzelle in Font-Pixeln
    static constexpr int      kGlyphHeight = 16;
    static constexpr uint32_t kSolid = 0xFFFFFFFF;

    void clear() { quads_.clear(); }

    void rect(float x, float y, float w, float h, uint32_t rgba);
    void outline(float x, float y, float w, float h, float thickness, uint32_t rgba);

    // Text in UTF-8 (Zeichen außerhalb von Latin-1 werden zu '?'). Liefert die Breite in Pixeln.
    float text(float x, float y, std::string_view utf8, uint32_t rgba, float scale = 1, bool shadow = true);
    float textCentered(float centerX, float y, std::string_view utf8, uint32_t rgba, float scale = 1, bool shadow = true);

    static float textWidth(std::string_view utf8, float scale = 1);
    static float lineHeight(float scale = 1) { return kGlyphHeight * scale; }

    const std::vector<OverlayQuad>& quads() const { return quads_; }

private:
    std::vector<OverlayQuad> quads_;
};

// Hilfen für UTF-8-Texte
char32_t nextCodepoint(std::string_view text, size_t& pos);
size_t   codepointCount(std::string_view text);
void     popLastCodepoint(std::string& text);
