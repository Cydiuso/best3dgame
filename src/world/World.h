#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "world/Trees.h"
#include "renderer/GrassData.h"

// Die Spielwelt: Gelände, Teich, Bäume und Gras. Wird aus einem Seed deterministisch erzeugt.
class World {
public:
    static constexpr float kPlayerLimit = 160.0f; // Spieler bleibt in -160..160 m

    // testLayout: Bäume an festen Stellen statt aus dem Seed (Testwelt, nur im lokalen Spiel – ein Server
    // kennt sie nicht)
    explicit World(uint32_t seed, bool testLayout = false);

    const Terrain&        terrain() const { return terrain_; }
    std::span<const Tree> trees() const { return trees_; }

    // Schiebt einen Kreis (Spieler) aus Hindernissen heraus
    void resolveCollision(Vec3& position, float radius) const;

    MeshData  buildTerrainMesh() const;
    MeshData  buildWaterMesh() const;
    GrassData buildGrass() const;

private:
    uint32_t          seed_;
    Terrain           terrain_;
    std::vector<Tree> trees_;
    OcclusionMap      occlusion_; // Abdunklung unter den Baumkronen
};
