#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "renderer/overlay/Font.h"

// 2D UI over the 3D scene: rectangles and text in screen pixels (top left = 0, 0).
// The game fills it per frame, the HudRenderer draws it in order.
// Colors are sRGB as 0xRRGGBBAA. Every rectangle reads from the font atlas (see Font.h): characters their coverage,
// plain rectangles a white block.
struct OverlayQuad {
    float    x, y, w, h;
    float    u0, v0, u1, v1; // section in the font atlas (0..1)
    uint32_t color;
    float    angle = 0;      // turned about its center, radians, clockwise on the screen (an image of a screen rune)
    // Only a haze (Overlay::haze): the point of the plane of a map in 2D at its top left corner (m), screen pixels per
    // m, time (s) - the shader works out where on the map each of its pixels lies, so the haze sticks to the map
    float    fx[4] = {0, 0, 0, 0};
};

class Overlay {
public:
    static constexpr float kLineHeight = 16; // line height in pixels at scale 1

    // At the start of every frame: clears the list (and the font atlas if it has run full)
    void clear() {
        quads_.clear();
        uiFont().resetIfFull();
    }

    void rect(float x, float y, float w, float h, uint32_t rgba);
    void outline(float x, float y, float w, float h, float thickness, uint32_t rgba);
    // Horizontal gradient from leftRgba to rightRgba (made of narrow strips, steps pieces)
    // Color image from the image atlas (Renderer::uploadUiImages): section u0..u1, v0..v1 (0..1), times tint (sRGB)
    void image(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF) {
        quads_.push_back({x, y, w, h, u0 + 2.0f, v0, u1 + 2.0f, v1, tint}); // u from 2 = image atlas (hud.frag)
    }
    // Color image from the sprite atlas (Renderer::uploadScreenSprites: what a screen rune draws), like image()
    // (angle: turned about its center, radians clockwise; u0 > u1 mirrors it)
    void sprite(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF,
                float angle = 0) {
        quads_.push_back({x, y, w, h, u0 + 4.0f, v0, u1 + 4.0f, v1, tint, angle}); // u from 4 = sprite atlas (hud.frag)
    }
    // As sprite(), but without filtering: every pixel of the picture stays a sharp square (pixel art, a map in 2D)
    void pixelSprite(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF,
                     float angle = 0) {
        quads_.push_back({x, y, w, h, u0 + 6.0f, v0, u1 + 6.0f, v1, tint, angle}); // u from 6 (hud.frag)
    }
    void gradientH(float x, float y, float w, float h, uint32_t leftRgba, uint32_t rightRgba, int steps = 32);
    // The haze of the depth of a map in 2D (hud.frag: drifting mist in picture pixels that grows thick and dark the
    // deeper it lies) over x, y, w, h; planeX, planeY: the point of the plane (m) at x, y; pixelsPerMeter: of the
    // screen; time: s (it drifts with it); front: 0 = the mist behind the level (only the void of a pit shows it),
    // 1 = in front of everything of the map (darkness and a thinner mist over walls and figures)
    void haze(float x, float y, float w, float h, float planeX, float planeY, float pixelsPerMeter, float time, int front) {
        quads_.push_back({x, y, w, h, 8.0f, (float)front, 8.0f, (float)front, 0xFFFFFFFF, 0, {planeX, planeY, pixelsPerMeter, time}});
    }

    // Text in UTF-8 (characters outside Latin-1 become '?'), y = top of the line.
    // Returns the width in pixels.
    float text(float x, float y, std::string_view utf8, uint32_t rgba, float scale = 1, bool shadow = true,
               FontStyle style = FontStyle::Regular);
    float textCentered(float centerX, float y, std::string_view utf8, uint32_t rgba, float scale = 1,
                       bool shadow = true, FontStyle style = FontStyle::Regular);

    static float textWidth(std::string_view utf8, float scale = 1, FontStyle style = FontStyle::Regular);
    static float lineHeight(float scale = 1) { return kLineHeight * scale * textScale_; }
    // Font size of all text as a factor on its scale (editor option "Font size"; the game leaves it at 1). Dimensions
    // of rows and areas do not follow – only as far as they are computed from lineHeight/textWidth
    static void  setTextScale(float factor) { textScale_ = factor; }
    static float textScale() { return textScale_; }

    const std::vector<OverlayQuad>& quads() const { return quads_; }
    // Everything another overlay holds, moved by dx, dy pixels (the editor puts the HUD of the game it shows into its
    // section; whole pixels keep the text sharp)
    void append(const Overlay& other, float dx, float dy) {
        for (OverlayQuad q : other.quads_) {
            q.x += dx;
            q.y += dy;
            quads_.push_back(q);
        }
    }

    // Text shadows on/off for everything drawn from now on (the editor draws on flat panels and turns them off; the
    // game's HUD lies over the scene and needs them)
    void setShadows(bool on) { shadows_ = on; }

private:
    inline static float textScale_ = 1;
    bool shadows_ = true;
    std::vector<OverlayQuad> quads_;
};

// Helpers for UTF-8 texts
char32_t nextCodepoint(std::string_view text, size_t& pos);
size_t   codepointCount(std::string_view text);
void     popLastCodepoint(std::string& text);
