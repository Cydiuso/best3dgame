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

Vec3 defaultNexus(const World& world) {
    const MapPlaces& places = world.places();
    if (places.nexus) return *places.nexus;
    if (world.terrain().custom()) { // custom map without a nexus: at the first spawn point, otherwise in the middle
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

namespace {
// Solid, dry, not too steep ground without a tree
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
} // namespace

std::string bedSpotProblem(const World& world, float x, float z, float nexusX, float nexusZ,
                           const std::vector<BedView>& beds, uint8_t self) {
    if (std::string ground = groundProblem(world, x, z); !ground.empty()) return ground;
    if (std::hypot(x - nexusX, z - nexusZ) < kNexusRadius + 1.2f) return trKey("too close to the nexus");
    for (const BedView& b : beds)
        if (b.owner != self && std::hypot(x - b.x, z - b.z) < kBedSpacing) return trKey("too close to another bed");
    return {};
}

float bedYawStep(float yaw) {
    // as in the network (Protocol.cpp DefenseMsg): whole 1/256 turns, -128..127
    const int step = (int)std::lround(std::remainder(yaw, 2.0f * kPi) / (2.0f * kPi) * 256.0f) & 0xFF;
    return (float)(int8_t)step / 256.0f * 2.0f * kPi;
}

float bedGroundHeight(const World& world, float x, float z, float yaw) {
    const Terrain& terrain = world.terrain();
    const float c = std::cos(yaw), s = std::sin(yaw);
    float lowest = terrain.heightAt(x, z);
    for (float lx : {-kBedLegX, kBedLegX})
        for (float lz : {-kBedLegZ, kBedLegZ}) // rotated like model.vert
            lowest = std::min(lowest, terrain.heightAt(x + c * lx - s * lz, z + s * lx + c * lz));
    return lowest;
}

void appendBedColliders(const World& world, const BedView& bed, std::vector<TurnedBox>& out) {
    const float ground = bedGroundHeight(world, bed.x, bed.z, bed.yaw);
    // bottom edge below the ground: on a slope you stand higher on the uphill side than the lowest foot
    out.push_back({.x = bed.x, .z = bed.z, .halfWidth = kBedHalfWidth, .halfLength = kBedHalfLength, .yaw = bed.yaw,
                   .bottom = ground - 1.0f, .top = ground + kBedTop});
    // Headboard: thinner, higher box at the -z end (local); center rotated as in fromBox (PlayerMovement.cpp)
    const float lz = -kBedHalfLength + kHeadboardDepth * 0.5f;
    out.push_back({.x = bed.x - std::sin(bed.yaw) * lz, .z = bed.z + std::cos(bed.yaw) * lz,
                   .halfWidth = kBedHalfWidth, .halfLength = kHeadboardDepth * 0.5f, .yaw = bed.yaw,
                   .bottom = ground - 1.0f, .top = ground + kHeadboardTop});
}

PlayerState restingState(const World& world, const BedView& bed, const PlayerState& before) {
    PlayerState s = before;
    const float ground = bedGroundHeight(world, bed.x, bed.z, bed.yaw);
    s.feet = {bed.x - std::sin(bed.yaw) * kRestFootEnd, ground + kBedTop, bed.z + std::cos(bed.yaw) * kRestFootEnd};
    s.yaw = bed.yaw;
    s.pitch = 0;
    s.velForward = s.velRight = s.velY = 0;
    s.onGround = true;
    s.lying = true;
    return s;
}

std::string nexusSpotProblem(const World& world, float x, float z, const std::vector<BedView>& beds) {
    if (std::string ground = groundProblem(world, x, z); !ground.empty()) return ground;
    const float r = areaRadius(world.settings());
    if (x * x + z * z > (r - kNexusFromEdge) * (r - kNexusFromEdge)) return trKey("too close to the border");
    for (const BedView& b : beds)
        if (std::hypot(x - b.x, z - b.z) < kNexusRadius + 1.2f) return trKey("too close to a bed");
    return {};
}
