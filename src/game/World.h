#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "game/OcclusionMap.h"
#include "game/Terrain.h"
#include "game/Trees.h"
#include "renderer/GrassData.h"

// Die Spielwelt: Gelände, Teich, Bäume und Gras. Wird aus einem Seed deterministisch erzeugt.
class World {
public:
    static constexpr float kPlayerLimit = 160.0f; // Spieler bleibt in -160..160 m

    explicit World(uint32_t seed);

    const Terrain&        terrain() const { return terrain_; }
    std::span<const Tree> trees() const { return trees_; }

    // Schiebt einen Kreis (Spieler) aus Hindernissen heraus
    void resolveCollision(Vec3& position, float radius) const;

    MeshData  buildTerrainMesh() const;
    MeshData  buildTreeMesh() const;
    MeshData  buildWaterMesh() const;
    GrassData buildGrass() const;

private:
    uint32_t          seed_;
    Terrain           terrain_;
    std::vector<Tree> trees_;
    OcclusionMap      occlusion_; // Abdunklung unter den Baumkronen
};
