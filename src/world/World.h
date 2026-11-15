#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "world/Trees.h"
#include "renderer/GrassData.h"

struct TerrainData;

// Die Spielwelt: Gelände, Teich, Bäume und Gras. Wird aus einem Seed deterministisch erzeugt.
class World {
public:
    static constexpr float kPlayerLimit = 1200.0f; // Spieler bleibt in -1200..1200 m (im feinen Gelände-Gitter)

    // testLayout: Bäume an festen Stellen statt aus dem Seed (Testwelt, nur im lokalen Spiel – ein Server
    // kennt sie nicht)
    explicit World(uint32_t seed, const WorldSettings& settings = {}, bool testLayout = false);
    const WorldSettings& settings() const { return settings_; }
    uint32_t             seed() const { return seed_; }

    const Terrain&        terrain() const { return terrain_; }
    std::span<const Tree> trees() const { return trees_; }

    // Schiebt einen Kreis (Spieler) aus Hindernissen heraus
    void resolveCollision(Vec3& position, float radius) const;

    TerrainData buildTerrainData() const;      // Höhen für den Gelände-Renderer
    MeshData  buildTerrainShadowMesh() const;  // grobes Mesh des Tals (Raytracing-Schatten)
    MeshData  buildWaterMesh(std::vector<WaterSurface>& surfaces) const; // siehe Terrain::buildWaterMesh
    MeshData  buildWaterfallMesh() const { return terrain_.buildWaterfallMesh(); }
    const OcclusionMap& occlusion() const { return occlusion_; } // Abdunklung unter Kronen (Gras, Gelände)

private:
    // Raster für die Kollision: je kGridCell-m-Zelle die Bäume darin (zehntausende Bäume – nicht alle prüfen)
    static constexpr float kGridCell = 16.0f;
    void        buildTreeGrid();
    void fitTrunks();
    static void pushOutOfTree(const Tree& t, Vec3& position, float radius);

    uint32_t              seed_;
    WorldSettings         settings_;
    Terrain               terrain_;
    std::vector<Tree>     trees_;
    OcclusionMap          occlusion_; // Abdunklung unter den Baumkronen
    int                   gridSide_ = 0;
    std::vector<uint32_t> gridStart_; // Zelle i: Bäume gridTrees_[gridStart_[i] .. gridStart_[i+1])
    std::vector<uint32_t> gridTrees_;
};
