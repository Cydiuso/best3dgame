#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "world/Trees.h"
#include "world/Grass.h"
#include "renderer/GrassData.h"

struct TerrainData;

// Places that a map (scene, scene/Scene.h) prescribes for the match. Empty = as before from seed and terrain. Server
// and client read them from the same scene
struct MapPlaces {
    struct Spawn {
        float x = 0, z = 0; // m
        float yaw = 0;      // radians, view direction at the start
        float y = 0;        // m, height of the object (side view: you start on the block below it)
    };
    std::vector<Spawn>  spawns;   // start points of the players (as long as they have no bed)
    std::vector<Vec3>   enemySpawns; // enemy spawn points: number 1 is the first, then in turn
};

// The game world: terrain, pond, trees and grass. Generated deterministically from a seed.
class World {
public:
    static constexpr float kPlayerLimit = 1200.0f; // the player stays within -1200..1200 m (in the fine terrain grid)

    // plants: the species of the project (world/Plants.h; nullptr = none – then no plant can stand in this world);
    // which of them grow by themselves say the settings (WorldSettings::plants)
    explicit World(uint32_t seed, const WorldSettings& settings = {}, std::shared_ptr<const PlantCatalog> plants = nullptr);
    // Custom map (scene): terrain from grid, trees as placed (species, position x/z, size, rotation, variant – World
    // recomputes height and dimensions). seed only picks tree models and grass anymore
    // settings: only the settings of the match (game mode, rounds, area, ...) – the landscape comes from grid
    World(uint32_t seed, std::shared_ptr<const HeightGrid> grid, std::span<const Tree> trees,
          const WorldSettings& settings = {}, std::shared_ptr<const PlantCatalog> plants = nullptr);
    const WorldSettings& settings() const { return settings_; }
    const MapPlaces&     places() const { return places_; }
    void                 setPlaces(MapPlaces places) { places_ = std::move(places); }
    uint32_t             seed() const { return seed_; }

    const Terrain&        terrain() const { return terrain_; }
    std::span<const Tree> trees() const { return trees_; }
    const PlantCatalog&   plants() const { return plants_ ? *plants_ : noPlants(); }
    const PlantDef&       plant(const Tree& tree) const { return plants_->plants[tree.species]; } // (a tree of this world)
    // Add trees (scene in seed mode: hand-placed ones in addition to those from the seed); height as given, trunk
    // and darkening are fitted anew. Only while building – the numbers of the trees (Felling, network) depend on it
    void addTrees(std::span<const Tree> trees);
    // Takes away the trees whose trunk stands in one of these rectangles (a map in seed mode: Scene::treeClearings).
    // Only while building, before addTrees - like it, it changes the numbers of the trees
    void clearTrees(std::span<const GrassBare> areas);
    // Whether a trunk at (x, z) stands in one of the rectangles (the editor shows the same plants)
    static bool inClearing(float x, float z, std::span<const GrassBare> areas);

    // Pushes a circle (player) out of obstacles
    // Push out of tree trunks. felled (per tree 1 = felled, Felling::felledFlags; empty = all standing): only the stump
    // of a felled tree remains – whoever is at most stepUp below it with the feet steps onto it
    void resolveCollision(Vec3& position, float radius, std::span<const uint8_t> felled = {}, float stepUp = 0) const;
    // Top edge of a stump under the feet (to stand on), otherwise -1e9
    float stumpGround(const Vec3& feet, std::span<const uint8_t> felled, float stepUp) const;

    TerrainData buildTerrainData() const;      // heights for the terrain renderer
    // Only what the heights in the rectangle x0..x1, z0..z1 (m) determine, after they have changed (Terrain::
    // updateRenderData; the trunk feet stay). Returns the rows that changed
    TerrainRows updateTerrainData(TerrainData& data, float x0, float z0, float x1, float z1) const {
        return terrain_.updateRenderData(data, occlusion_, x0, z0, x1, z1);
    }
    MeshData  buildTerrainShadowMesh() const;  // coarse mesh of the valley (ray-traced shadows)
    MeshData  buildWaterMesh(std::vector<WaterSurface>& surfaces) const; // see Terrain::buildWaterMesh
    MeshData  buildWaterfallMesh() const { return terrain_.buildWaterfallMesh(); }
    const OcclusionMap& occlusion() const { return occlusion_; } // darkening under crowns (grass, terrain)
    // Main trunk of the standing tree as a chain of points in the world (m), from the ground upwards – rotated and
    // scaled as in the shader tree.vert (crooked trunks: physics of felled trunks, world/LogPhysics)
    void trunkPath(const Tree& tree, std::vector<TrunkPoint>& out) const;

private:
    // Grid for the collision: per kGridCell m cell the trees in it (tens of thousands of trees – do not check all)
    static constexpr float kGridCell = 16.0f;
    void        buildTreeGrid();
    void fitTrunks();
    template <typename Fn>
    void forTreesNear(const Vec3& position, Fn&& fn) const; // trees in the grid cells around position (index)
    static void pushOutOfTree(const Tree& t, Vec3& position, float radius);

    uint32_t              seed_;
    WorldSettings         settings_;
    MapPlaces             places_;
    Terrain               terrain_;
    std::vector<Tree>     trees_;
    OcclusionMap          occlusion_; // darkening under the tree crowns
    int                   gridSide_ = 0;
    std::vector<uint32_t> gridStart_; // cell i: trees gridTrees_[gridStart_[i] .. gridStart_[i+1])
    std::vector<uint32_t> gridTrees_;
    std::shared_ptr<const PlantCatalog>  plants_;
    std::vector<PlantShape>              shapes_; // per model (growPlantShapes)
};
