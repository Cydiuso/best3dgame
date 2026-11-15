#include "rules/Defense.h"

#include <algorithm>
#include <cmath>

#include "math/Noise.h"
#include "rules/Faction.h"
#include "world/World.h"

namespace {
constexpr int   kRounds[WorldSettings::kLevels] = {5, 10, 15, 20};
constexpr float kPrepareMinutes[WorldSettings::kLevels] = {2, 3, 4, 5};
constexpr float kAreaRadius[WorldSettings::kLevels] = {150, 250, 400, 600};      // m
constexpr float kDifficulty[WorldSettings::kLevels] = {0.75f, 1.0f, 1.3f, 1.6f}; // Faktor auf Anzahl, Leben, Schaden

constexpr MonsterDef kMonsters[] = {
    {.name = "Waldwesen", .radius = 0.45f, .height = 2.1f, .swingSeconds = 1.3f, .reach = 2.0f, .aggroRange = 9.0f},
};
} // namespace

int   roundCount(const WorldSettings& s) { return kRounds[s.rounds % WorldSettings::kLevels]; }
float prepareSeconds(const WorldSettings& s) { return kPrepareMinutes[s.prepare % WorldSettings::kLevels] * 60.0f; }
float areaRadius(const WorldSettings& s) { return kAreaRadius[s.area % WorldSettings::kLevels]; }

const char* defensePhaseName(DefensePhase phase) {
    switch (phase) {
    case DefensePhase::Setup: return "Vorbereitung";
    case DefensePhase::Prepare: return "Vorbereitung";
    case DefensePhase::Attack: return "Angriff";
    case DefensePhase::Won: return "Gewonnen";
    case DefensePhase::Lost: return "Verloren";
    }
    return "";
}

Wave waveFor(const WorldSettings& s, int round, int players) {
    const float hard = kDifficulty[s.difficulty % WorldSettings::kLevels];
    const float grow = std::pow(1.15f, (float)(round - 1)); // +15 % je Runde
    // Runde 1: zwei Gegner, dann je Runde anderthalb mehr; jeder weitere Spieler bringt die Hälfte dazu
    const float count = (2.0f + 1.5f * (float)(round - 1)) * hard * (1.0f + 0.5f * (float)std::max(0, players - 1));
    return Wave{
        .count = std::clamp((int)std::lround(count), 1, 120),
        .health = (int)std::lround(55.0f * grow * hard),
        .damage = (int)std::lround(7.0f * grow * hard),
        .nexusDamage = std::max(1, (int)std::lround(3.0f * grow * hard)),
        .gold = 2 + round / 2,
        .speed = std::min(0.9f, 0.45f + 0.04f * (float)(round - 1)),
    };
}

Vec3 defaultNexus(const World& world) { return factionCamp(world, Faction::Grove); }

Vec3 villageFor(const World& world, uint32_t seed, int round) {
    const float angle = hashToUnit(round, 7, seed + 4242) * 2.0f * kPi;
    const float start = areaRadius(world.settings()) + kVillageBeyond;
    const Terrain& terrain = world.terrain();
    // Hinaus, bis der Platz trocken und nicht zu steil ist (an einem See vorbei); im Zweifel der erste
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
// Fester, trockener, nicht zu steiler Boden ohne Baum
std::string groundProblem(const World& world, float x, float z) {
    const Terrain& terrain = world.terrain();
    if (!insideArea(world.settings(), x, z)) return "außerhalb des Gebiets";
    if (terrain.isUnderWater(x, z) || terrain.shoreDistance(x, z) < 1.0f) return "zu nah am Wasser";
    if (terrain.normalAt(x, z, 1.0f).y < 0.85f) return "zu steil";
    Vec3 p{x, 0, z};
    world.resolveCollision(p, 0.6f);
    if (std::abs(p.x - x) + std::abs(p.z - z) > 0.01f) return "zu nah an einem Baum";
    return {};
}
} // namespace

std::string bedSpotProblem(const World& world, float x, float z, float nexusX, float nexusZ,
                           const std::vector<BedView>& beds, uint8_t self) {
    if (std::string ground = groundProblem(world, x, z); !ground.empty()) return ground;
    if (std::hypot(x - nexusX, z - nexusZ) < kNexusRadius + 1.2f) return "zu nah am Nexus";
    for (const BedView& b : beds)
        if (b.owner != self && std::hypot(x - b.x, z - b.z) < kBedSpacing) return "zu nah an einem anderen Bett";
    return {};
}

std::string nexusSpotProblem(const World& world, float x, float z, const std::vector<BedView>& beds) {
    if (std::string ground = groundProblem(world, x, z); !ground.empty()) return ground;
    const float r = areaRadius(world.settings());
    if (x * x + z * z > (r - kNexusFromEdge) * (r - kNexusFromEdge)) return "zu nah an der Grenze";
    for (const BedView& b : beds)
        if (std::hypot(x - b.x, z - b.z) < kNexusRadius + 1.2f) return "zu nah an einem Bett";
    return {};
}

const MonsterDef& monsterDef(MonsterKind kind) {
    const size_t i = (size_t)kind;
    return kMonsters[i < std::size(kMonsters) ? i : 0];
}
