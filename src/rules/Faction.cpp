#include "rules/Faction.h"

#include <cctype>
#include <cmath>
#include <iterator>

#include "world/World.h"

namespace {
// Drei Lager im gleichen Abstand um die Mitte, mit kräftigen, aber gedeckten Bannerfarben
constexpr FactionDef kFactions[kFactionCount] = {
    {.name = "Hainbund", .key = "hainbund", .description = "Lager im Norden",
     .color = 0x4E8A46, .campAngle = 0.0f},
    {.name = "Eisenwacht", .key = "eisenwacht", .description = "Lager im Südosten",
     .color = 0x4F6F9A, .campAngle = 2.0f * kPi / 3.0f},
    {.name = "Glutklan", .key = "glutklan", .description = "Lager im Südwesten",
     .color = 0xB5532E, .campAngle = 4.0f * kPi / 3.0f},
};

constexpr float kCampDistance = 70.0f; // m vom Weltmittelpunkt (die Spieler bleiben in ±160 m)
constexpr float kPondMargin = 6.0f;    // m Abstand zum Teichufer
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
    // Vom Wunschabstand nach innen gehen, bis der Platz trocken ist und nicht am Teich liegt
    // (kommt nur vor, wenn der Teich in dieser Welt genau in der Richtung des Lagers liegt)
    float x = 0, z = 0;
    for (float distance = kCampDistance; distance >= 20.0f; distance -= 5.0f) {
        x = std::sin(def.campAngle) * distance;
        z = -std::cos(def.campAngle) * distance;
        const Pond& pond = terrain.pond();
        if (!terrain.isUnderWater(x, z) && pond.distanceTo(x, z) > pond.maxRadius() + kPondMargin) break;
    }
    Vec3 p{x, 0, z};
    world.resolveCollision(p, 0.6f); // nicht in einen Baumstamm
    p.y = terrain.heightAt(p.x, p.z);
    return p;
}
