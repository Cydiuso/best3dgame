#include "world/World.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "models/TreeModels.h"
#include "world/Felling.h"
#include "world/Grass.h"
#include "renderer/TerrainData.h"

namespace {
std::vector<Occluder> crownsOf(std::span<const Tree> trees) {
    std::vector<Occluder> occluders;
    occluders.reserve(trees.size());
    for (const Tree& t : trees) occluders.push_back({t.x, t.z, t.crownRadius});
    return occluders;
}

// The ground of a world without a landscape (WorldSettings::generated): the smallest flat height grid
std::shared_ptr<const HeightGrid> flatGround() {
    auto grid = std::make_shared<HeightGrid>();
    grid->reset(32.0f, 0.0f);
    return grid;
}
} // namespace

World::World(uint32_t seed, const WorldSettings& settings, std::shared_ptr<const PlantCatalog> plants)
    : seed_(seed),
      settings_(settings),
      terrain_(settings.generated() ? Terrain(seed, settings) : Terrain(seed, flatGround())),
      trees_(!settings.generated() || !plants
                 ? std::vector<Tree>{}
                 : placeTrees(terrain_, seed, *plants, PlantMix::parse(settings.plants, *plants), settings.trees)),
      occlusion_(Terrain::kDetailHalfSize, Terrain::kDetailSpacing, crownsOf(trees_)),
      plants_(std::move(plants)) {
    fitTrunks();
    buildTreeGrid();
}

World::World(uint32_t seed, std::shared_ptr<const HeightGrid> grid, std::span<const Tree> trees,
             const WorldSettings& settings, std::shared_ptr<const PlantCatalog> plants)
    : seed_(seed),
      settings_(settings),
      terrain_(seed, std::move(grid)),
      occlusion_(Terrain::kDetailHalfSize, Terrain::kDetailSpacing, {}),
      plants_(std::move(plants)) {
    addTrees(trees);
}

void World::addTrees(std::span<const Tree> trees) {
    trees_.reserve(trees_.size() + trees.size());
    for (const Tree& t : trees) { // height as given (scene: also free in the air)
        if (t.species >= this->plants().plants.size()) continue; // (no such plant in this world)
        trees_.push_back(makeTree(terrain_, this->plants(), t.species, t.x, t.z, t.scale, t.rotation, t.variant));
        trees_.back().y = t.y;
    }
    occlusion_ = OcclusionMap(Terrain::kDetailHalfSize, Terrain::kDetailSpacing, crownsOf(trees_));
    fitTrunks();
    buildTreeGrid();
}

bool World::inClearing(float x, float z, std::span<const GrassBare> areas) {
    for (const GrassBare& a : areas) {
        float dx = x - a.x, dz = z - a.z;
        const float reach = a.halfWidth + a.halfLength; // (a quick test first: farther than both halves is outside)
        if (std::abs(dx) > reach || std::abs(dz) > reach) continue;
        const float c = std::cos(a.yaw), s = std::sin(a.yaw); // into the axes of the rectangle (as the grass does)
        const float lx = c * dx + s * dz, lz = -s * dx + c * dz;
        if (std::abs(lx) <= a.halfWidth && std::abs(lz) <= a.halfLength) return true;
    }
    return false;
}

void World::clearTrees(std::span<const GrassBare> areas) {
    if (areas.empty()) return;
    const size_t before = trees_.size();
    std::erase_if(trees_, [&](const Tree& t) { return inClearing(t.x, t.z, areas); });
    if (trees_.size() == before) return;
    logInfo("World: {} plants of the landscape give way to the map", before - trees_.size());
    occlusion_ = OcclusionMap(Terrain::kDetailHalfSize, Terrain::kDetailSpacing, crownsOf(trees_));
    buildTreeGrid();
}

// Collision at the real trunk of the model (center and thickness including the root flare, rotated and scaled as in the
// shader tree.vert); branches and crown have none
void World::fitTrunks() {
    if (trees_.empty()) return;
    if (shapes_.empty()) shapes_ = growPlantShapes(plants(), seed_); // (once: they follow from species and seed alone)
    for (Tree& t : trees_) {
        const PlantShape& s = shapes_[t.model];
        const float c = std::cos(t.rotation), sn = std::sin(t.rotation);
        t.trunkX = t.x + (c * s.x - sn * s.z) * t.scale;
        t.trunkZ = t.z + (sn * s.x + c * s.z) * t.scale;
        t.trunkRadius = s.radius * t.scale;
        t.height = s.height * t.scale;
    }
}

void World::trunkPath(const Tree& t, std::vector<TrunkPoint>& out) const {
    out.clear();
    if (t.model >= shapes_.size()) return;
    const std::vector<TrunkPoint>& path = shapes_[t.model].path;
    const float c = std::cos(t.rotation), sn = std::sin(t.rotation);
    for (const TrunkPoint& p : path) {
        const Vec3 q = p.pos * t.scale;
        out.push_back({{t.x + c * q.x - sn * q.z, t.y + q.y, t.z + sn * q.x + c * q.z}, p.radius * t.scale});
    }
}

void World::buildTreeGrid() {
    gridSide_ = (int)std::ceil(2.0f * Terrain::kDetailHalfSize / kGridCell);
    auto cellOf = [&](float x, float z) {
        const int cx = std::clamp((int)std::floor((x + Terrain::kDetailHalfSize) / kGridCell), 0, gridSide_ - 1);
        const int cz = std::clamp((int)std::floor((z + Terrain::kDetailHalfSize) / kGridCell), 0, gridSide_ - 1);
        return (size_t)cz * gridSide_ + cx;
    };
    // Count, sum up the starts, sort in (one contiguous list instead of many small ones)
    gridStart_.assign((size_t)gridSide_ * gridSide_ + 1, 0);
    for (const Tree& t : trees_) ++gridStart_[cellOf(t.x, t.z) + 1];
    for (size_t i = 1; i < gridStart_.size(); ++i) gridStart_[i] += gridStart_[i - 1];
    gridTrees_.resize(trees_.size());
    std::vector<uint32_t> fill(gridStart_.begin(), gridStart_.end() - 1);
    for (size_t i = 0; i < trees_.size(); ++i) gridTrees_[fill[cellOf(trees_[i].x, trees_[i].z)]++] = (uint32_t)i;
}

namespace {
// Height of the cut face of a stump (m, world) – like TreeEffects/Felling (fall axis)
float stumpTop(const Tree& t) { return t.y + kStumpHeight * t.scale; }
} // namespace

template <typename Fn>
void World::forTreesNear(const Vec3& position, Fn&& fn) const {
    // Only the cells around the position (trunks are thin: the neighboring cells are enough)
    const int cx = (int)std::floor((position.x + Terrain::kDetailHalfSize) / kGridCell);
    const int cz = (int)std::floor((position.z + Terrain::kDetailHalfSize) / kGridCell);
    for (int z = std::max(cz - 1, 0); z <= std::min(cz + 1, gridSide_ - 1); ++z)
        for (int x = std::max(cx - 1, 0); x <= std::min(cx + 1, gridSide_ - 1); ++x)
            for (uint32_t k = gridStart_[(size_t)z * gridSide_ + x]; k < gridStart_[(size_t)z * gridSide_ + x + 1]; ++k)
                fn(gridTrees_[k]);
}

void World::resolveCollision(Vec3& position, float radius, std::span<const uint8_t> felled, float stepUp) const {
    forTreesNear(position, [&](uint32_t i) {
        const Tree& t = trees_[i];
        if (!t.blocks) return;
        if (i < felled.size() && felled[i] && position.y >= stumpTop(t) - stepUp) return; // over the stump
        pushOutOfTree(t, position, radius);
    });
}

float World::stumpGround(const Vec3& feet, std::span<const uint8_t> felled, float stepUp) const {
    float ground = -1e9f;
    if (felled.empty()) return ground;
    forTreesNear(feet, [&](uint32_t i) {
        if (i >= felled.size() || !felled[i]) return;
        const Tree& t = trees_[i];
        if (!t.blocks || std::hypot(feet.x - t.trunkX, feet.z - t.trunkZ) >= t.trunkRadius) return;
        if (feet.y >= stumpTop(t) - stepUp) ground = std::max(ground, stumpTop(t));
    });
    return ground;
}

void World::pushOutOfTree(const Tree& t, Vec3& position, float radius) {
    float dx = position.x - t.trunkX, dz = position.z - t.trunkZ;
    float minDist = radius + t.trunkRadius;
    float distSq = dx * dx + dz * dz;
    if (distSq >= minDist * minDist || distSq < 1e-8f) return;
    float dist = std::sqrt(distSq);
    float push = (minDist - dist) / dist;
    position.x += dx * push;
    position.z += dz * push;
}

TerrainData World::buildTerrainData() const {
    TerrainData data = terrain_.buildRenderData(occlusion_);
    // Trunk feet: up to two trunks per cell; if more stand in it (rare, dense groups), the thickest stay
    const float cell = TerrainData::kTrunkCell, half = Terrain::kDetailHalfSize;
    data.trunkSide = (int)(2.0f * half / cell);
    data.trunkCells.assign((size_t)data.trunkSide * data.trunkSide * 2, 0u);
    int dropped = 0;
    for (const Tree& t : trees_) {
        const int cx = (int)std::floor((t.x + half) / cell), cz = (int)std::floor((t.z + half) / cell);
        if (cx < 0 || cz < 0 || cx >= data.trunkSide || cz >= data.trunkSide) continue;
        const auto byte = [](float v) { return (uint32_t)std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f); };
        const uint32_t radius = std::clamp((uint32_t)(t.trunkRadius / 0.005f + 0.5f), 1u, 255u);
        const uint32_t packed = byte((t.x + half) / cell - (float)cx) | byte((t.z + half) / cell - (float)cz) << 8 |
                                radius << 16;
        uint32_t* slots = &data.trunkCells[((size_t)cz * data.trunkSide + cx) * 2];
        uint32_t* target = (slots[0] >> 16) == 0 ? &slots[0] : (slots[1] >> 16) == 0 ? &slots[1]
                         : (slots[0] >> 16) < (slots[1] >> 16) ? &slots[0] : &slots[1];
        if ((*target >> 16) != 0) {
            ++dropped;
            if ((*target >> 16) >= radius) continue;
        }
        *target = packed;
    }
    if (dropped > 0) logInfo("Trunk feet: {} trees without room in the grid (only without darkening on the ground)", dropped);
    return data;
}

MeshData World::buildTerrainShadowMesh() const { return terrain_.buildShadowMesh(); }

MeshData World::buildWaterMesh(std::vector<WaterSurface>& surfaces) const {
    return terrain_.buildWaterMesh(surfaces);
}


