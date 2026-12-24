#pragma once

#include <cstdint>
#include <memory>

#include "world/HeightGrid.h"
#include "world/Heightmap.h"
#include "world/OcclusionMap.h"
#include "world/Water.h"
#include "world/WorldSettings.h"
#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/TerrainData.h"

// Pond: hollow in the terrain, shore slightly irregular
struct Pond {
    float centerX = 0, centerZ = 0;
    float radius = 0;     // mean radius of the hollow
    float waterLevel = 0; // height of the water surface

    // Radius in direction angle (radians), gives a natural shore shape
    float radiusAt(float angle) const;
    float maxRadius() const { return radius * 1.22f; }
    float distanceTo(float x, float z) const;
};

struct TerrainData;

// The land of a world: hills, dunes or a plain (LandForm), a pond near the start, mountains all around (Heightmap),
// lakes and rivers - or the heights of a custom map. The height is a function, so players, server and display use the
// same.
class Terrain {
public:
    static constexpr float kHalfSize = Heightmap::kHalfExtent; // terrain reaches from -8192 to +8192 m
    // Fine grid around the valley (display from close by, darkening under trees, shadow scene): up to ±1280 m, one
    // point every 2.5 m. Farther out the coarse grid of the heightmap is enough.
    static constexpr float kDetailHalfSize = 1280.0f;
    static constexpr float kDetailSpacing = 2.5f;

    explicit Terrain(uint32_t seed, const WorldSettings& settings = {});
    // Custom map (scene, editor): heights from grid instead of from the seed – without mountains around, pond, lakes
    // and rivers.
    // grid stays shared: if the editor reshapes it, the new height applies immediately (upload again afterwards)
    Terrain(uint32_t seed, std::shared_ptr<const HeightGrid> grid);
    bool custom() const { return custom_ != nullptr; }

    float heightAt(float x, float z) const;
    Vec3  normalAt(float x, float z, float eps = 0.5f) const;

    const Pond& pond() const { return pond_; }
    const WaterSystem& water() const { return water_; } // lakes and rivers (without the pond)
    // Water level at (x, z) if there is a body of water there (pond, lake, river; the water stands where the terrain
    // lies lower), otherwise WaterSystem::kNoWater
    float waterLevelAt(float x, float z) const;
    bool  isUnderWater(float x, float z) const { return heightAt(x, z) < waterLevelAt(x, z); }
    // Distance to the nearest shore (m, negative in the water; a large value far away from everything)
    float shoreDistance(float x, float z) const;

    // Heights and ground info for the terrain renderer; occlusion must lie on the fine grid
    // (kDetailHalfSize/kDetailSpacing)
    TerrainData buildRenderData(const OcclusionMap& occlusion) const;
    // After the heights have changed in the rectangle x0..x1, z0..z1 (m; editor: the brush on a custom map): compute
    // only what depends on them anew in data. Returns the rows of the grids that changed
    TerrainRows updateRenderData(TerrainData& data, const OcclusionMap& occlusion, float x0, float z0, float x1,
                                 float z1) const;
    // Coarse mesh of the valley for the ray-tracing shadow scene (hills cast shadows)
    MeshData buildShadowMesh() const;
    // Water of all bodies of water in one mesh (pond, lakes, rivers); surfaces gets sphere and water level per body of
    // water, the pond first
    MeshData buildWaterMesh(std::vector<WaterSurface>& surfaces) const;
    // Curtains of the waterfalls (WaterSystem::waterfalls): per fall two slightly offset layers along the throw
    // parabola from the edge to just below the water level of the pool. Color: r = fallen distance (m), g = across from
    // the center (-1..1), b = fall height (m; second layer negative) – waterfall.vert/.frag
    MeshData buildWaterfallMesh() const;

private:
    void detailPoint(TerrainData& data, const OcclusionMap& occlusion, int ix, int iz) const; // one point of the fine grid
    float hillHeight(float x, float z) const; // the hills alone
    float landHeight(float x, float z) const; // hills, mountains and steps, without water
    void  noPond();

    uint32_t  seed_;
    LandForm  form_;
    std::shared_ptr<const HeightGrid> custom_; // custom map, otherwise empty
    Heightmap   heightmap_;
    Pond        pond_;
    WaterSystem water_;
    float     pondGround_ = 0; // terrain height around the pond (leveled)
};
