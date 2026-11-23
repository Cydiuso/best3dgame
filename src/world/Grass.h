#pragma once

#include <cstdint>
#include <vector>

#include "renderer/GrassData.h"

class OcclusionMap;
class Terrain;

constexpr float kGrassChunkSize = 8.0f; // m, edge length of a chunk (unit for streaming and culling)

// How densely grass grows at (x, z), 0 = bare .. 1 = dense. occlusion = occlusion under crowns (1 = free).
// Shared mask for grass and ground: the terrain gets it per grid point (Terrain::buildRenderData) and shows earth and
// forest floor where hardly any grass grows – so bare spots in the grass and in the ground match exactly.
// Two parts: open = patches dense/patchy/bare (noise), light = enough light under the crowns (1 = free); grassCover =
// open * (0.08 + 0.92 * light)
struct GrassMask {
    float open;
    float light;
};
GrassMask grassMask(float x, float z, float occlusion, uint32_t seed);
float     grassCover(float x, float z, float occlusion, uint32_t seed);

// Grass tufts of a chunk (corner at cx * kGrassChunkSize, cz * kGrassChunkSize). Depends only on the coordinates and
// the seed – so every chunk can be generated independently when the camera comes close (game/GrassField).
// Sparser and denser spots; no grass in the water, on the shore mud, on steep slopes and high on the mountain.
void generateGrassChunk(const Terrain& terrain, const OcclusionMap& occlusion, int cx, int cz, uint32_t seed,
                        std::vector<GrassInstance>& out);
