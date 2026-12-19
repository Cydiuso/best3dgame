#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "renderer/Camera.h"
#include "renderer/LightData.h"

// Clustered forward shading: the field of view of the camera is divided into kTilesX x kTilesY tiles and kSlices depth
// slices (clusters). Per cluster it is fixed which point lights reach it; a pixel only reads the lights of its cluster
// instead of all. So a light only costs where it shines – important for the grass, whose blades overlap many times.
//
// Model: "Practical Clustered Shading" (Persson, Avalanche, SIGGRAPH 2013) and Bevy: assignment on the CPU (~0.1 ms
// with a few hundred lights), fixed clusters without a depth prepass, depth slices exponential (fine near, coarse far).
// Only with thousands of lights would a compute shader pay off.
//
// The shader determines its cluster from the world position and the camera stored here (not from gl_FragCoord). Passes
// with another camera (mirror, probe) thus land outside and then go through all lights – correct, only slower; drawing
// there is rare.
class LightClusters {
public:
    static constexpr int   kTilesX = 16, kTilesY = 9, kSlices = 24;
    static constexpr int   kClusters = kTilesX * kTilesY * kSlices;
    static constexpr float kNear = 0.5f;   // m: everything in front of this goes into slice 0
    static constexpr float kFar = 300.0f;  // m: no point lights beyond this (too small to matter)
    static constexpr int   kMaxLights = 256;     // per frame; the ones nearest to the camera win
    static constexpr int   kMaxPerCluster = 32;  // more lights in one cluster are dropped
    // Reserve room for every accepted link. Only the populated prefix is flushed.
    static constexpr int   kMaxIndices = kClusters * kMaxPerCluster;
    static_assert(kMaxIndices < (1 << 24)); // 24 bits for each cluster's first index

    // Assigns the lights to the clusters of the camera and writes the result in GPU format to out (at least
    // bufferSize() bytes). Returns how many bytes are valid.
    size_t build(const Camera& camera, float aspect, std::span<const PointLight> lights, void* out);

    static constexpr size_t bufferSize();

    int lightCount() const { return lightCount_; }
    int droppedLinks() const { return droppedLinks_; } // light-cluster pairs that no longer fit

private:
    struct Box {
        Vec3 lo, hi; // view space, z = distance in front of the camera (positive)
    };
    void updateBoxes(float tanX, float tanY);
    int  sliceOf(float depth) const;

    std::array<Box, kClusters> boxes_{};
    float boxesTanX_ = 0, boxesTanY_ = 0; // for which field of view boxes_ applies
    std::array<uint8_t, kClusters> counts_{};
    std::array<std::array<uint8_t, kMaxPerCluster>, kClusters> lists_{};
    int lightCount_ = 0, droppedLinks_ = 0;
};

// GPU format (std430), must match PointLights in shaders/common.glsl
struct GpuPointLights {
    Mat4     view;          // camera the clusters apply to
    float    frustum[4];    // x = tan(half horizontal field of view), y = vertical, z = slices per ln(depth), w = kNear
    uint32_t counts[4];     // x = number of lights
    float    lights[LightClusters::kMaxLights][8]; // xyz position, w range; rgb color, a shadow index
    uint32_t clusters[LightClusters::kClusters];   // bits 0-23: first index into indices, 24-31: count
    uint32_t indices[LightClusters::kMaxIndices];  // light numbers, contiguous per cluster
};

constexpr size_t LightClusters::bufferSize() { return sizeof(GpuPointLights); }
