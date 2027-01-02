#pragma once

// A ground of pixels shown as a solid body with depth instead of a painted picture (node "Show the ground in depth"):
// what game/GroundRelief builds and renderer/passes/ReliefRenderer draws. Pure CPU data without Vulkan.
//
// The body stands in the play plane of the map (x right, y up, m) and reaches behind it (z < 0) and a little in front
// (z > 0). The eye looks at the plane at a right angle from distance `distance`: whatever lies in the plane itself keeps
// its place on the screen exactly, so figures, shots and buttons drawn in 2D fit it, and only what lies in front or
// behind moves with the view.

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "math/Math.h"
#include "renderer/ModelData.h"

struct ReliefVertex {
    // Gloss: lacquer, Metal: polished, Glow: shines by itself, Image: lacquer with a picture
    // Skin: what the rules have built (PixelGround::skin), + its number 0 .. 7, + Behind: the wall behind, + Upright: timber that stands
    enum Kind : uint8_t { Rock = 0, Plant = 1, Model = 2, Foliage = 3, Gloss = 4, Metal = 5, Glow = 6, Image = 7, Skin = 16, Behind = 8, Upright = 32 };
    Vec3    position;  // m
    int8_t  normal[4]; // -127..127; w: how far the wind moves it (0..127); rock and skins: how dark it is there indoors
    uint8_t color[4];  // plants and models: sRGB; rock: see shaders/reliefrock.glsl, skins: shaders/reliefskin.glsl;
                       // Image: the place in the picture, u and v with 16 bits each (its light is in extra[2])
    uint8_t extra[4];  // Kind, light of the sky that reaches it (0..255), height along a blade (rock: angle of its stone), a random number
};
static_assert(sizeof(ReliefVertex) == 24, "ReliefVertex is uploaded as it is (ReliefRenderer, relief.vert)");

// How a part of a model is lit, from the name of its material in the file
inline ReliefVertex::Kind reliefKindOf(std::string_view material) {
    if (material.starts_with("leaf")) return ReliefVertex::Foliage;
    if (material.starts_with("gloss")) return ReliefVertex::Gloss;
    if (material.starts_with("metal")) return ReliefVertex::Metal;
    if (material.starts_with("glow")) return ReliefVertex::Glow;
    if (material.starts_with("image")) return ReliefVertex::Image;
    return ReliefVertex::Model;
}

// A piece of the body: never changed once built, another one takes its place
struct ReliefMesh {
    std::vector<ReliefVertex> vertices;
    std::vector<uint32_t>     indices;
    uint32_t                  casters = 0; // so many of them, from the first, throw shadows (blades and leaves do not)
    uint32_t                  unseen = 0;  // so many of those, from the first, do nothing else: the front of a house, which one looks through
    Vec3                      lo, hi;     // box around it (m)
    uint64_t                  number = 0; // no other mesh of the program has the same
};
inline uint64_t nextReliefNumber() {
    static std::atomic<uint64_t> next{1};
    return next++;
}

// A model or a loose piece in the scene, drawn anew every picture
struct ReliefInstance {
    std::shared_ptr<const ReliefMesh> mesh;
    uint32_t   first = 0, count = 0;  // which of its indices (count 0: all)
    float      place[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}; // rows: model -> scene (m)
    float      tint[4] = {1, 1, 1, 1};  // linear, multiplies its colors; opacity
    float      cell[4] = {0, 0, 1, 1};  // Image: the section of the picture, corner and size (0..1)
    float      glow = 0;                // light of its own, as a share of its color
    TextureRef image;                   // Image: the picture, its colors multiplied by their alpha (linear)
    bool       rock = false;            // a piece of the rock: its material stays that of the place it came from
    bool       ground = false;          // part of the ground itself (ReliefPicture::loose), not of what flies about
};

// A piece of the body that may move with a loose piece of the ground (world/GroundPieces.h): built where its pixels were in
// the map, shown where the layer they belong to has gone since
struct ReliefLoose {
    std::shared_ptr<const ReliefMesh> mesh;
    uint32_t layer = 0;           // GroundLayer::number; 0: it is part of the ground
    float    right = 0, down = 0; // pixels it lies beside that layer
};

// The random values between which the noise of the rock runs, repeating after kReliefNoise steps in every direction: four
// of 0..255 per point, x first. The builder and the shader (a texture there) read the same ones
constexpr int kReliefNoise = 64;
inline const std::vector<uint32_t>& reliefNoise() {
    static const std::vector<uint32_t> values = [] {
        std::vector<uint32_t> v((size_t)kReliefNoise * kReliefNoise * kReliefNoise);
        uint32_t state = 0x2545F491u;
        for (uint32_t& to : v) {
            state = state * 747796405u + 2891336453u;
            const uint32_t word = ((state >> ((state >> 28) + 4u)) ^ state) * 277803737u;
            to = (word >> 22) ^ word;
        }
        return v;
    }();
    return values;
}

// How a skin of the ground looks (node "Look of a skin of the ground"); colors linear
struct ReliefSkin {
    enum Pattern : uint8_t { Rock, Courses, Planks, Tiles, Plaster, Panels, Grating, Casing, Cardboard, Paper, Studs, Blocks, Board, Glazing, Felt };
    static constexpr const char* kPatterns[] = {"rock", "courses", "planks", "tiles", "plaster", "panels", "grating", "casing", "cardboard", "paper", "studs", "blocks", "board", "glazing", "felt"}; // as a script names them
    Pattern pattern = Rock;
    float   blockWidth = 1.5f, blockHeight = 0.7f; // m
    float   roughness = 0.6f, edges = 1, brightness = 1, saturation = 1, cover = 0.5f, variety = 0.5f;
    Vec3    rock, rockLow, groove, wet, coverColor, coverDry;
    int32_t rim = -1; // sRGB, 0xRRGGBB: painted edge of plates, gratings and the clamps of a casing, a further color of later patterns (docs/scripts.md); below 0: none
};
constexpr int kReliefSkins = 8; // 0: the rock of the ground itself

// Falling water in the scene (nodes "Draw falling water" and "Draw foam where water lands"): drawn after everything else, lit, hidden
// by what stands before it (shaders/reliefcascade.glsl). m and s; colors linear
struct ReliefCascade {
    float x = 0, top = 0, bottom = 0; // where it leaves the rock and where it lands; spray: only x, top
    float begins = 0;                 // below the top: it runs dry, above this height no water is left
    float width = 3, z = 1.6f, lip = 0.8f;
    float flow = 1;                   // how much water, or how strong the spray is
    float gap[3] = {0, 0, 0};         // it parts around something round: middle, radius (0: nothing)
    float seed = 0, time = 0;
    float color[3] = {0.05f, 0.27f, 0.30f}, foam[3] = {0.82f, 0.92f, 0.92f};
    float opacity = 1;
    bool  spray = false;
};

struct ReliefPicture {
    std::vector<std::shared_ptr<const ReliefMesh>> meshes;
    std::vector<ReliefLoose> loose; // as meshes; become instances when what grows on them is known (game/ScreenGraph)
    std::vector<std::shared_ptr<const ReliefMesh>> coming; // not drawn yet: only brought to the GPU ahead of time
    // The rock (linear light): high up, near the water, in the grooves, wet; what grows over it
    Vec3  rock, rockLow, groove, wet, cover, coverDry;
    float lowHeight = 0, highHeight = 20; // m: between them the color of the rock goes over
    float waterline = -1e6f;              // m: below and a little above it the rock is wet
    float shore = -1e6f;                  // m: the water by which plants were strewn; it may stay while the waterline moves
    float plates = 1.6f;                  // m: width of a stone (the same as when the meshes were built)
    float strata = 0;                     // 0..1: how strongly layers of other colors run through the rock
    float edges = 1;                      // 0..2: how pale the worn edges of the stones are
    float eyeX = 0, eyeY = 0, distance = 60; // m
    float depth = 5;                      // m: how far it reaches back
    float groundLeft = 0, groundTop = 0, groundWidth = 0; // m: where the ground lies in the plane (the first quad of its layer)
    float time = 0, wind = 0;             // s; -1..1
    bool  skinned = false;                // it has skins or a wall behind: all of these
    std::array<ReliefSkin, kReliefSkins> skins;
    float backShade = 0.6f;               // 0..1: how dark it is in front of the wall behind, far from every window
    Vec3  insideLight;                    // linear: what is left there
    float backDim = 0;                    // 0..1: how much darker what is built gets behind the plane
    // How far the light of each lamp of the layer gets in the plane (m), all around, counter-clockwise from the left: it ends at
    // walls and floors. Empty: no lamp is hemmed in (a ground without skins)
    static constexpr int kLampWays = 64;
    std::vector<std::array<float, kLampWays>> lampReach;
    Vec3  air{-1, -1, -1};               // linear: what far things fade into (that of the water behind the ground); < 0: a blue haze
    float brightness = 1, saturation = 1; // of the light of sun and sky; of all its colors (0 = grey)
    struct Scorch { float x, y, radius, strength; };
    std::vector<Scorch> scorched;         // m
    // The pressure of an explosion: what the wind moves bends away from it as its front comes by, and swings to rest
    struct Shock { float x, y, reach, strength, elapsed, speed; }; // m, m, m, 0..2, s, m/s
    static constexpr size_t kMaxShocks = 16;
    static constexpr float  kShockSeconds = 2.5f; // after the front has passed nothing moves any more
    std::vector<Shock> shocks;
    std::vector<ReliefInstance> instances;
    static constexpr size_t kMaxCascades = 32;
    std::vector<ReliefCascade> cascades;
    // Another ground is taking the place of this one (game/ScreenGraph): hold = the picture drawn last stays as it is until
    // the new one is built; after it, fade goes from 0 (only that old picture) to 1 (only the new one)
    bool  hold = false;
    float fade = 1;
    // A scene without a ground of its own (node "Begin a scene in depth"): the eye may stand anywhere beside or above the
    // picture. front: how far it reaches before the plane; shallows: m below the waterline where the last is seen
    bool  open = false;
    float front = 4, shallows = 0;
    // The eye turned about a point of the plane (m; radians, yaw: it goes to the right, pitch: up). The point keeps its
    // place on the screen, what stands before or behind it moves
    float pivotX = 0, pivotY = 0, yaw = 0, pitch = 0;
};

// How the scene is seen: places in the play plane and in front of or behind it on the screen (relief.vert does the same)
struct ReliefView {
    float originX = 0, originY = 0, ppm = 1; // screen pixels of the point 0, 0 of the plane; pixels per m
    float eyeX = 0, eyeY = 0, distance = 60; // m
    Vec3  pivot, rows[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // the scene turned about the pivot

    ReliefView() = default;
    // quadX, quadY, quadW: the rectangle of the ground on the screen (the first quad of its layer)
    ReliefView(const ReliefPicture& look, float quadX, float quadY, float quadW)
        : ppm(quadW / look.groundWidth), eyeX(look.eyeX), eyeY(look.eyeY), distance(look.distance), pivot{look.pivotX, look.pivotY, 0} {
        originX = quadX - look.groundLeft * ppm, originY = quadY + look.groundTop * ppm;
        const float cy = std::cos(look.yaw), sy = std::sin(look.yaw), cp = std::cos(look.pitch), sp = std::sin(look.pitch);
        rows[0] = {cy, 0, -sy}, rows[1] = {-sp * sy, cp, -sp * cy}, rows[2] = {cp * sy, sp, cp * cy};
    }
    Vec3 turned(const Vec3& p) const {
        const Vec3 d = p - pivot;
        return pivot + Vec3{dot(rows[0], d), dot(rows[1], d), dot(rows[2], d)};
    }
    Vec3 eye() const { // in the scene
        const Vec3 d = Vec3{eyeX, eyeY, distance} - pivot;
        return pivot + rows[0] * d.x + rows[1] * d.y + rows[2] * d.z;
    }
    // The same as a matrix from the scene into the clip space of a picture of this size, as shaders/relief.vert does it (depth
    // reversed). front: how near the eye something may be to be drawn still (m in front of the plane)
    Mat4 viewProj(float width, float height, float front) const {
        // (row, offset) . (p, 1) of the point turned about the pivot
        const auto turnedRow = [&](int axis, float (&out)[4]) {
            const float about = axis == 0 ? pivot.x : axis == 1 ? pivot.y : pivot.z;
            out[0] = rows[axis].x, out[1] = rows[axis].y, out[2] = rows[axis].z, out[3] = about - dot(rows[axis], pivot);
        };
        float x[4], y[4], z[4];
        turnedRow(0, x), turnedRow(1, y), turnedRow(2, z);
        const float middleX = (originX + eyeX * ppm) / width * 2 - 1, middleY = (originY - eyeY * ppm) / height * 2 - 1;
        const float wide = ppm / width * 2, high = ppm / height * 2;
        Mat4 m;
        for (int c = 0; c < 4; ++c) {
            const float one = c == 3 ? 1.0f : 0.0f, away = one - z[c] / distance;
            m.m[c * 4] = middleX * away + (x[c] - eyeX * one) * wide;
            m.m[c * 4 + 1] = middleY * away + (eyeY * one - y[c]) * high;
            m.m[c * 4 + 2] = (distance - front) / distance * one;
            m.m[c * 4 + 3] = away;
        }
        return m;
    }
    // Screen pixels; z: how much larger things are there than in the plane (0: behind the eye)
    Vec3 screen(const Vec3& p) const {
        const Vec3  q = turned(p);
        const float away = (distance - q.z) / distance;
        if (away <= 0.02f) return {0, 0, 0};
        return {originX + (eyeX + (q.x - eyeX) / away) * ppm, originY - (eyeY + (q.y - eyeY) / away) * ppm, 1 / away};
    }
};
