#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "math/Math.h"

class World;

// Factions of the player figures – shared by server and game.
//
// The player picks the faction in the main menu (character); it applies anew on every join of a world. Players of the
// same faction cannot hurt each other, all others can (canDamage). Every faction has a camp with a banner where its
// members enter the game and are revived after death. The camps follow from the world (seed), server and game compute
// them the same.
enum class Faction : uint8_t { Grove = 0, Iron = 1, Ember = 2 };
constexpr int kFactionCount = 3;

struct FactionDef {
    const char* name;        // for the UI (Latin-1 only)
    const char* key;         // in files and on the command line
    const char* description; // where the camp lies (for the selection in the menu)
    uint32_t    color;       // sRGB 0xRRGGBB: banners, name tags
    float       campAngle;   // direction of the camp from the world center (radians, 0 = -z, clockwise)
};

const FactionDef&      factionDef(Faction faction);
// Unknown values (network, files) become the first faction
Faction                factionFromIndex(int index);
std::optional<Faction> factionFromKey(std::string_view key); // "grove", "iron", "ember"

// Who can damage whom: only players of different factions
inline bool canDamage(Faction attacker, Faction target) { return attacker != target; }

// Center of the camp (banner) on the terrain: on dry ground, not in the pond
Vec3 factionCamp(const World& world, Faction faction);
