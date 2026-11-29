#include "rules/Defense.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "math/Noise.h"
#include "rules/Faction.h"
#include "world/World.h"

namespace {
constexpr int   kRounds[WorldSettings::kLevels] = {5, 10, 15, 20};
constexpr float kPrepareMinutes[WorldSettings::kLevels] = {2, 3, 4, 5};
constexpr float kAreaRadius[WorldSettings::kLevels] = {150, 250, 400, 600};      // m
constexpr float kDifficulty[WorldSettings::kLevels] = {0.75f, 1.0f, 1.3f, 1.6f}; // factor on count, health, damage
} // namespace

int   roundCount(const WorldSettings& s) { return kRounds[s.rounds % WorldSettings::kLevels]; }
float prepareSeconds(const WorldSettings& s) { return kPrepareMinutes[s.prepare % WorldSettings::kLevels] * 60.0f; }
float areaRadius(const WorldSettings& s) { return kAreaRadius[s.area % WorldSettings::kLevels]; }

const char* defensePhaseName(DefensePhase phase) {
    switch (phase) {
    case DefensePhase::Setup: return trKey("Preparation");
    case DefensePhase::Prepare: return trKey("Preparation");
    case DefensePhase::Attack: return trKey("Attack");
    case DefensePhase::Won: return trKey("Won");
    case DefensePhase::Lost: return trKey("Lost");
    }
    return "";
}

float difficultyFactor(const WorldSettings& s) { return kDifficulty[s.difficulty % WorldSettings::kLevels]; }

Vec3 defaultStart(const World& world) {
    const MapPlaces& places = world.places();
    if (!places.spawns.empty() || world.terrain().custom()) { // a map: its first spawn point, otherwise its middle
        const float x = places.spawns.empty() ? 0.0f : places.spawns.front().x;
        const float z = places.spawns.empty() ? 0.0f : places.spawns.front().z;
        return {x, world.terrain().heightAt(x, z), z};
    }
    return factionCamp(world, Faction::Grove);
}

Vec3 villageFor(const World& world, uint32_t seed, int round) {
    // Map with placed enemy villages: round 1 the first, then in turn
    if (const std::vector<Vec3>& villages = world.places().villages; !villages.empty())
        return villages[(size_t)(std::max(round, 1) - 1) % villages.size()];
    const float angle = hashToUnit(round, 7, seed + 4242) * 2.0f * kPi;
    const float start = areaRadius(world.settings()) + kVillageBeyond;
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
    return x * x + z * z <= r * r;
}

void clampToArea(const WorldSettings& s, float& x, float& z) {
    const float r = areaRadius(s), d = std::sqrt(x * x + z * z);
    if (d <= r) return;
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
    if (std::abs(p.x - x) + std::abs(p.z - z) > 0.01f) return trKey("too close to a tree");
    return {};
}
