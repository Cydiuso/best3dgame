#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "world/WorldSettings.h"

// Lakes and rivers in the valley (in addition to the pond at the start, which stays in Terrain). Generated from seed
// and world settings – the same on client and server – and dig themselves into the terrain (Terrain::heightAt calls
// carve).
//
// Lakes: hollow with an irregular shore; the water level lies just below the lowest point of the rim, the surroundings
// are leveled towards the shore. Flat towards the rim (wading), deep towards the center.
// Rivers: polyline of nodes (every ~8 m) from the valley rim to a lake or across the valley; the course seeks lower
// terrain and meanders (noise). The water level never rises from the source to the mouth – where the terrain rises, the
// bed digs in (bank), where it lies lower, a dam is piled up.
// Brooks (1-3 m wide, shallow), rivers (6-12 m) and one stream (25-40 m).
//
// Queries via a grid (32 m cells over the fine terrain area), so heightAt stays fast.
struct Lake {
    float    x = 0, z = 0;
    float    radius = 0;  // mean radius (m)
    float    level = 0;   // water level (m)
    float    depth = 0;   // greatest depth below the water level (m)
    uint32_t shape = 0;   // random value for the shore shape
    bool     source = false; // spring pool or mountain lake at the beginning of a river (not a target for other rivers)

    float radiusAt(float angle) const; // shore line in direction angle (radians)
    float maxRadius() const { return radius * 1.3f; }
    float shoreBand() const;           // width of the leveled shore outside the shore line (m)
};

// Half width of the river bed at least large enough that the terrain grid (Terrain::kDetailSpacing, 2.5 m) represents
// the channel – otherwise the drawn terrain spans over a narrow brook, and its water only peeks out in patches. Narrow
// brooks thus get a flat, wider bed (the water in it is correspondingly wide)
constexpr float kMinBedHalf = 2.6f; // m
inline float bedHalfWidth(float width) { return width * 0.5f > kMinBedHalf ? width * 0.5f : kMinBedHalf; }

struct RiverNode {
    float x = 0, z = 0;
    float width = 0; // m, water surface
    float level = 0; // water level (m), falls along the course
};

// Where a river comes from (chosen from the terrain, see WaterSystem::build): rivers do not spring in the middle of a
// slope but at the foot of the mountains or in a lake above
enum class RiverSource : uint8_t {
    Spring,    // spring pool at the foot of the slope, stones behind it
    Cave,      // spring from a rock opening in the slope, spring pool in front of it
    Tarn,      // mountain lake, the river is its outflow
    Waterfall, // water emerges at the top of a rock wall and falls into the spring pool at its foot
};

// Waterfall at the source of a river (RiverSource::Waterfall). In front of the wall a niche is dug out down to the rim
// of the pool (WaterSystem::carve): the wall drops almost vertically there, the curtain (Terrain::buildWaterfallMesh,
// waterfall.frag) in front of it
struct Waterfall {
    float x = 0, z = 0;       // foot of the wall, center (m)
    float dirX = 0, dirZ = 1; // from the wall to the pool (normalized)
    float width = 0;          // width of the curtain at the top (m)
    float top = 0;            // height of the edge (m)
    float bottom = 0;         // water level of the pool (m)
    float reach = 0;          // the niche is dug out this far (m) in front of the wall
    float halfWidth = 0;      // half width of the niche (m)
};

struct River {
    std::vector<RiverNode> nodes; // from the source to the mouth
    RiverSource source = RiverSource::Spring;
    float sourceX = 0, sourceZ = 0;       // center of the spring pool or lake (m)
    float sourceDirX = 0, sourceDirZ = 1; // flow direction there (normalized): stones and rock opening lie behind it
    float sourceRadius = 0;               // radius of the spring pool or lake (m)
    float depth = 0;              // depth in the middle (m)
    // Reference point of the wave phases (water.frag): center of the lake or origin of the river it flows into – so the
    // waves at the mouth flow over into the other water surface without a seam
    float originX = 0, originZ = 0;
    float bankReach() const;      // the river shapes the terrain this far (m, from the center)
};

class WaterSystem {
public:
    // This far (m) before the lake shore rivers pass into the lake: the water level sinks to that of the lake, the
    // current comes to rest
    static constexpr float kMouthCalm = 25.0f;
    // ground: terrain height without water (hills and mountains). halfSize: area in which bodies of water may lie (m).
    // Without lakes and rivers in the settings everything stays empty (then nothing changes in the terrain).
    void build(uint32_t seed, const WorldSettings& settings, float halfSize,
               const std::function<float(float, float)>& ground);

    bool empty() const { return lakes_.empty() && rivers_.empty() && waterfalls_.empty(); }
    const std::vector<Lake>&  lakes() const { return lakes_; }
    const std::vector<River>& rivers() const { return rivers_; }
    const std::vector<Waterfall>& waterfalls() const { return waterfalls_; }

    // Terrain h at (x, z) with lakes and river beds
    float carve(float x, float z, float h) const;
    // Water level at (x, z) if the spot lies in a lake or river (the water stands where the terrain is lower);
    // otherwise kNoWater
    static constexpr float kNoWater = -1.0e9f;
    float levelAt(float x, float z) const;
    // Distance to the nearest shore (m): positive outside, negative in the water; a large value far away from
    // everything
    float shoreDistance(float x, float z) const;
    // Does (x, z) lie in a lake or in a river that has priority over self (the mouth target, see outranks)? Mouths and
    // crossings: only the larger body of water draws water there
    // lakes: count lakes too; margin: it still counts this far (m) beyond the river bed (negative: only inside)
    bool insideOtherWater(float x, float z, const River* self, bool lakes = true, float margin = -0.5f) const;
    // Distance (m) to the shore of the nearest lake (negative inside) and its water level; a large value without a lake
    // nearby
    float lakeShore(float x, float z, float& level) const;
    // Flow direction (normalized, x/z) and speed (m/s) at (x, z); 0 outside of rivers
    void flowAt(float x, float z, float& dirX, float& dirZ, float& speed) const;

private:
    struct Segment {
        uint16_t river, node; // segment node -> node + 1
    };
    struct Cell {
        std::vector<uint16_t> lakes;
        std::vector<Segment>  segments;
        std::vector<uint16_t> falls;
    };
    // Nearest spot on a river: distance to the center line, width and water level there, direction
    struct RiverHit {
        float distance = 1.0e9f, width = 0, level = 0, dirX = 0, dirZ = 0;
        const River* river = nullptr;
    };
    RiverHit nearestRiver(float x, float z) const;
    static constexpr int kMaxRivers = 8; // at most this many rivers per world (build generates up to 6)
    int      nearestPerRiver(float x, float z, RiverHit* hits) const; // the nearest spot per river, returns the count
    bool     outranks(const River& a, const River& b) const; // a draws the water at mouths, not b
    bool     nearOtherRiver(float x, float z, const River* self, float margin) const;
    const Cell* cellAt(float x, float z) const;
    float       carveRivers(const Cell& cell, float x, float z, float h, bool nearLake) const; // beds, bank, dam
    void        buildGrid();

    std::vector<Lake>  lakes_;
    std::vector<River> rivers_;
    std::vector<Waterfall> waterfalls_;
    float              halfSize_ = 0;
    int                cellsPerSide_ = 0;
    std::vector<Cell>  cells_;
    static constexpr float kCell = 32.0f; // m
};
