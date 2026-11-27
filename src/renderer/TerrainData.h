#pragma once

#include <cstdint>
#include <vector>

// Terrain for the renderer (Terrain::buildRenderData): two height grids that the vertex shader reads itself, plus a
// grid of normals each for the per-pixel lighting (terrain.frag) – so the shape of the slopes stays visible even where
// the vertices lie far apart. Normal packed: x and z as 2 x 16 bits (snorm, unpackSnorm2x16), y = sqrt(1 - x² - z²)
// (always points up).
// Pure CPU data without Vulkan (the world generation lives in b3d_common).
// Rows of the two grids that an update of a part has changed (Terrain::updateRenderData; first..last inclusive, last <
// first = none) – the renderer only loads these anew
struct TerrainRows {
    int detailFirst = 0, detailLast = -1;
    int coarseFirst = 0, coarseLast = -1;
};

struct TerrainData {
    // Fine grid around the valley: Terrain::kDetailHalfSize, spacing Terrain::kDetailSpacing
    int                   detailStride = 0;  // points per edge
    std::vector<float>    detailHeights;     // m, row by row (z, then x)
    std::vector<uint32_t> detailInfo;        // bits 0-7: occlusion under trees (255 = free), 8-15: shore mud, 16-23/24-31: grass mask open/light (grassMask)
    std::vector<uint32_t> detailNormals;     // packed normal per point
    // Coarse grid over the whole world: Heightmap::kCells points, spacing Heightmap::kSpacing
    int                   coarseCells = 0;
    std::vector<float>    coarseHeights;     // m
    std::vector<uint32_t> coarseNormals;     // packed normal per point
    // Hollow/ridge per point (0..255, 128 = flat, more = hollow), four points per uint (byte i = point 4k+i)
    std::vector<uint32_t> coarseCavity;
    // Trunk feet for the darkening on the ground (terrain.frag): grid of kTrunkCell m cells over the fine area, two
    // slots per cell (uint): bits 0-7 / 8-15 position in the cell x / z (0..255 = 0..kTrunkCell m), 16-23 trunk radius
    // (5 mm each, 0 = empty). Row by row (z, then x)
    static constexpr float kTrunkCell = 4.0f;
    int                   trunkSide = 0;
    std::vector<uint32_t> trunkCells;
};
