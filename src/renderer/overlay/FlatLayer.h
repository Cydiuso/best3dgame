#pragma once

// The picture of a map in 2D for one frame (game/FlatView fills it, renderer/passes/FlatRenderer draws it): its quads
// in their order, the light of the hour, its lamps and what holds light back. It lies in an Overlay between the quads
// of the interface (Overlay::beginFlat) but is no interface: pictures of pixels, lit per picture pixel.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct ReliefPicture; // renderer/overlay/ReliefData.h

// One rectangle of the picture. Colors are sRGB as 0xRRGGBBAA
struct FlatQuad {
    float    x, y, w, h;     // screen pixels (top left = 0, 0)
    float    u0, v0, u1, v1; // a picture: its section of the sprite atlas (0..1; u0 > u1: drawn mirrored)
    uint32_t color;          // multiplies the picture; the colour of a rectangle
    float    angle = 0;      // turned about its center, radians, clockwise on the screen
    float    kind = 0;       // FlatLayer::Kind
    float    flags = 0;      // FlatLayer::Flag, added up
    // A picture: where its normal map lies in the atlas (shift of u, v). A haze: the point of the plane at its top
    // left corner (m), screen pixels per m, time (s) - the shader works out where on the map each of its pixels lies
    // Ground: optional RGBA tint of the back wall where material was dug out.
    float    fx[4] = {0, 0, 0, 0};
};
static_assert(sizeof(FlatQuad) == 64, "FlatQuad is uploaded as it is (FlatRenderer, flat.vert)");

// The light of the hour. Colours are linear light (1 = as the picture is painted), directions in the plane (x right,
// y up, z towards the viewer)
struct FlatLighting {
    float originX = 0, originY = 0;    // screen pixels of the point 0, 0 of the plane
    float pixelsPerMeter = 32;         // of the screen
    float ambient[3] = {0.4f, 0.45f, 0.55f};
    float sun[3] = {0.6f, 0.58f, 0.52f};
    float sunDirection[3] = {0, 0.7f, 0.7f}; // towards the sun, unit length
    float depthTop = 2.5f, depthBottom = -7.0f; // m: from here down the light of the sky fades out, gone at the bottom
                                                // - and the haze of the depth thickens (scene/Scene.h FlatAir)
    float haze = 1.0f;                          // thickness of its mist: 0 none, 1 as built in
    float hazeTint[3] = {1, 1, 1};              // on the colours of the mist
    float voidColor[3] = {0x28 / 255.0f, 0x30 / 255.0f, 0x48 / 255.0f}; // sRGB, below the level: what a pit fades into
};

// A lamp (a torch, a lantern): screen position and radius in pixels, colour in linear light. A tube of light: x, y is
// its middle and halfX, halfY reach from there to one end; the radius counts from the nearest point of it
struct FlatLight {
    float x, y, radius, strength;
    float color[3];
    float halfX = 0, halfY = 0;
};

// The colours of a ground of pixels (game/FlatView FlatGroundLook): an image of its own on the GPU, one texel per
// picture pixel of the ground, uploaded again whenever version changes (only then: it is as large as the level)
struct FlatGroundImage {
    const std::vector<uint8_t>* rgba = nullptr; // width x height, row by row from the top, R G B A (sRGB); null: none
    int      width = 0, height = 0;
    uint64_t version = 0;                       // another one for every change, also of another ground
    // Dirty rows relative to the preceding image. A renderer that missed
    // that update must copy the complete texture.
    uint64_t previousVersion = 0;
    int firstRow = 0, endRow = 0;
    // A single material override lets the screen sample its fill directly from the atlas.
    int fillX = 0, fillY = 0, fillW = 0, fillH = 0;
    int originCol = 0, originRow = 0; // plane coordinates of the top left in composed texels
    bool blendTiles = false; // two equal-height variants stacked in the fill image
    float fillScale = 0, relief = 0;  // chosen on the layer copy, independent of image version
};

// A burnt place on such a ground (m of the map; strength 0..1): FlatGroundLook chars the colours around it
struct GroundScorch {
    float x = 0, y = 0, radius = 0, strength = 0;
    bool operator==(const GroundScorch&) const = default;
};

// The film of a fire: a sheet of pictures in the sprite atlas (texels), played in a loop. w 0: none, the flames are computed
struct FlatFilm {
    int   x = 0, y = 0, w = 0, h = 0;
    int   columns = 1, rows = 1;
    float rate = 30; // pictures per second
    bool operator==(const FlatFilm&) const = default;
};

struct FlatLayer {
    enum Kind { Rect = 0, Picture = 1, HazeBehind = 2, HazeFront = 3, Ground = 4, Water = 5, Clouds = 6, Fragment = 7,
                Fire = 8 };
    // Lit: by the light of the layer (else drawn as painted: the sky, a flame); Mirrored: its normals turn with it;
    // Normals: it has a normal map; Shaded: it lies in the shade of what stands behind the play plane (`shade`)
    enum Flag { Lit = 1, Mirrored = 2, Normals = 4, Shaded = 8, HideWall = 16, BlendTiles = 32 };
    static constexpr int kMaxLights = 64; // (relief.glsl, flat.glsl)

    size_t at = 0;                                  // drawn before quad `at` of the overlay it lies in
    float  viewX = 0, viewY = 0, viewW = 0, viewH = 0; // the rectangle of the screen it is clipped to (pixels)
    bool   cut = false; // it lies in a list that scrolls and shows only in this rectangle too (Overlay::setClip)
    float  cutX = 0, cutY = 0, cutW = 0, cutH = 0;
    FlatLighting           light;
    // Ground uses a direction, clouds and water a light position relative to the view.
    FlatFilm film; // of the fires in this layer
    struct Sky { float x = 0, y = 0, daylight = -1, cover = 0; } sky;
    float waveDrift = 0, wind = 0; // water displacement in metres and signed wind strength
    float shimmer = 0;             // strength of the light the near water throws on what stands above it
    float mist = 0;                // 0..1, how thick mist hides the line where far water meets the sky
    // Colours the project gives (sRGB, the last number 1; else those of flat.frag). Water: the air over the horizon and
    // the sky overhead. Clouds: their lit side and their shade
    float toneA[4] = {0, 0, 0, 0}, toneB[4] = {0, 0, 0, 0};
    float cave[4] = {0, 0, 0, 0};  // water under a roof of rock glows: colour (sRGB) and strength
    float lightSize = 0;           // units across the sun or the moon: how wide its path on the water is, no star in it
    float lens = 0;                // water: length of the view (units), 0 = the wide one of flat.frag
    float surf = 0;                // foam where water meets the ground, 1 = as built in
    float swirl = 0, stars = 0;    // clouds: 0 banks .. 1 bands with curls; brightness of the stars behind them
    std::vector<FlatLight> lights; // at most kMaxLights
    // What holds light back: a bit per picture pixel of the map (bit i of word i / 32, row by row), cols x rows of
    // them, the first at column col0, row row0 counted from the plane's origin (x right, y down). solid: what stands
    // still and is solid in the play plane; shade: what stands behind it and shades the sun only (trees)
    int col0 = 0, row0 = 0, cols = 0, rows = 0;
    std::vector<uint32_t>  solid, shade;
    std::vector<FlatQuad>  quads;
    FlatGroundImage        ground; // the ground of pixels its quads of kind Ground show (at most one per layer)
    // The same ground in depth: drawn in the place of the first quad, which must be that of the ground. Null: painted
    std::shared_ptr<const ReliefPicture> relief;
    // Relative distance to the ground layer whose mask clips shore foam.
    // Relative indexing survives appending the game view to the editor.
    int shoreLayersBack = 0;
    bool lit = true; // what is drawn from now on is lit

    void reset() {
        lights.clear();
        quads.clear();
        ground = {};
        relief.reset();
        film = {};
        shoreLayersBack = 0;
        sky = {};
        waveDrift = wind = shimmer = mist = 0;
        for (float* f : {toneA, toneB, cave}) std::fill(f, f + 4, 0.0f);
        lightSize = lens = surf = swirl = stars = 0;
        col0 = row0 = cols = rows = 0;
        lit = true;
    }
    // The mask anew, empty: cols x rows picture pixels from col0, row0
    void maskArea(int firstCol, int firstRow, int columns, int rowCount) {
        col0 = firstCol;
        row0 = firstRow;
        cols = std::max(columns, 0);
        rows = std::max(rowCount, 0);
        solid.assign(((size_t)cols * (size_t)rows + 31) / 32, 0u);
        shade.assign(solid.size(), 0u);
    }
    void mask(int col, int row, bool behind) {
        const int c = col - col0, r = row - row0;
        if (c < 0 || r < 0 || c >= cols || r >= rows) return;
        const size_t i = (size_t)r * (size_t)cols + (size_t)c;
        (behind ? shade : solid)[i / 32] |= 1u << (i % 32);
    }
    bool solidAt(int col, int row) const {
        const int c = col - col0, r = row - row0;
        if (c < 0 || r < 0 || c >= cols || r >= rows) return false;
        const size_t i = (size_t)r * (size_t)cols + (size_t)c;
        return (solid[i / 32] >> (i % 32) & 1u) != 0;
    }

    void rect(float x, float y, float w, float h, uint32_t rgba) {
        quads.push_back({x, y, w, h, 0, 0, 0, 0, rgba, 0, (float)Rect, lit ? (float)Lit : 0.0f});
    }
    // A picture of the sprite atlas, every pixel of it a sharp square. normals: its normal map lies in the atlas
    // shifted by normalDu, normalDv; shaded: see Flag
    void picture(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t tint, float angle,
                 bool normals, float normalDu, float normalDv, bool shaded) {
        const int flags = (lit ? Lit : 0) | (u0 > u1 ? Mirrored : 0) | (normals ? Normals : 0) | (shaded ? Shaded : 0);
        quads.push_back({x, y, w, h, u0, v0, u1, v1, tint, angle, (float)Picture, (float)flags, {normalDu, normalDv, 0, 0}});
    }
    // The haze of the depth (flat.frag: drifting mist in picture pixels that grows thick and dark the deeper it lies)
    // over x, y, w, h; planeX, planeY: the point of the plane (m) at x, y; pixelsPerMeter: of the screen; time: s (it
    // drifts with it); front: false = the mist behind the level (only the void of a pit shows it), true = in front of
    // everything of the map (darkness and a thinner mist over walls and figures)
    void haze(float x, float y, float w, float h, float planeX, float planeY, float pixelsPerMeter, float time, bool front) {
        quads.push_back({x, y, w, h, 0, 0, 0, 0, 0xFFFFFFFF, 0, (float)(front ? HazeFront : HazeBehind),
                         lit ? (float)Lit : 0.0f, {planeX, planeY, pixelsPerMeter, time}});
    }
    // The ground of pixels over x, y, w, h of the screen: its image (set `ground` first), lit; its edges take the
    // light from the side they face (flat.frag works out the normal from the solid pixels around)
    void groundQuad(float x, float y, float w, float h, bool hideWall = false, uint32_t dugTint = 0) {
        const int flags = (lit ? Lit | Normals : 0) | (hideWall ? HideWall : 0) | (ground.blendTiles ? BlendTiles : 0);
        auto channel = [dugTint](int shift) { return (float)((dugTint >> shift) & 255) / 255.0f; };
        quads.push_back({x, y, w, h, 0, 0, 1, 1, 0xFFFFFFFF, 0, (float)Ground, (float)flags,
                         {channel(24), channel(16), channel(8), channel(0)}});
    }
    void addLight(float x, float y, float radius, const float color[3], float strength) {
        if ((int)lights.size() >= kMaxLights || radius <= 0) return;
        lights.push_back({x, y, radius, strength, {color[0], color[1], color[2]}});
    }
    // As addLight, but with no place left the two lights closest to each other become one between them that reaches as
    // far as both did: nothing goes dark. (Their radius weighs, not the strength: it may flicker)
    void addOrJoinLight(float x, float y, float radius, const float color[3], float strength, float halfX = 0,
                        float halfY = 0) {
        if (radius <= 0 || strength <= 0) return;
        lights.push_back({x, y, radius, strength, {color[0], color[1], color[2]}, halfX, halfY});
        if (lights.size() <= (size_t)kMaxLights) return;
        size_t first = 0, second = 1;
        float  closest = -1;
        for (size_t i = 0; i < lights.size(); ++i)
            for (size_t k = i + 1; k < lights.size(); ++k) {
                const float dx = lights[i].x - lights[k].x, dy = lights[i].y - lights[k].y, away = dx * dx + dy * dy;
                if (closest < 0 || away < closest) closest = away, first = i, second = k;
            }
        FlatLight&      one = lights[first];
        const FlatLight two = lights[second];
        const float     share = two.radius / (one.radius + two.radius);
        one.x += (two.x - one.x) * share;
        one.y += (two.y - one.y) * share;
        for (int i = 0; i < 3; ++i) one.color[i] += (two.color[i] - one.color[i]) * share;
        // (a tube that is joined becomes a round light that reaches past its ends)
        one.radius = std::max(one.radius + std::hypot(one.halfX, one.halfY), two.radius + std::hypot(two.halfX, two.halfY)) +
                     std::sqrt(closest) / 2;
        one.halfX = one.halfY = 0;
        one.strength = std::max(one.strength, two.strength) + 0.35f * std::min(one.strength, two.strength);
        lights.erase(lights.begin() + (std::ptrdiff_t)second);
    }
    // Moved by dx, dy pixels of the screen (Overlay::append: the game shown inside the editor)
    void move(float dx, float dy) {
        viewX += dx;
        viewY += dy;
        cutX += dx;
        cutY += dy;
        light.originX += dx;
        light.originY += dy;
        for (FlatLight& l : lights) {
            l.x += dx;
            l.y += dy;
        }
        for (FlatQuad& q : quads) {
            q.x += dx;
            q.y += dy;
        }
    }
};
