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
    // Lit by the light block that starts at quad light - 1 of the same overlay (Overlay::lighting; 0 = not lit: the
    // HUD, menus, text); flags 1: mirrored (a picture drawn mirrored: its normals turn with it)
    float    light = 0;
    float    flags = 0;
};

// The light of a map in 2D (game/FlatView): what Overlay::lighting puts into the overlay for hud.frag. Colours are
// linear light (1 = as the picture is painted), directions in the plane (x right, y up, z towards the viewer)
struct OverlayLighting {
    float originX = 0, originY = 0;    // screen pixels of the point 0, 0 of the plane
    float pixelsPerMeter = 32;         // of the screen
    float ambient[3] = {0.4f, 0.45f, 0.55f};
    float sun[3] = {0.6f, 0.58f, 0.52f};
    float sunDirection[3] = {0, 0.7f, 0.7f}; // towards the sun, unit length
    float depthTop = 2.5f, depthBottom = -7.0f; // m: from here down the light of the sky fades out, gone at the bottom
};

class Overlay {
public:
    static constexpr float kLineHeight = 16; // line height in pixels at scale 1

    // At the start of every frame: clears the list (and the font atlas if it has run full)
    void clear() {
        quads_.clear();
        lit_ = mirrored_ = 0;
        uiFont().resetIfFull();
    }

    void rect(float x, float y, float w, float h, uint32_t rgba);
    void outline(float x, float y, float w, float h, float thickness, uint32_t rgba);
    // Horizontal gradient from leftRgba to rightRgba (made of narrow strips, steps pieces)
    // Color image from the image atlas (Renderer::uploadUiImages): section u0..u1, v0..v1 (0..1), times tint (sRGB)
    void image(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF) {
        push({x, y, w, h, u0 + 2.0f, v0, u1 + 2.0f, v1, tint}); // u from 2 = image atlas (hud.frag)
    }
    // Color image from the sprite atlas (Renderer::uploadScreenSprites: what a screen rune draws), like image()
    // (angle: turned about its center, radians clockwise; u0 > u1 mirrors it)
    void sprite(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF,
                float angle = 0) {
        push({x, y, w, h, u0 + 4.0f, v0, u1 + 4.0f, v1, tint, angle}); // u from 4 = sprite atlas (hud.frag)
    }
    // As sprite(), but without filtering: every pixel of the picture stays a sharp square (pixel art, a map in 2D).
    // normals: its normal map lies in the sprite atlas shifted by normalDu, normalDv (lit quads use it; u0 > u1
    // mirrors the normals with the picture); shaded: it lies in the shade of what the second plane of the shadow mask
    // holds (the ground and low things under trees; fx[3]: 1 mirrored, + 2 shaded)
    void pixelSprite(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF,
                     float angle = 0, bool normals = false, float normalDu = 0, float normalDv = 0, bool shaded = false) {
        push({x, y, w, h, u0 + 6.0f, v0, u1 + 6.0f, v1, tint, angle,
              {normalDu, normalDv, normals ? 1.0f : 0.0f, (u0 > u1 ? 1.0f : 0.0f) + (shaded ? 2.0f : 0.0f)}}); // u from 6
    }
    void gradientH(float x, float y, float w, float h, uint32_t leftRgba, uint32_t rightRgba, int steps = 32);
    // The haze of the depth of a map in 2D (hud.frag: drifting mist in picture pixels that grows thick and dark the
    // deeper it lies) over x, y, w, h; planeX, planeY: the point of the plane (m) at x, y; pixelsPerMeter: of the
    // screen; time: s (it drifts with it); front: 0 = the mist behind the level (only the void of a pit shows it),
    // 1 = in front of everything of the map (darkness and a thinner mist over walls and figures)
    void haze(float x, float y, float w, float h, float planeX, float planeY, float pixelsPerMeter, float time, int front) {
        push({x, y, w, h, 8.0f, (float)front, 8.0f, (float)front, 0xFFFFFFFF, 0, {planeX, planeY, pixelsPerMeter, time}});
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

    // The light of a map in 2D: puts a light block into the overlay and returns its number for OverlayQuad::light;
    // setLit(that number) lights every quad drawn from then on, until setLit(0). Up to kMaxLights point lights may be
    // added to the block (a torch, a lantern): screen position (pixels), radius (pixels), colour (linear) and strength.
    // The block is data only (quads of no area: nothing is drawn of it)
    static constexpr int kMaxLights = 16;
    int  lighting(const OverlayLighting& light);
    void addLight(int block, float x, float y, float radius, const float color[3], float strength);
    // What casts a shadow in the light of a block: one bit per picture pixel of the map (1 = solid), cols x rows of
    // them row by row (bit i of word i / 32), the first at column col0, row row0 of the picture pixels counted from
    // the plane's origin of the block (x right, y down - as hud.frag counts them). Without it nothing casts shadows.
    // Data quads again (kMaskBitsPerQuad bits each: in 13 of their numbers 16 bits each)
    static constexpr int kMaskBitsPerQuad = 13 * 16;
    // shade: a second plane of the same size, written behind the first - what shades the sun only (trees)
    void shadowMask(int block, int col0, int row0, int cols, int rows, const std::vector<uint32_t>& bits,
                    const std::vector<uint32_t>& shade);
    int  lit() const { return (int)lit_; } // (the block that lights what is drawn now)
    void setLit(int block, bool mirrored = false) {
        lit_ = (float)block;
        mirrored_ = mirrored ? 1.0f : 0.0f;
    }

    const std::vector<OverlayQuad>& quads() const { return quads_; }
    // Everything another overlay holds, moved by dx, dy pixels (the editor puts the HUD of the game it shows into its
    // section; whole pixels keep the text sharp)
    void append(const Overlay& other, float dx, float dy) {
        const float base = (float)quads_.size(); // (the light blocks of the other overlay move up by as many quads)
        for (OverlayQuad q : other.quads_) {
            if (q.u0 < 12.5f) { // (the bits of a shadow mask stay as they are)
                q.x += dx;
                q.y += dy;
            }
            if (q.light > 0) q.light += base;
            quads_.push_back(q);
        }
    }

    // Text shadows on/off for everything drawn from now on (the editor draws on flat panels and turns them off; the
    // game's HUD lies over the scene and needs them)
    void setShadows(bool on) { shadows_ = on; }

private:
    void push(const OverlayQuad& q) { // (every quad gets the light that is on)
        quads_.push_back(q);
        quads_.back().light = lit_;
        quads_.back().flags = mirrored_;
    }

    inline static float textScale_ = 1;
    bool shadows_ = true;
    float lit_ = 0, mirrored_ = 0;
    std::vector<OverlayQuad> quads_;
};

// Helpers for UTF-8 texts
char32_t nextCodepoint(std::string_view text, size_t& pos);
size_t   codepointCount(std::string_view text);
void     popLastCodepoint(std::string& text);
