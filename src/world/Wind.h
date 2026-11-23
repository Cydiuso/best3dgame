#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

struct WorldClock;

// Wind: a shared wind direction and strength for trees, grass, clouds, leaves, fog and sound.
//
// Like the weather (DayCycle.h) a fixed function of server time and seed – all players see and hear the same wind
// without anything being transferred. Only a fixed strength (debug panel, --wind) is sent by the server in the clock
// (WorldClock::wind).
//
// - Strength 0 (calm) .. 1 (storm): changes in phases of about 12 min, mostly a light to fresh breeze.
// - Direction: one main direction per world; turns slowly (±70° in phases of 10 min) and sways slightly on top (±12° in
// about half a minute) – "slight variations".
// - Gusts: a pattern of patches (about 30 m large) that moves over the land with the wind. In a gust it blows stronger,
// weaker in between. windGust() here and in shaders/common.glsl compute the same (same hash), so the sound fits what
// the grass is doing right now.
// - Gust pattern: how far the wind has carried it since server time 0 – the integral over the changing direction, at a
// fixed speed (every client computes it for itself this way, also for past times).
// - Clouds: move faster or slower depending on the strength, but never not at all (up there it always blows a little).
// Because not every client knows a fixed strength from the start, the server runs the offset in the clock
// (WorldClock::cloudX/Z, advanceClouds) and sends it along; in between the client keeps computing the same way.
// Clouds at altitude: 3 m/s in calm, ~10 m/s in a breeze (0.3), 25 m/s in a storm
inline float cloudSpeed(float strength) { return 3.0f + 22.0f * strength; }
constexpr float kWindGustSpeed = 7.0f;   // m/s, the gust pattern moves over the ground this fast
constexpr float kWindGustCell = 32.0f;   // m, size of the gust patches (noise grid)
constexpr int   kWindGustCells = 64;     // the pattern repeats after 64 cells (2048 m) – seamlessly shiftable
constexpr float kWindGustPeriod = kWindGustCell * (float)kWindGustCells;

// Strength from the weather, 0..1
float weatherWind(double serverSeconds, uint32_t seed, int weather = 0); // weather: WorldSettings::weather
// Strength that currently applies: the fixed one from the debug panel or the weather
float windStrength(const WorldClock& clock, double serverSeconds, uint32_t seed);
// Wind speed at the ground for the strength (m/s): 0 -> 1 m/s, 0.3 -> ~5 m/s (breeze), 1 -> 18 m/s (storm)
inline float windSpeed(float strength) { return 1.0f + 17.0f * strength; }

// Direction the wind blows to (horizontal, normalized). slowOnly: without the short sway (clouds)
Vec3 windDirection(double serverSeconds, uint32_t seed, bool slowOnly = false);

// Let the clouds move on with the wind by dt seconds (WorldClock::cloudX/Z); server, local game and client between two
// snapshots. After 200 km the offset starts over (otherwise too large for floating-point numbers; a rare jump)
void advanceClouds(WorldClock& clock, double serverSeconds, uint32_t seed, float dt);

// Wind of one frame
struct Wind {
    Vec3  direction{0.85f, 0.0f, 0.53f}; // where it blows to (normalized)
    float strength = 0.3f;               // 0..1
    float gustX = 0, gustZ = 0;          // offset of the gust pattern (m, 0..kWindGustPeriod)
    float cloudX = 0, cloudZ = 0;        // offset of the clouds (m, from WorldClock)
};

// Gust at (x, z): 0 (lull between the gusts) .. 1 (in the middle of a gust)
float windGust(const Wind& wind, float x, float z);
// Local strength including gust (0..~1.4)
inline float windLocal(const Wind& wind, float x, float z) {
    return wind.strength * (0.55f + 0.9f * windGust(wind, x, z));
}

// Computes the wind at a server time. Keeps the accumulated offset per 10 min section (the integral from 0 on would
// otherwise be expensive every frame after a long runtime); the sums always arise in the same order, so the result is
// the same on all clients, no matter when they join.
class WindModel {
public:
    void reset(uint32_t seed);
    uint32_t seed() const { return seed_; }
    Wind at(const WorldClock& clock, double serverSeconds) const;

private:
    // Offset at wind speed 1 m/s (m) at time t
    void drift(double t, double& x, double& z) const;

    uint32_t                    seed_ = 0;
    mutable std::vector<double> prefix_; // per section k: offset at the start (x, z alternating)
};
