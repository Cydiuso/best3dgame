#include "rules/Match.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "math/Noise.h"
#include "rules/Faction.h"
#include "world/World.h"

namespace {
constexpr float kOpenArea = 250.0f; // m: where enemy spawn points and gathering spots lie in a world without a border
} // namespace

float areaRadius(const WorldSettings& s) { return s.areaMeters; }

const char* matchPhaseName(PhaseKind phase) {
    switch (phase) {
    case PhaseKind::Setup: return trKey("Preparation");
    case PhaseKind::Prepare: return trKey("Preparation");
    case PhaseKind::Attack: return trKey("Attack");
    case PhaseKind::Won: return trKey("Won");
    case PhaseKind::Lost: return trKey("Lost");
    }
    return "";
}

Vec3 defaultStart(const World& world) {
    const MapPlaces& places = world.places();
    if (!places.spawns.empty() || world.terrain().custom()) { // a map: its first spawn point, otherwise its middle
        const float x = places.spawns.empty() ? 0.0f : places.spawns.front().x;
        const float z = places.spawns.empty() ? 0.0f : places.spawns.front().z;
        return {x, world.terrain().heightAt(x, z), z};
    }
    return campSpot(world, 0, 70); // (a landscape from the seed: a spot 70 m north of the middle)
}

Vec3 enemySpawnFor(const World& world, uint32_t seed, int round) {
    // Map with placed spawn points: number 1 the first, then in turn
    if (const std::vector<Vec3>& spawns = world.places().enemySpawns; !spawns.empty())
        return spawns[(size_t)(std::max(round, 1) - 1) % spawns.size()];
    const float angle = hashToUnit(round, 7, seed + 4242) * 2.0f * kPi;
    const float area = areaRadius(world.settings());
    const float start = (area > 0 ? area : kOpenArea) + kSpawnBeyond;
    const Terrain& terrain = world.terrain();
    // Outwards until the spot is dry and not too steep (past a lake); when in doubt the first
    float x = std::sin(angle) * start, z = -std::cos(angle) * start;
    for (float d = start; d < start + 120.0f; d += 6.0f) {
        const float px = std::sin(angle) * d, pz = -std::cos(angle) * d;
        if (terrain.isUnderWater(px, pz) || terrain.normalAt(px, pz, 2.0f).y < 0.85f) continue;
        x = px;
        z = pz;
        break;
    }
    return {x, terrain.heightAt(x, z), z};
}

bool insideArea(const WorldSettings& s, float x, float z) {
    const float r = areaRadius(s);
    return r <= 0 || x * x + z * z <= r * r;
}

void clampToArea(const WorldSettings& s, float& x, float& z) {
    const float r = areaRadius(s), d = std::sqrt(x * x + z * z);
    if (r <= 0 || d <= r) return;
    x *= r / d;
    z *= r / d;
}

std::string groundProblem(const World& world, float x, float z) {
    const Terrain& terrain = world.terrain();
    if (!insideArea(world.settings(), x, z)) return trKey("outside the area");
    if (terrain.isUnderWater(x, z) || terrain.shoreDistance(x, z) < 1.0f) return trKey("too close to the water");
    if (terrain.normalAt(x, z, 1.0f).y < 0.85f) return trKey("too steep");
    Vec3 p{x, 0, z};
    world.resolveCollision(p, 0.6f);
    if (std::abs(p.x - x) + std::abs(p.z - z) > 0.01f) return trKey("too close to a plant");
    return {};
}
