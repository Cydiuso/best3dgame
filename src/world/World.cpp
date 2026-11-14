#include "world/World.h"

#include <algorithm>
#include <cmath>

#include "world/Grass.h"
#include "renderer/TerrainData.h"

namespace {
std::vector<Occluder> crownsOf(std::span<const Tree> trees) {
    std::vector<Occluder> occluders;
    occluders.reserve(trees.size());
    for (const Tree& t : trees) occluders.push_back({t.x, t.z, t.crownRadius});
    return occluders;
}
} // namespace

World::World(uint32_t seed, bool testLayout)
    : seed_(seed),
      terrain_(seed),
      trees_(testLayout ? placeTestTrees(terrain_) : placeTrees(terrain_, seed)),
      occlusion_(Terrain::kDetailHalfSize, Terrain::kDetailSpacing, crownsOf(trees_)) {
    buildTreeGrid();
}

void World::buildTreeGrid() {
    gridSide_ = (int)std::ceil(2.0f * Terrain::kDetailHalfSize / kGridCell);
    auto cellOf = [&](float x, float z) {
        const int cx = std::clamp((int)std::floor((x + Terrain::kDetailHalfSize) / kGridCell), 0, gridSide_ - 1);
        const int cz = std::clamp((int)std::floor((z + Terrain::kDetailHalfSize) / kGridCell), 0, gridSide_ - 1);
        return (size_t)cz * gridSide_ + cx;
    };
    // Zählen, Anfänge aufsummieren, einsortieren (eine zusammenhängende Liste statt vieler kleiner)
    gridStart_.assign((size_t)gridSide_ * gridSide_ + 1, 0);
    for (const Tree& t : trees_) ++gridStart_[cellOf(t.x, t.z) + 1];
    for (size_t i = 1; i < gridStart_.size(); ++i) gridStart_[i] += gridStart_[i - 1];
    gridTrees_.resize(trees_.size());
    std::vector<uint32_t> fill(gridStart_.begin(), gridStart_.end() - 1);
    for (size_t i = 0; i < trees_.size(); ++i) gridTrees_[fill[cellOf(trees_[i].x, trees_[i].z)]++] = (uint32_t)i;
}

void World::resolveCollision(Vec3& position, float radius) const {
    // Nur die Zellen um die Position (Stämme sind dünn: die Nachbarzellen genügen)
    const int cx = (int)std::floor((position.x + Terrain::kDetailHalfSize) / kGridCell);
    const int cz = (int)std::floor((position.z + Terrain::kDetailHalfSize) / kGridCell);
    for (int z = std::max(cz - 1, 0); z <= std::min(cz + 1, gridSide_ - 1); ++z)
        for (int x = std::max(cx - 1, 0); x <= std::min(cx + 1, gridSide_ - 1); ++x)
            for (uint32_t k = gridStart_[(size_t)z * gridSide_ + x]; k < gridStart_[(size_t)z * gridSide_ + x + 1]; ++k)
                pushOutOfTree(trees_[gridTrees_[k]], position, radius);
}

void World::pushOutOfTree(const Tree& t, Vec3& position, float radius) {
    float dx = position.x - t.x, dz = position.z - t.z;
    float minDist = radius + t.trunkRadius;
    float distSq = dx * dx + dz * dz;
    if (distSq >= minDist * minDist || distSq < 1e-8f) return;
    float dist = std::sqrt(distSq);
    float push = (minDist - dist) / dist;
    position.x += dx * push;
    position.z += dz * push;
}

TerrainData World::buildTerrainData() const { return terrain_.buildRenderData(occlusion_); }

MeshData World::buildTerrainShadowMesh() const { return terrain_.buildShadowMesh(); }

MeshData World::buildWaterMesh() const { return terrain_.buildWaterMesh(); }


