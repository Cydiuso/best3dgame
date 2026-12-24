#pragma once

#include <span>
#include <unordered_map>
#include <vector>

#include "math/Math.h"
#include "renderer/ParticleData.h"
#include "renderer/TreeData.h"
#include "world/Details.h"
#include "world/Wind.h"

class World;
struct WorldClock;
struct MoveObstacles;

// Ambience (visuals only, client only): what moves in the air and on the ground of a landscape - fog banks, falling
// leaves, birds, butterflies, midges, beetles, fireflies at night, rain. Which of it there is and how much says the
// template of the landscape (LandscapeLife, world/Details.h); a plant says whether it loses leaves.
//
// The same for all players, without a single byte of network: everything is a fixed function of place and shared time.
// The world is divided into cells; whether there is something in a cell and where is decided by a random value from the
// cell coordinates, the motion by a formula over the server time (server tick, known to every client) and the time of
// day (WorldClock, run by the server). What one player sees, another sees the same at the same place.
//
// What when:
//  - Fog banks: dense in the morning, looser at night, none at noon; more in hollows and at the pond. Drift with the
//  wind, strong wind blows them away.
//  - Leaves: plants nearby that lose leaves drop one now and then; it tumbles, drifts with the wind (direction and strength
//  at the start of the fall, Wind.h), then lies briefly and fades (on the pond it floats). The stronger the wind, the
//  more leaves it tears off and the farther it carries them.
//  - Whirled-up leaves: from medium wind on a gust lifts a few leaves off the ground here and there, carries them along
//  circling and drops them again – a lot under plants that lose leaves, little in the open, none where no such plant
//  grows.
//  - Birds: during the day now and then a flock high up, occasionally a circling bird of prey.
//  - Insects: during the day butterflies just above the ground and (rarely) beetles on it; midge swarms mainly at the
//  pond.
//  - Fireflies: at night, more at the pond.
//  - Rain (rainAmount in DayCycle.h: the weather or what the server set): streaks around the camera, slanted by the
//  wind; none falls under a roof (shelter: the boxes, shapes and free structures near the camera).
//
// Performance: per frame a few hundred particles on the CPU (cells in the surroundings, plants within 40 m),
// sorted and drawn in one draw. At most the fog is expensive (large translucent surfaces = overdraw); it is therefore
// faded out near the camera and fully off at noon. If fog is in the picture, the renderer draws in two passes (as for
// the water reflection), so the fog can read the depth. Measured: <= 0.06 ms.
class Ambience {
public:
    // treeHeights[i] = height of World::trees()[i] in m (from the tree models); life = what there is besides leaves and rain
    void reset(const World& world, std::vector<float> treeHeights, const LandscapeLife& life);

    // Particles for this frame, sorted back to front. time = shared time in s (server time), wind = wind of the world
    // (also at earlier times: a leaf flies with the wind that blew when it took off), motions = trees that are being or
    // have been felled (they drop no leaves), rain = 0..1, shelter = what keeps the rain off (nullptr = nothing)
    void build(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind,
               std::span<const TreeMotion> motions, float rain, const MoveObstacles* shelter,
               std::vector<ParticleInstance>& out);

private:
    void addFog(const Vec3& camera, float strength, double time);
    void addLeaves(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind,
                   std::span<const TreeMotion> motions);
    void addWhirls(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind);
    void addBirds(const Vec3& camera, float day, double time);
    void addFireflies(const Vec3& camera, float amount, double time);
    void addInsects(const Vec3& camera, float hours, float day, float dry, double time); // dry: 0 in rain
    void addRain(const Vec3& camera, float amount, float windStrength, double time, const MoveObstacles* shelter);
    // Height of the roof over the 1 m cell of (x, z), -1e9 = open sky; asked of shelter once a second per cell
    float roofAt(float x, float z, float top, const MoveObstacles& shelter);

    // Ground below (x, z): terrain, above the pond the water surface
    float groundAt(float x, float z) const;
    // 1 at the pond shore, 0 from range m distance on
    float nearPond(float x, float z, float range) const;
    void  add(ParticleKind kind, const Vec3& pos, float size, const Vec3& color, float alpha, float angle = 0,
              float phase = 0, float seed = 0);

    const World*                  world_ = nullptr;
    std::vector<float>            treeHeights_;
    LandscapeLife                 life_;
    bool                          leaves_ = false; // a plant that loses leaves grows here
    std::vector<ParticleInstance> particles_;
    std::vector<uint8_t>          treeMoving_; // per tree: currently in TreeMotion (no leaves)
    std::vector<Vec3>             nearTrees_;  // trees near the camera (x, z; y = 1 loses leaves, 0.4 does not)
    Vec3                          windDir_{0.85f, 0.0f, 0.53f}; // wind of this frame (without the short sway)
    std::unordered_map<int64_t, float> roofs_; // rain: roofAt per cell, forgotten once a second (doors, new walls)
    double                        roofsTime_ = -1.0;
};
