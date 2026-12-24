#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "renderer/GrassData.h"

class OcclusionMap;
class Terrain;

constexpr float kGrassChunkSize = 8.0f; // m, edge length of a chunk (unit for streaming and culling)

// How densely grass grows at (x, z), 0 = bare .. 1 = dense. occlusion = occlusion under crowns (1 = free).
// Shared mask for grass and ground: the terrain gets it per grid point (Terrain::buildRenderData) and shows earth and
// ground under crowns where hardly any grass grows – so bare spots in the grass and in the ground match exactly.
// Two parts: open = patches dense/patchy/bare (noise), light = enough light under the crowns (1 = free); grassCover =
// open * (0.08 + 0.92 * light)
struct GrassMask {
    float open;
    float light;
};
GrassMask grassMask(float x, float z, float occlusion, uint32_t seed);
float     grassCover(float x, float z, float occlusion, uint32_t seed);

// Ground covered by an object of a map (a road slab, a floor, a block – Scene::grassBare): no grass grows on this
// rectangle, turned about the vertical axis like the object (yaw radians, local -z = its front)
struct GrassBare {
    float x = 0, z = 0;                  // center (m)
    float halfWidth = 0, halfLength = 0; // m
    float yaw = 0;
    bool operator==(const GrassBare&) const = default;
};

// How the grass of the landscape grows (GroundDef: a project says it)
struct GrassGrowth {
    float density = 1;    // factor on the number of tufts
    bool  flowers = true; // some tufts bear flowers
    bool operator==(const GrassGrowth&) const = default;
};

// Grass tufts of a chunk (corner at cx * kGrassChunkSize, cz * kGrassChunkSize). Depends only on the coordinates, the
// seed and the covered ground – so every chunk can be generated independently when the camera comes close
// (game/GrassField). Sparser and denser spots; no grass in the water, on the shore mud, on steep slopes, high on the
// mountain and under objects of the map that lie on the ground (bare)
void generateGrassChunk(const Terrain& terrain, const OcclusionMap& occlusion, int cx, int cz, uint32_t seed,
                        std::vector<GrassInstance>& out, std::span<const GrassBare> bare = {},
                        const GrassGrowth& growth = {});
