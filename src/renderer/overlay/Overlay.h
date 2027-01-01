#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "renderer/overlay/FlatLayer.h"
#include "renderer/overlay/Font.h"

// 2D UI over the 3D scene: rectangles and text in screen pixels (top left = 0, 0).
// The game fills it per frame, the HudRenderer draws it in order.
// Colors are sRGB as 0xRRGGBBAA. The font atlas supplies glyph coverage and solid white for plain boxes.
// Rounded shapes use local pixel coordinates instead of an atlas.
// The picture of a map in 2D is no interface but lies in the same order: Overlay::beginFlat opens a FlatLayer that is
// drawn (by the FlatRenderer) before every quad that follows.
struct OverlayQuad {
    float    x, y, w, h;
    float    u0, v0, u1, v1; // atlas UVs, or -1, radius, stroke, share for analytic shapes
    uint32_t color;
    float    angle = 0;      // turned about its center, radians, clockwise on the screen (an image of a screen rune)
    // Pressed flat after turning: the share it loses along the direction squashAngle (radians, clockwise from the
    // right on the screen); across it grows by as much, so its area stays. Negative stretches it. 0: most of them
    float    squash = 0, squashAngle = 0;
    float    fadeX = 0; // fraction of the sprite width to fade at each side
    float    radius = 0; // px: rounded corners of a sprite (not with angle or squash)
};

class Overlay {
public:
    static constexpr float kLineHeight = 16; // line height in pixels at scale 1

    // At the start of every frame: clears the list (and the font atlas if it has run full)
    void clear() {
        quads_.clear();
        clips_.clear();
        clip_ = {};
        flatCount_ = 0;
        picture_ = {};
        uiFont().resetIfFull();
    }

    // Also lets go of what the layers of earlier frames still hold (a ground in depth keeps its whole body alive)
    void release() {
        clear();
        flats_ = {};
    }

    void rect(float x, float y, float w, float h, uint32_t rgba);
    // Radius and inset stroke in pixels. Zero stroke fills the shape. A partial
    // circle sweeps clockwise from the top, with share in [0,1].
    void roundedRect(float x, float y, float w, float h, float radius, uint32_t rgba,
                     float stroke = 0, float share = 1);
    void outline(float x, float y, float w, float h, float thickness, uint32_t rgba);
    // Horizontal gradient from leftRgba to rightRgba (made of narrow strips, steps pieces)
    // Color image from the image atlas (Renderer::uploadUiImages): section u0..u1, v0..v1 (0..1), times tint (sRGB)
    void image(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF) {
        push({x, y, w, h, u0 + 2.0f, v0, u1 + 2.0f, v1, tint}); // u from 2 = image atlas (hud.frag)
    }
    // Color image from the sprite atlas (Renderer::uploadScreenSprites: what a screen rune draws), like image()
    // (angle: turned about its center, radians clockwise; u0 > u1 mirrors it; squash, squashAngle: see OverlayQuad)
    void sprite(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint = 0xFFFFFFFF,
                float angle = 0, bool pixelArt = false, float squash = 0, float squashAngle = 0, float fadeX = 0,
                float radius = 0) {
        const float base = pixelArt ? 6.0f : 4.0f; // sprite atlas with sharp or linear sampling (hud.frag)
        push({x, y, w, h, u0 + base, v0, u1 + base, v1, tint, angle, squash, squashAngle, fadeX, radius});
    }
    // The picture of the film that is shown (Renderer::showFilmPicture): its share u, v of the texture from the top left
    void film(float x, float y, float w, float h, float u, float v, uint32_t tint = 0xFFFFFFFF, float radius = 0) {
        push({x, y, w, h, 8.0f, 0.0f, 8.0f + u, v, tint, 0, 0, 0, 0, radius});
    }
    void gradientH(float x, float y, float w, float h, uint32_t leftRgba, uint32_t rightRgba, int steps = 32);
    // Vertical gradient from topRgba to bottomRgba, like gradientH
    void gradientV(float x, float y, float w, float h, uint32_t topRgba, uint32_t bottomRgba, int steps = 32);

    // Text in UTF-8 (characters outside Latin-1 become '?', but keyPicture() of core/InputCode.h is drawn as the key),
    // y = top of the line.
    // Returns the width in pixels.
    float text(float x, float y, std::string_view utf8, uint32_t rgba, float scale = 1, bool shadow = true,
               FontStyle style = FontStyle::Regular);
    float textCentered(float centerX, float y, std::string_view utf8, uint32_t rgba, float scale = 1,
                       bool shadow = true, FontStyle style = FontStyle::Regular);

    static float textWidth(std::string_view utf8, float scale = 1, FontStyle style = FontStyle::Regular);
    // The text shortened to at most maxWidth pixels, then ended with "..." (as it is if it fits)
    static std::string fitted(std::string_view utf8, float maxWidth, float scale = 1, FontStyle style = FontStyle::Regular);
    static float lineHeight(float scale = 1) { return kLineHeight * scale * textScale_; }
    // Font size of all text as a factor on its scale (editor option "Font size"; the game leaves it at 1). Dimensions
    // of rows and areas do not follow – only as far as they are computed from lineHeight/textWidth
    static void  setTextScale(float factor) { textScale_ = factor; }
    static float textScale() { return textScale_; }

    // The picture of a map in 2D clipped to x, y, w, h of the screen, drawn here: over every quad so far, under all
    // that follow. The caller fills what is returned (game/FlatView) - valid until the next beginFlat or append
    FlatLayer& beginFlat(float x, float y, float w, float h) {
        if (flatCount_ == flats_.size()) flats_.emplace_back(); // (kept over the frames: their lists keep their memory)
        FlatLayer& layer = flats_[flatCount_++];
        layer.reset();
        layer.at = quads_.size();
        layer.viewX = x;
        layer.viewY = y;
        layer.viewW = w;
        layer.viewH = h;
        layer.cut = clip_.on;
        layer.cutX = clip_.x, layer.cutY = clip_.y, layer.cutW = clip_.w, layer.cutH = clip_.h;
        return layer;
    }
    FlatLayer* lastFlat() { return flatCount_ ? &flats_[flatCount_ - 1] : nullptr; }
    // The layer with the ground of pixels drawn last, null without one
    FlatLayer* groundFlat() {
        for (size_t i = flatCount_; i-- > 0;)
            if (flats_[i].ground.rgba && !flats_[i].quads.empty()) return &flats_[i];
        return nullptr;
    }
    // Whether what is drawn now is cut to the same rectangle (setClip) as this layer
    bool clippedAsNow(const FlatLayer& l) const {
        return l.cut == clip_.on && (!l.cut || (l.cutX == clip_.x && l.cutY == clip_.y && l.cutW == clip_.w && l.cutH == clip_.h));
    }
    FlatLayer* lastFlatOf(float kind) {
        for (size_t i = flatCount_; i-- > 0;)
            if (!flats_[i].quads.empty() && flats_[i].quads.front().kind == kind) return &flats_[i];
        return nullptr;
    }
    std::span<const FlatLayer> flats() const { return {flats_.data(), flatCount_}; }
    std::span<FlatLayer>       flatsToChange() { return {flats_.data(), flatCount_}; }

    // Only what lies in this rectangle of the picture shows of everything drawn from now on (a list that scrolls), until
    // the next one or noClip(). Every change costs a draw call: one per list, not one per row
    struct Clip {
        size_t at = 0;     // from this quad on
        bool   on = false; // false: the whole picture
        float  x = 0, y = 0, w = 0, h = 0;
    };
    void setClip(float x, float y, float w, float h) { clipFromHere({0, true, x, y, w, h}); }
    void noClip() { clipFromHere({}); }
    std::span<const Clip> clips() const { return clips_; }

    // What was drawn so far belongs to the picture of the world - a map in 2D, a game that is all screen -, what follows
    // is interface on top of it: Renderer::requestCapture without the UI takes the picture as it is here
    struct PictureEnd {
        size_t quads = 0, flats = 0;
    };
    void       markPicture() { picture_ = {quads_.size(), flatCount_}; }
    PictureEnd pictureEnd() const { return picture_; }

    const std::vector<OverlayQuad>& quads() const { return quads_; }
    // Everything another overlay holds, moved by dx, dy pixels (the editor puts the HUD of the game it shows into its
    // section; whole pixels keep the text sharp)
    void append(const Overlay& other, float dx, float dy) {
        const size_t base = quads_.size();
        const Clip   own = clip_;
        if (const PictureEnd end = other.picture_; end.quads || end.flats) picture_ = {base + end.quads, flatCount_ + end.flats};
        for (Clip c : other.clips_) { // (inside the own one)
            c.at += base;
            c.x += dx;
            c.y += dy;
            if (own.on) c = c.on ? within(own, c) : Clip{c.at, true, own.x, own.y, own.w, own.h};
            clips_.push_back(c);
        }
        for (OverlayQuad q : other.quads_) {
            q.x += dx;
            q.y += dy;
            quads_.push_back(q);
        }
        for (const FlatLayer& from : other.flats()) {
            if (flatCount_ == flats_.size()) flats_.emplace_back();
            FlatLayer& layer = flats_[flatCount_++];
            layer = from;
            layer.at += base;
            layer.move(dx, dy);
        }
        if (!other.clips_.empty()) clipFromHere(own);
    }

    // Text shadows on/off for everything drawn from now on (the editor draws on flat panels and turns them off; the
    // game's HUD lies over the scene and needs them)
    void setShadows(bool on) { shadows_ = on; }

private:
    void push(const OverlayQuad& q) { quads_.push_back(q); }
    static Clip within(const Clip& a, const Clip& b) {
        const float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
        return {b.at, true, x, y, std::max(0.0f, std::min(a.x + a.w, b.x + b.w) - x),
                std::max(0.0f, std::min(a.y + a.h, b.y + b.h) - y)};
    }
    void clipFromHere(Clip c) {
        c.at = quads_.size();
        clip_ = c;
        while (!clips_.empty() && clips_.back().at == c.at) clips_.pop_back(); // (nothing was drawn with it)
        const Clip before = clips_.empty() ? Clip{} : clips_.back();
        if (c.on == before.on && c.x == before.x && c.y == before.y && c.w == before.w && c.h == before.h) return;
        clips_.push_back(c);
    }

    inline static float textScale_ = 1;
    bool shadows_ = true;
    std::vector<OverlayQuad> quads_;
    std::vector<FlatLayer>   flats_; // (the first flatCount_ are of this frame)
    size_t                   flatCount_ = 0;
    PictureEnd               picture_;
    std::vector<Clip>        clips_; // where the clip changes, in the order of the quads
    Clip                     clip_;  // the one of what is drawn now
};

// Helpers for UTF-8 texts
char32_t nextCodepoint(std::string_view text, size_t& pos);
size_t   codepointCount(std::string_view text);
void     popLastCodepoint(std::string& text);
