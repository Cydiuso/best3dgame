#include "world/Terrain.h"
#include "world/Grass.h"

#include <algorithm>
#include <cmath>
#include <thread>

#include "core/Log.h"
#include "math/Noise.h"
#include "renderer/TerrainData.h"

namespace {
constexpr float kPondDepth = 1.1f;      // depth of the hollow below the surroundings
constexpr float kWaterBelowGround = 0.35f; // the water level lies this far below the surroundings
} // namespace

// ---------------------------------------------------------------------------
// Pond
// ---------------------------------------------------------------------------
float Pond::radiusAt(float angle) const {
    return radius * (1.0f + 0.15f * std::sin(3.0f * angle + 1.0f) + 0.07f * std::sin(5.0f * angle + 2.5f));
}

float Pond::distanceTo(float x, float z) const { return std::hypot(x - centerX, z - centerZ); }

// ---------------------------------------------------------------------------
// Terrain
// ---------------------------------------------------------------------------
Terrain::Terrain(uint32_t seed, const WorldSettings& settings)
    : seed_(seed), form_(settings.form), heightmap_(seed, settings) {
    // Pond somewhat in front of the start point (the player initially looks along -Z)
    pond_.radius = 13.0f;
    pond_.centerX = 4.0f;
    pond_.centerZ = -32.0f;
    pondGround_ = landHeight(pond_.centerX, pond_.centerZ);
    pond_.waterLevel = pondGround_ - kWaterBelowGround;
    if (!settings.pond) noPond();
    // Lakes and rivers by the world settings, from the terrain without water (hills and mountains)
    water_.build(seed, settings, kDetailHalfSize - 40.0f, [this](float x, float z) { return landHeight(x, z); });
}

Terrain::Terrain(uint32_t seed, std::shared_ptr<const HeightGrid> grid)
    : seed_(seed), custom_(std::move(grid)) { // (the grid has the heights)
    noPond();
}

void Terrain::noPond() { // far out and deep down (all queries about it come up empty)
    pond_.radius = 0.0f;
    pond_.centerX = pond_.centerZ = 1.0e7f;
    pond_.waterLevel = pondGround_ = -1.0e6f;
}

float Terrain::waterLevelAt(float x, float z) const {
    if (pond_.distanceTo(x, z) < pond_.maxRadius() + 2.0f) return pond_.waterLevel;
    return water_.empty() ? WaterSystem::kNoWater : water_.levelAt(x, z);
}

float Terrain::shoreDistance(float x, float z) const {
    const float dx = x - pond_.centerX, dz = z - pond_.centerZ;
    const float pond = std::sqrt(dx * dx + dz * dz) - pond_.radiusAt(std::atan2(dz, dx));
    return water_.empty() ? pond : std::min(pond, water_.shoreDistance(x, z));
}

float Terrain::hillHeight(float x, float z) const {
    const float height = (float)form_.hillHeight, scale = 1.0f / (float)form_.hillLength;
    // Smaller waves on top of the hills (~33 m); a plain has none
    const float bumps = (valueNoise(x * 0.03f, z * 0.03f, seed_ + 10) - 0.5f) * 2.0f * std::min(height / 14.0f, 1.0f);
    if (form_.hills == LandForm::Hills::Dunes) {
        // Ridges across the wind: a long gentle side, then a steep one down which the sand slides. Their lines wind and
        // their crests rise and sink, so they run into each other like dunes do
        const float along = (0.8f * x + 0.6f * z) * scale, across = (-0.6f * x + 0.8f * z) * scale;
        const float at = along + 2.2f * fbm(along * 0.45f, across * 0.3f, 2, seed_ + 20);
        const float f = at - std::floor(at);
        constexpr float kCrest = 0.72f; // share of the gentle side
        const float side = f < kCrest ? smoothstep(0.0f, kCrest, f) : 1.0f - smoothstep(kCrest, 1.0f, f);
        const float crest = 0.35f + 0.65f * smoothstep(0.25f, 0.7f, fbm(along * 0.5f, across * 0.35f, 2, seed_ + 21));
        return (side * crest - 0.4f) * height + bumps * 0.4f;
    }
    return (fbm(x * scale, z * scale, 3, seed_) - 0.5f) * height + bumps;
}

float Terrain::landHeight(float x, float z) const {
    const float h = hillHeight(x, z) + heightmap_.heightAt(x, z); // in the core the heightmap contributes 0
    if (form_.stepHeight == 0) return h;
    // Steps: a broad top that still slopes a little, then a steep wall to the next one
    const float step = (float)form_.stepHeight, k = h / step, f = k - std::floor(k);
    return (std::floor(k) + 0.1f * f + 0.9f * smoothstep(0.78f, 1.0f, f)) * step;
}

float Terrain::heightAt(float x, float z) const {
    if (custom_) return custom_->sample(x, z);
    float h = landHeight(x, z);

    float dx = x - pond_.centerX, dz = z - pond_.centerZ;
    float d = std::sqrt(dx * dx + dz * dz);
    if (d > pond_.maxRadius() + 16.0f) return water_.empty() ? h : water_.carve(x, z, h);

    // Level the surroundings of the pond, then dig out the hollow
    float r = pond_.radiusAt(std::atan2(dz, dx));
    h = std::lerp(h, pondGround_, smoothstep(r + 14.0f, r + 3.0f, d));
    h -= kPondDepth * (1.0f - smoothstep(r * 0.25f, r + 1.5f, d));
    return h;
}

Vec3 Terrain::normalAt(float x, float z, float eps) const {
    float hl = heightAt(x - eps, z), hr = heightAt(x + eps, z);
    float hd = heightAt(x, z - eps), hu = heightAt(x, z + eps);
    return normalize(Vec3{hl - hr, 2.0f * eps, hd - hu});
}

namespace {

// Rows 0..rows-1 spread over all cores (result independent of who computes which row)
template <typename RowFn>
void forRowsParallel(int rows, const RowFn& row) {
    const int threads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&row, rows, t, threads] {
            for (int iz = t; iz < rows; iz += threads) row(iz);
        });
    for (std::thread& t : pool) t.join();
}

// Normal per grid point from the neighboring heights (derivative over two spacings), packed as in TerrainData
// Packed normal of a grid point from its four neighbors (TerrainData)
uint32_t gridNormalAt(const std::vector<float>& heights, int side, float spacing, int ix, int iz) {
    auto at = [&](int x, int z) {
        return heights[(size_t)std::clamp(z, 0, side - 1) * side + std::clamp(x, 0, side - 1)];
    };
    auto snorm = [](float v) { return (uint32_t)(uint16_t)(int16_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
    const Vec3 n = normalize(Vec3{at(ix - 1, iz) - at(ix + 1, iz), 2.0f * spacing, at(ix, iz - 1) - at(ix, iz + 1)});
    return snorm(n.x) | (snorm(n.z) << 16);
}

std::vector<uint32_t> gridNormals(const std::vector<float>& heights, int side, float spacing) {
    std::vector<uint32_t> normals(heights.size());
    forRowsParallel(side, [&](int iz) {
        for (int ix = 0; ix < side; ++ix) normals[(size_t)iz * side + ix] = gridNormalAt(heights, side, spacing, ix, iz);
    });
    return normals;
}

// Hollow or ridge at a grid point: how far its surroundings (rings of 2 and kCavityReach points) lie above it
constexpr int kCavityReach = 6;
uint8_t gridCavityAt(const std::vector<float>& heights, int side, int ix, int iz) {
    auto at = [&](int x, int z) {
        return heights[(size_t)std::clamp(z, 0, side - 1) * side + std::clamp(x, 0, side - 1)];
    };
    auto ring = [&](int x, int z, int r) {
        return (at(x - r, z) + at(x + r, z) + at(x, z - r) + at(x, z + r) + at(x - r, z - r) + at(x + r, z + r) +
                at(x - r, z + r) + at(x + r, z - r)) * 0.125f;
    };
    const float h = at(ix, iz);
    const float cavity = (ring(ix, iz, 2) - h) * 1.0f + (ring(ix, iz, kCavityReach) - h) * 0.4f; // m
    return (uint8_t)std::clamp(128.0f + cavity * 4.0f, 0.0f, 255.0f);
}

std::vector<uint32_t> gridCavity(const std::vector<float>& heights, int side) {
    std::vector<uint32_t> packed((heights.size() + 3) / 4, 0);
    std::vector<uint8_t> bytes(heights.size());
    forRowsParallel(side, [&](int iz) {
        for (int ix = 0; ix < side; ++ix) bytes[(size_t)iz * side + ix] = gridCavityAt(heights, side, ix, iz);
    });
    for (size_t i = 0; i < bytes.size(); ++i) packed[i / 4] |= (uint32_t)bytes[i] << (8 * (i % 4));
    return packed;
}

} // namespace

// Height and info (shade under trees, shore mud, grass mask) of one point of the fine grid
void Terrain::detailPoint(TerrainData& data, const OcclusionMap& occlusion, int ix, int iz) const {
    const int stride = data.detailStride;
    const float x = -kDetailHalfSize + (float)ix * kDetailSpacing, z = -kDetailHalfSize + (float)iz * kDetailSpacing;
    const float h = heightAt(x, z);
    // Shore mud: narrow strip just above and below the water level (the leveled surroundings lie
    // kWaterBelowGround higher and stay grass)
    float shore = 0.0f;
    // Only near the shore line: if the pond lies on a knoll, the surroundings fall below the water level
    // outside – that is a dry slope, not a shore
    if (pond_.distanceTo(x, z) < pond_.maxRadius() + 8.0f)
        shore = smoothstep(pond_.waterLevel + 0.28f, pond_.waterLevel + 0.02f, h) *
                (1.0f - smoothstep(1.5f, 3.5f, shoreDistance(x, z)));
    else if (!water_.empty()) // lakes and rivers likewise
        if (const float level = water_.levelAt(x, z); level != WaterSystem::kNoWater)
            shore = smoothstep(level + 0.28f, level + 0.02f, h);
    const size_t i = (size_t)iz * stride + ix;
    data.detailHeights[i] = h;
    const float shade = occlusion.at(ix, iz);
    const GrassMask grass = grassMask(x, z, shade, seed_); // the same mask as for the grass (world/Grass.h)
    data.detailInfo[i] = (uint32_t)(shade * 255.0f + 0.5f) | ((uint32_t)(shore * 255.0f + 0.5f) << 8) |
                         ((uint32_t)(grass.open * 255.0f + 0.5f) << 16) |
                         ((uint32_t)(grass.light * 255.0f + 0.5f) << 24);
}

TerrainData Terrain::buildRenderData(const OcclusionMap& occlusion) const {
    TerrainData data;
    data.detailStride = (int)(2.0f * kDetailHalfSize / kDetailSpacing) + 1;
    if (occlusion.stride() != data.detailStride) fatal("OcclusionMap does not fit the fine terrain grid.");
    const int stride = data.detailStride;
    data.detailHeights.resize((size_t)stride * stride);
    data.detailInfo.resize((size_t)stride * stride);
    forRowsParallel(stride, [&](int iz) {
        for (int ix = 0; ix < stride; ++ix) detailPoint(data, occlusion, ix, iz);
    });
    data.detailNormals = gridNormals(data.detailHeights, stride, kDetailSpacing);

    // Coarse grid: the full height at the points of the heightmap (including the small hills, so both grids match at
    // the edge of the fine one)
    const int cells = Heightmap::kCells;
    data.coarseCells = cells;
    data.coarseHeights.resize((size_t)cells * cells);
    forRowsParallel(cells, [&](int iz) {
        for (int ix = 0; ix < cells; ++ix)
            data.coarseHeights[(size_t)iz * cells + ix] =
                heightAt(-kHalfSize + (float)ix * Heightmap::kSpacing, -kHalfSize + (float)iz * Heightmap::kSpacing);
    });
    data.coarseNormals = gridNormals(data.coarseHeights, cells, Heightmap::kSpacing);
    data.coarseCavity = gridCavity(data.coarseHeights, cells);
    return data;
}

TerrainRows Terrain::updateRenderData(TerrainData& data, const OcclusionMap& occlusion, float x0, float z0, float x1,
                                      float z1) const {
    TerrainRows rows;
    // Fine grid: the points in the rectangle; their neighbors get new normals
    const int stride = data.detailStride;
    auto detailIndex = [&](float v, bool up) {
        const float g = (v + kDetailHalfSize) / kDetailSpacing;
        return std::clamp((int)(up ? std::ceil(g) : std::floor(g)), 0, stride - 1);
    };
    if (stride > 0 && x1 >= -kDetailHalfSize && x0 <= kDetailHalfSize && z1 >= -kDetailHalfSize && z0 <= kDetailHalfSize) {
        const int ix0 = detailIndex(x0, false), ix1 = detailIndex(x1, true), iz0 = detailIndex(z0, false), iz1 = detailIndex(z1, true);
        for (int iz = iz0; iz <= iz1; ++iz)
            for (int ix = ix0; ix <= ix1; ++ix) detailPoint(data, occlusion, ix, iz);
        rows.detailFirst = std::max(iz0 - 1, 0);
        rows.detailLast = std::min(iz1 + 1, stride - 1);
        for (int iz = rows.detailFirst; iz <= rows.detailLast; ++iz)
            for (int ix = std::max(ix0 - 1, 0); ix <= std::min(ix1 + 1, stride - 1); ++ix)
                data.detailNormals[(size_t)iz * stride + ix] = gridNormalAt(data.detailHeights, stride, kDetailSpacing, ix, iz);
    }
    // Coarse grid: its points in the rectangle, normals one point around them, hollows as far as their rings reach
    const int cells = data.coarseCells;
    auto coarseIndex = [&](float v, bool up) {
        const float g = (v + kHalfSize) / Heightmap::kSpacing;
        return std::clamp((int)(up ? std::ceil(g) : std::floor(g)), 0, cells - 1);
    };
    if (cells > 0) {
        const int ix0 = coarseIndex(x0, false), ix1 = coarseIndex(x1, true), iz0 = coarseIndex(z0, false), iz1 = coarseIndex(z1, true);
        for (int iz = iz0; iz <= iz1; ++iz)
            for (int ix = ix0; ix <= ix1; ++ix)
                data.coarseHeights[(size_t)iz * cells + ix] =
                    heightAt(-kHalfSize + (float)ix * Heightmap::kSpacing, -kHalfSize + (float)iz * Heightmap::kSpacing);
        rows.coarseFirst = std::max(iz0 - kCavityReach, 0);
        rows.coarseLast = std::min(iz1 + kCavityReach, cells - 1);
        for (int iz = std::max(iz0 - 1, 0); iz <= std::min(iz1 + 1, cells - 1); ++iz)
            for (int ix = std::max(ix0 - 1, 0); ix <= std::min(ix1 + 1, cells - 1); ++ix)
                data.coarseNormals[(size_t)iz * cells + ix] = gridNormalAt(data.coarseHeights, cells, Heightmap::kSpacing, ix, iz);
        for (int iz = rows.coarseFirst; iz <= rows.coarseLast; ++iz)
            for (int ix = std::max(ix0 - kCavityReach, 0); ix <= std::min(ix1 + kCavityReach, cells - 1); ++ix) {
                const size_t i = (size_t)iz * cells + ix;
                uint32_t& packed = data.coarseCavity[i / 4]; // four points per uint
                packed = (packed & ~(0xFFu << (8 * (i % 4)))) | ((uint32_t)gridCavityAt(data.coarseHeights, cells, ix, iz) << (8 * (i % 4)));
            }
    }
    return rows;
}

MeshData Terrain::buildShadowMesh() const {
    // 5 m grid over the fine area: enough for shadows of hills (trees and figures have their own geometry)
    constexpr float kStep = 5.0f;
    const int cells = (int)(2.0f * kDetailHalfSize / kStep);
    const int stride = cells + 1;
    MeshData mesh;
    mesh.vertices.resize((size_t)stride * stride);
    for (int iz = 0; iz < stride; ++iz)
        for (int ix = 0; ix < stride; ++ix) {
            const float x = -kDetailHalfSize + (float)ix * kStep, z = -kDetailHalfSize + (float)iz * kStep;
            mesh.vertices[(size_t)iz * stride + ix] = {.position = {x, heightAt(x, z), z}, .normal = {0, 1, 0}};
        }
    mesh.indices.reserve((size_t)cells * cells * 6);
    for (int iz = 0; iz < cells; ++iz)
        for (int ix = 0; ix < cells; ++ix) {
            uint32_t i00 = (uint32_t)(iz * stride + ix);
            uint32_t i10 = i00 + 1;
            uint32_t i01 = i00 + (uint32_t)stride;
            uint32_t i11 = i01 + 1;
            mesh.indices.insert(mesh.indices.end(), {i00, i01, i10, i10, i01, i11});
        }
    return mesh;
}

static_assert(kMinBedHalf > Terrain::kDetailSpacing, "the stream bed must be wider than the terrain grid");

MeshData Terrain::buildWaterfallMesh() const {
    MeshData mesh;
    constexpr float kGravity = 9.81f; // m/s²
    for (const Waterfall& f : water_.waterfalls()) {
        const Vec3 dir{f.dirX, 0.0f, f.dirZ}, across{-f.dirZ, 0.0f, f.dirX};
        const float height = f.top - f.bottom;
        // Throw over the edge: speed there (m/s) and fall time to the water level (s); the curtain ends 0.3 m below it
        const float v0 = 0.9f + f.width * 0.08f;
        const float fallTime = std::sqrt(2.0f * (height + 0.3f) / kGravity);
        const int rows = std::clamp((int)(height / 0.5f), 12, 40);
        const int columns = std::clamp((int)(f.width / 0.3f), 4, 12);
        for (int layer = 0; layer < 2; ++layer) {
            // Second layer somewhat in front and narrower: depth in the curtain (like the waterfalls in RiME)
            const float ahead = 0.12f * (float)layer, narrow = 1.0f - 0.15f * (float)layer;
            const uint32_t base = (uint32_t)mesh.vertices.size();
            for (int row = 0; row <= rows; ++row) {
                const float tau = fallTime * (float)row / (float)rows;
                const float drop = 0.5f * kGravity * tau * tau; // fallen distance (m)
                // Edge somewhat behind the wall, above the stones there; the curtain detaches forwards
                const Vec3 center = Vec3{f.x, f.top + 0.15f - drop, f.z} + dir * (v0 * tau - 0.3f + ahead);
                // Tangent of the path and normal (points forward, out of the wall)
                const Vec3 tangent = normalize(dir * v0 - Vec3{0.0f, kGravity * tau, 0.0f});
                Vec3 normal = normalize(cross(tangent, across));
                if (dot(normal, dir) < 0.0f) normal = normal * -1.0f;
                const float halfWidth = f.width * 0.5f * narrow * (1.0f + 0.35f * (float)row / (float)rows); // fans out
                for (int c = 0; c <= columns; ++c) {
                    const float u = -1.0f + 2.0f * (float)c / (float)columns;
                    mesh.vertices.push_back({.position = center + across * (u * halfWidth),
                                             .normal = normal,
                                             .color = {drop, u, layer == 0 ? height : -height}});
                }
            }
            for (int row = 0; row < rows; ++row)
                for (int c = 0; c < columns; ++c) {
                    const uint32_t a = base + (uint32_t)(row * (columns + 1) + c), b = a + 1;
                    const uint32_t d = a + (uint32_t)(columns + 1), e = d + 1;
                    mesh.indices.insert(mesh.indices.end(), {a, d, b, b, d, e});
                }
        }
    }
    return mesh;
}

MeshData Terrain::buildWaterMesh(std::vector<WaterSurface>& surfaces) const {
    // One grid per body of water at the height of the water level; water.vert raises and lowers it with the wind waves.
    // It reaches a little under the shore, the terrain hides the rest (also where a wave crest briefly sloshes over the
    // shore).
    // Color: r = water depth in m (negative under the shore: water.frag fades the water out softly there), gb =
    // position relative to the center of the body of water (phases of the waves; rivers: relative to what they flow
    // into).
    // Normal: xz = current (m/s, rivers only), y = 1 visible (1..2: plus turbulence in bends/at drops), 0 = discard
    // (river end below the lake surface). extra4: river coordinates (see below), otherwise 0.
    MeshData mesh;
    surfaces.clear();
    if (custom_) return mesh; // custom map: no water yet
    auto sphereOf = [&](size_t firstVertex, float level, bool flat) {
        if (mesh.vertices.size() == firstVertex) return;
        Vec3 lo = mesh.vertices[firstVertex].position, hi = lo;
        for (size_t i = firstVertex; i < mesh.vertices.size(); ++i) {
            const Vec3& p = mesh.vertices[i].position;
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        WaterSurface s{.center = (lo + hi) * 0.5f, .radius = 0, .level = level, .flat = flat};
        for (size_t i = firstVertex; i < mesh.vertices.size(); ++i)
            s.radius = std::max(s.radius, length(mesh.vertices[i].position - s.center));
        s.radius += 0.5f; // waves reach a little above the surface
        surfaces.push_back(s);
    };

    // Flat surface (pond, lake) as a grid around (cx, cz); inside says which cells are water
    auto addGrid = [&](float cx, float cz, float extent, float spacing, float level, auto&& inside) {
        const size_t first = mesh.vertices.size();
        const int n = (int)std::ceil(2.0f * extent / spacing) + 1;
        const float x0 = cx - extent, z0 = cz - extent;
        std::vector<int32_t> index((size_t)n * (size_t)n, -1);
        auto vertex = [&](int ix, int iz) {
            int32_t& id = index[(size_t)iz * (size_t)n + (size_t)ix];
            if (id < 0) {
                const float x = x0 + (float)ix * spacing, z = z0 + (float)iz * spacing;
                const float depth = std::clamp(level - heightAt(x, z), -1.0f, 8.0f);
                id = (int32_t)mesh.vertices.size();
                mesh.vertices.push_back({.position = {x, level, z}, .normal = {0, 1, 0}, .color = {depth, x - cx, z - cz}});
                // Pool under a waterfall: white water around the impact that flows outwards (river coordinates: along =
                // distance from the impact, across = angle; current radial)
                mesh.extra4.resize(mesh.vertices.size() * 4, 0.0f);
                for (const Waterfall& f : water_.waterfalls()) {
                    const float hitX = f.x + f.dirX * 1.6f, hitZ = f.z + f.dirZ * 1.6f;
                    const float dx = x - hitX, dz = z - hitZ, d = std::hypot(dx, dz);
                    if (d > 7.0f || std::abs(level - f.bottom) > 0.05f) continue;
                    const float speed = 0.9f * smoothstep(7.0f, 1.0f, d);
                    const float out = std::max(d, 0.3f);
                    mesh.vertices.back().normal = {dx / out * speed, 1.0f, dz / out * speed};
                    float* e = &mesh.extra4[mesh.extra4.size() - 4];
                    e[0] = d;
                    e[1] = std::atan2(dz * f.dirX - dx * f.dirZ, dx * f.dirX + dz * f.dirZ) * 2.0f; // seam towards the wall
                    e[2] = speed;
                    e[3] = smoothstep(6.0f, 0.8f, d);
                }
            }
            return (uint32_t)id;
        };
        for (int iz = 0; iz + 1 < n; ++iz)
            for (int ix = 0; ix + 1 < n; ++ix) {
                const float x = x0 + ((float)ix + 0.5f) * spacing, z = z0 + ((float)iz + 0.5f) * spacing;
                if (!inside(x, z)) continue;
                const uint32_t a = vertex(ix, iz), b = vertex(ix + 1, iz);
                const uint32_t c = vertex(ix, iz + 1), d = vertex(ix + 1, iz + 1);
                mesh.indices.insert(mesh.indices.end(), {a, c, b, b, c, d});
            }
        sphereOf(first, level, true);
    };

    // Pond: fine grid (0.2 m, about 40 000 triangles) – it lies at the start and is seen from close by
    addGrid(pond_.centerX, pond_.centerZ, pond_.maxRadius() + 2.5f, 0.2f, pond_.waterLevel, [&](float x, float z) {
        const float dx = x - pond_.centerX, dz = z - pond_.centerZ;
        return std::sqrt(dx * dx + dz * dz) <= pond_.radiusAt(std::atan2(dz, dx)) + 2.0f;
    });
    // Lakes: coarser, the larger the coarser (1-3 m; a large lake ~70 000 triangles) – water.frag shows the fine waves
    // anyway
    for (const Lake& lake : water_.lakes())
        addGrid(lake.x, lake.z, lake.maxRadius() + 4.5f, std::clamp(lake.radius / 50.0f, 1.0f, 3.0f), lake.level,
                [&](float x, float z) {
                    const float dx = x - lake.x, dz = z - lake.z;
                    // 4 m beyond the shore line: safely reaches past the spot from which an inflowing river is
                    // discarded (otherwise a gap without water there); the terrain hides the rest. Spring pool: only 1
                    // m – its outflow often drops steeply right away, the surface would otherwise stand above its
                    // channel
                    return std::sqrt(dx * dx + dz * dz) <= lake.radiusAt(std::atan2(dz, dx)) + (lake.source ? 1.0f : 4.0f);
                });

    // Rivers: band along the course, cross-section somewhat wider than the water (reaches under the bank); the water
    // level falls from node to node. Where the river flows into another one, the band ends (otherwise two water
    // surfaces would lie on top of each other). It runs into a lake and is discarded there in the shader (see below).
    //
    // Flow map along the river: in the second stream (extra4) every vertex gets river coordinates – distance along the
    // course (m), position across from the center (m), speed (m/s) and white water (0..1). water.frag lays out patterns
    // in them that are stretched lengthwise and drift with the current (two phases), so the visible motion follows
    // every bend. The speed is greatest in the middle and drops towards the shore; normal.y carries the turbulence
    // (bends, drops).
    for (size_t r = 0; r < water_.rivers().size(); ++r) {
        const River& river = water_.rivers()[r];
        const std::vector<RiverNode>& nodes = river.nodes;
        if (nodes.size() < 2) continue;
        const size_t first = mesh.vertices.size();
        float highest = -1.0e9f;
        // Direction per node (mean of the adjoining segments): this way the cross-sections join without a gap
        auto directionAt = [&](size_t i) {
            const RiverNode& a = nodes[i > 0 ? i - 1 : 0];
            const RiverNode& b = nodes[std::min(i + 1, nodes.size() - 1)];
            const float dx = b.x - a.x, dz = b.z - a.z, len = std::max(std::hypot(dx, dz), 1e-3f);
            return Vec3{dx / len, 0.0f, dz / len};
        };
        const int columns = std::max(3, (int)std::ceil((nodes.back().width + 3.0f) / std::max(0.5f, nodes.back().width / 6.0f)));
        // Per node: gradient (m/m) and curvature (rad/m), each the larger of the adjoining segments. Steep spots are
        // rapids – the water foams there (otherwise you would see almost unclouded to the bottom through the thin,
        // slanted layer); in bends and at drops the surface gets more turbulent
        std::vector<float> slope(nodes.size(), 0.0f), bend(nodes.size(), 0.0f);
        for (size_t i = 0; i + 1 < nodes.size(); ++i) {
            const float len = std::max(0.5f, std::hypot(nodes[i + 1].x - nodes[i].x, nodes[i + 1].z - nodes[i].z));
            const float sl = (nodes[i].level - nodes[i + 1].level) / len;
            const Vec3 da = directionAt(i), db = directionAt(i + 1);
            const float turn = std::acos(std::clamp(da.x * db.x + da.z * db.z, -1.0f, 1.0f)) / len;
            for (size_t k : {i, i + 1}) {
                slope[k] = std::max(slope[k], sl);
                bend[k] = std::max(bend[k], turn);
            }
        }
        float along = 0; // m along the center
        // Tributary (ends in the water of another river): the white water fades out over the last 8 m, otherwise it
        // would end as a straight edge in the other river
        float length = 0;
        for (size_t i = 0; i + 1 < nodes.size(); ++i) length += std::hypot(nodes[i + 1].x - nodes[i].x, nodes[i + 1].z - nodes[i].z);
        const bool tributary = water_.insideOtherWater(nodes.back().x, nodes.back().z, &river, false, 0.0f);
        int previousRow = -1; // first index of the last row, -1 = none (gap)
        for (size_t i = 0; i + 1 < nodes.size(); ++i) {
            const RiverNode &a = nodes[i], &b = nodes[i + 1];
            const Vec3 da = directionAt(i), db = directionAt(i + 1);
            const float segment = std::hypot(b.x - a.x, b.z - a.z);
            const int steps = std::max(1, (int)std::ceil(segment / 2.0f));
            for (int s = (i == 0 ? 0 : 1); s <= steps; ++s) {
                const float t = (float)s / (float)steps;
                if (s > 0) along += segment / (float)steps;
                const float cx = a.x + (b.x - a.x) * t, cz = a.z + (b.z - a.z) * t;
                const float level = a.level + (b.level - a.level) * t, width = a.width + (b.width - a.width) * t;
                Vec3 dir = normalize(da * (1.0f - t) + db * t);
                const float half = bedHalfWidth(width) + 1.5f; // beyond the bed (reaches under the bank)
                // Deep in the lake: no water of its own here. At the lake shore and in another river the row stays and
                // is discarded per point (otherwise a wedge of water would be missing between the surfaces for an
                // obliquely inflowing river)
                float centerLake = 0;
                if (water_.lakeShore(cx, cz, centerLake) < -(half + 3.0f)) {
                    previousRow = -1;
                    continue;
                }
                const float sl = slope[i] + (slope[i + 1] - slope[i]) * t, bn = bend[i] + (bend[i + 1] - bend[i]) * t;
                const float rapid = smoothstep(0.03f, 0.12f, sl);
                const float unrest = std::max(smoothstep(0.004f, 0.03f, bn), smoothstep(0.01f, 0.05f, sl));
                // Speed: larger rivers and steeper gradients flow faster (m/s)
                const float speed = std::clamp(0.5f + width * 0.03f + sl * 25.0f, 0.5f, 3.0f);
                const int row = (int)mesh.vertices.size();
                for (int c = 0; c <= columns; ++c) {
                    const float u = -half + 2.0f * half * (float)c / (float)columns;
                    const float x = cx - dir.z * u, z = cz + dir.x * u;
                    // Fast in the middle, slower towards the shore (artistic, not a simulation)
                    const float centre = std::clamp(1.0f - std::abs(u) / bedHalfWidth(width), 0.0f, 1.0f);
                    float y = level, flow = speed * (0.2f + 0.8f * smoothstep(0.0f, 1.0f, centre));
                    // Mouth into a lake (like the transition materials in the Water plugin of the Unreal Engine): the
                    // water level there already lies at lake height in the river data (WaterSystem::build), here the
                    // current comes to rest. Where the lake surface lies, the band is exactly like the lake (height,
                    // current 0, wave phases) and is discarded in the shader (normal.y = 0): water writes no depth, two
                    // surfaces on top of each other would otherwise give edges
                    float keep = 1.0f + unrest, foam = rapid;
                    if (tributary) foam *= smoothstep(0.0f, 8.0f, length - along);
                    float lakeLevel = 0;
                    const float shore = water_.lakeShore(x, z, lakeLevel);
                    // The river's own spring pool: the river flows out, not in – only discard in the pool itself
                    const bool ownSource = river.sourceRadius > 0.0f && std::abs(lakeLevel - nodes.front().level) < 0.05f;
                    if (ownSource && shore < -1.5f) keep = 0.0f;
                    if (shore < WaterSystem::kMouthCalm && !ownSource) {
                        const float calm = smoothstep(0.0f, WaterSystem::kMouthCalm, shore);
                        flow *= calm;
                        foam *= calm;
                        keep = 1.0f + unrest * calm;
                        if (shore < 5.0f) y = lakeLevel;
                        if (shore < -1.5f) keep = 0.0f; // lake surface reaches up to +4 m: in between both overlap equally
                    }
                    // In the water of the river it flows into: that one draws there. Up to its bed edge (its band
                    // reaches 1.5 m beyond, the border between the points safely lies before it) – otherwise a wedge
                    // would lie above it
                    if (water_.insideOtherWater(x, z, &river, false, 0.0f)) keep = 0.0f;
                    // Never above the water level the world knows here (nearest spot of the river): in bends at steep
                    // steps the straight cross-section would otherwise lie above the lower water next to it
                    if (const float local = water_.levelAt(x, z); local > WaterSystem::kNoWater && y > local + 0.05f)
                        y = local;
                    const float depth = std::clamp(y - heightAt(x, z), -1.0f, 8.0f);
                    mesh.vertices.push_back({.position = {x, y, z},
                                             .normal = {dir.x * flow, keep, dir.z * flow},
                                             .color = {depth, x - river.originX, z - river.originZ}});
                    mesh.extra4.resize(mesh.vertices.size() * 4, 0.0f);
                    float* e = &mesh.extra4[mesh.extra4.size() - 4];
                    e[0] = along;
                    e[1] = u;
                    e[2] = flow;
                    e[3] = foam;
                    highest = std::max(highest, y);
                }
                if (previousRow >= 0)
                    for (int c = 0; c < columns; ++c) {
                        const uint32_t p0 = (uint32_t)(previousRow + c), p1 = p0 + 1;
                        const uint32_t q0 = (uint32_t)(row + c), q1 = q0 + 1;
                        mesh.indices.insert(mesh.indices.end(), {p0, q0, p1, p1, q0, q1});
                    }
                previousRow = row;
            }
        }
        sphereOf(first, highest, false);
    }
    mesh.extra4.resize(mesh.vertices.size() * 4, 0.0f); // pond and lakes: no river coordinates
    return mesh;
}
