#pragma once

// A ground of pixels shown as a solid body with depth instead of a painted picture (node "Show the ground in depth"):
// what game/GroundRelief builds and renderer/passes/ReliefRenderer draws. Pure CPU data without Vulkan.
//
// The body stands in the play plane of the map (x right, y up, m) and reaches behind it (z < 0) and a little in front
// (z > 0). The eye looks at the plane at a right angle from distance `distance`: whatever lies in the plane itself keeps
// its place on the screen exactly, so figures, shots and buttons drawn in 2D fit it, and only what lies in front or
// behind moves with the view.

#include <cstdint>
#include <memory>
#include <vector>

#include "math/Math.h"

struct ReliefVertex {
    enum Kind : uint8_t { Rock = 0, Plant = 1, Model = 2, Foliage = 3 };
    Vec3    position;  // m
    int8_t  normal[4]; // -127..127; w: how far the wind moves it (0..127)
    uint8_t color[4];  // plants and models: sRGB; rock: see shaders/reliefrock.glsl
    uint8_t extra[4];  // Kind, light of the sky that reaches it (0..255), height along a blade (rock: angle of its stone), a random number
};
static_assert(sizeof(ReliefVertex) == 24, "ReliefVertex is uploaded as it is (ReliefRenderer, relief.vert)");

// A piece of the body: never changed once built, another one takes its place
struct ReliefMesh {
    std::vector<ReliefVertex> vertices;
    std::vector<uint32_t>     indices;
    uint32_t                  casters = 0; // so many of them, from the first, throw shadows (blades and leaves do not)
    Vec3                      lo, hi;     // box around it (m)
    uint64_t                  number = 0; // no other mesh of the program has the same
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

struct ReliefPicture {
    std::vector<std::shared_ptr<const ReliefMesh>> meshes;
    // The rock (linear light): high up, near the water, in the grooves, wet; what grows over it
    Vec3  rock, rockLow, groove, wet, cover, coverDry;
    float lowHeight = 0, highHeight = 20; // m: between them the color of the rock goes over
    float waterline = -1e6f;              // m: below and a little above it the rock is wet
    float plates = 1.6f;                  // m: width of a stone (the same as when the meshes were built)
    float strata = 0;                     // 0..1: how strongly layers of other colors run through the rock
    float edges = 1;                      // 0..2: how pale the worn edges of the stones are
    float eyeX = 0, eyeY = 0, distance = 60; // m
    float depth = 5;                      // m: how far it reaches back
    float groundLeft = 0, groundTop = 0, groundWidth = 0; // m: where the ground lies in the plane (the first quad of its layer)
    float time = 0, wind = 0;             // s; -1..1
    float brightness = 1, saturation = 1; // of the light of sun and sky; of all its colors (0 = grey)
    struct Scorch { float x, y, radius, strength; };
    std::vector<Scorch> scorched;         // m
};
