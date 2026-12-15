// Factions: the catalog of the factions of a project and where their camps lie (rules/Faction.h)
#include "rules/Faction.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "world/World.h"

namespace {
thread_local std::shared_ptr<const FactionCatalog> currentFactions; // (empty: no factions)
const FactionDef kNoFaction;

constexpr float kPondMargin = 6.0f; // m distance to the pond shore

bool sameKey(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) {
               return std::tolower((unsigned char)x) == std::tolower((unsigned char)y);
           });
}
} // namespace

void useFactions(std::shared_ptr<const FactionCatalog> catalog) { currentFactions = std::move(catalog); }

int factionCount() { return currentFactions ? (int)currentFactions->factions.size() : 0; }

const FactionDef& factionDef(Faction faction) {
    const size_t i = (size_t)faction;
    return currentFactions && i < currentFactions->factions.size() ? currentFactions->factions[i] : kNoFaction;
}

Faction factionFromIndex(int index) { return index >= 0 && index < kMaxFactions ? (Faction)index : Faction::First; }

std::optional<Faction> factionFromKey(std::string_view key) {
    for (int i = 0; i < factionCount(); ++i)
        if (sameKey(currentFactions->factions[(size_t)i].name, key)) return (Faction)i;
    // (save states from when the engine had three fixed factions)
    constexpr std::string_view kOldKeys[] = {"grove", "iron", "ember"};
    for (int i = 0; i < 3; ++i)
        if (sameKey(kOldKeys[i], key)) return (Faction)i;
    return std::nullopt;
}

Vec3 campSpot(const World& world, float angle, float distance) {
    const Terrain& terrain = world.terrain();
    // Go inwards from the desired distance until the spot is dry and not at the pond (only happens if the pond lies
    // exactly in the direction of the camp in this world)
    float x = 0, z = 0;
    for (float d = distance; d >= std::min(distance, 20.0f); d -= 5.0f) {
        x = std::sin(angle) * d;
        z = -std::cos(angle) * d;
        const Pond& pond = terrain.pond();
        if (!terrain.isUnderWater(x, z) && pond.distanceTo(x, z) > pond.maxRadius() + kPondMargin) break;
    }
    Vec3 p{x, 0, z};
    world.resolveCollision(p, 0.6f); // not into a tree trunk
    p.y = terrain.heightAt(p.x, p.z);
    return p;
}

Vec3 factionCamp(const World& world, Faction faction) {
    const FactionDef& def = factionDef(faction);
    if (def.campOnMap) return {def.campX, world.terrain().heightAt(def.campX, def.campZ), def.campZ};
    return campSpot(world, def.campAngle, def.campDistance);
}
