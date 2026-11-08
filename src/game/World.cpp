#include "game/World.h"

#include <cmath>

#include "game/Grass.h"

namespace {
std::vector<Occluder> crownsOf(std::span<const Tree> trees) {
    std::vector<Occluder> occluders;
    occluders.reserve(trees.size());
    for (const Tree& t : trees) occluders.push_back({t.x, t.z, t.crownRadius});
    return occluders;
}
} // namespace

World::World(uint32_t seed)
    : seed_(seed),
      terrain_(seed),
      trees_(placeTrees(terrain_, seed)),
      occlusion_(Terrain::kHalfSize, Terrain::kSpacing, crownsOf(trees_)) {}

void World::resolveCollision(Vec3& position, float radius) const {
    for (const Tree& t : trees_) {
        float dx = position.x - t.x, dz = position.z - t.z;
        float minDist = radius + t.trunkRadius;
        float distSq = dx * dx + dz * dz;
        if (distSq >= minDist * minDist || distSq < 1e-8f) continue;
        float dist = std::sqrt(distSq);
        float push = (minDist - dist) / dist;
        position.x += dx * push;
        position.z += dz * push;
    }
}

MeshData World::buildTerrainMesh() const { return terrain_.buildMesh(occlusion_); }

MeshData World::buildTreeMesh() const { return ::buildTreeMesh(trees_, seed_); }

MeshData World::buildWaterMesh() const { return terrain_.buildWaterMesh(); }

GrassData World::buildGrass() const {
    // So weit, wie der Spieler Gras sehen kann
    return generateGrass(terrain_, occlusion_, kPlayerLimit + kGrassDrawDistance, seed_);
}
