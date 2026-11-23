#include "rules/Faction.h"

#include <cctype>
#include <cmath>
#include <iterator>

#include "core/Text.h"
#include "world/World.h"

namespace {
// Three camps at equal distance around the center, with strong but muted banner colors
constexpr FactionDef kFactions[kFactionCount] = {
    {.name = trKey("Grove League"), .key = "grove", .description = trKey("Camp in the north"),
     .color = 0x4E8A46, .campAngle = 0.0f},
    {.name = trKey("Iron Watch"), .key = "iron", .description = trKey("Camp in the southeast"),
     .color = 0x4F6F9A, .campAngle = 2.0f * kPi / 3.0f},
    {.name = trKey("Ember Clan"), .key = "ember", .description = trKey("Camp in the southwest"),
     .color = 0xB5532E, .campAngle = 4.0f * kPi / 3.0f},
};

constexpr float kCampDistance = 70.0f; // m from the world center (the players stay within ±160 m)
constexpr float kPondMargin = 6.0f;    // m distance to the pond shore
} // namespace

const FactionDef& factionDef(Faction faction) { return kFactions[(size_t)factionFromIndex((int)faction)]; }

Faction factionFromIndex(int index) {
    return index >= 0 && index < kFactionCount ? (Faction)index : Faction::Grove;
}

std::optional<Faction> factionFromKey(std::string_view key) {
    for (int i = 0; i < kFactionCount; ++i) {
        const std::string_view k = kFactions[i].key;
        if (k.size() != key.size()) continue;
        bool same = true;
        for (size_t c = 0; c < k.size(); ++c) same &= std::tolower((unsigned char)key[c]) == k[c];
        if (same) return (Faction)i;
    }
    return std::nullopt;
}

Vec3 factionCamp(const World& world, Faction faction) {
    const FactionDef& def = factionDef(faction);
    const Terrain& terrain = world.terrain();
    // Go inwards from the desired distance until the spot is dry and not at the pond (only happens if the pond lies
    // exactly in the direction of the camp in this world)
    float x = 0, z = 0;
    for (float distance = kCampDistance; distance >= 20.0f; distance -= 5.0f) {
        x = std::sin(def.campAngle) * distance;
        z = -std::cos(def.campAngle) * distance;
        const Pond& pond = terrain.pond();
        if (!terrain.isUnderWater(x, z) && pond.distanceTo(x, z) > pond.maxRadius() + kPondMargin) break;
    }
    Vec3 p{x, 0, z};
    world.resolveCollision(p, 0.6f); // not into a tree trunk
    p.y = terrain.heightAt(p.x, p.z);
    return p;
}
