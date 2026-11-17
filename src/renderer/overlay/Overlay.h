#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "renderer/overlay/Font.h"

// 2D-Oberfläche über der 3D-Szene: Rechtecke und Text in Bildschirmpixeln (oben links = 0, 0).
// Das Spiel füllt sie pro Frame, der HudRenderer zeichnet sie in Reihenfolge.
// Farben sind sRGB als 0xRRGGBBAA. Jedes Rechteck liest aus dem Schrift-Atlas (siehe Font.h):
// Zeichen ihre Abdeckung, einfarbige Rechtecke einen weißen Block.
struct OverlayQuad {
    float    x, y, w, h;
    float    u0, v0, u1, v1; // Ausschnitt im Schrift-Atlas (0..1)
    uint32_t color;
};

class Overlay {
public:
    static constexpr float kLineHeight = 16; // Zeilenhöhe in Pixeln bei Maßstab 1

    // Zu Beginn jedes Frames: leert die Liste (und den Schrift-Atlas, falls er voll gelaufen ist)
    void clear() {
        quads_.clear();
        uiFont().resetIfFull();
    }

    void rect(float x, float y, float w, float h, uint32_t rgba);
    void outline(float x, float y, float w, float h, float thickness, uint32_t rgba);
    // Waagerechter Verlauf von leftRgba nach rightRgba (aus schmalen Streifen, steps Stück)
    // Farbbild aus dem Bild-Atlas (Renderer::uploadUiImages): Ausschnitt u0..u1, v0..v1 (0..1), mal tint (sRGB)
    void image(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF) {
        quads_.push_back({x, y, w, h, u0 + 2.0f, v0, u1 + 2.0f, v1, tint}); // u ab 2 = Bild-Atlas (hud.frag)
    }
    void gradientH(float x, float y, float w, float h, uint32_t leftRgba, uint32_t rightRgba, int steps = 32);

    // Text in UTF-8 (Zeichen außerhalb von Latin-1 werden zu '?'), y = Oberkante der Zeile.
    // Liefert die Breite in Pixeln.
    float text(float x, float y, std::string_view utf8, uint32_t rgba, float scale = 1, bool shadow = true,
               FontStyle style = FontStyle::Regular);
    float textCentered(float centerX, float y, std::string_view utf8, uint32_t rgba, float scale = 1,
                       bool shadow = true, FontStyle style = FontStyle::Regular);

    static float textWidth(std::string_view utf8, float scale = 1, FontStyle style = FontStyle::Regular);
    static float lineHeight(float scale = 1) { return kLineHeight * scale; }

    const std::vector<OverlayQuad>& quads() const { return quads_; }

private:
    std::vector<OverlayQuad> quads_;
};

// Hilfen für UTF-8-Texte
char32_t nextCodepoint(std::string_view text, size_t& pos);
size_t   codepointCount(std::string_view text);
void     popLastCodepoint(std::string& text);
