#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "math/Math.h"

class World;

// Factions (sides) of the player figures – shared by server and game.
//
// What factions there are is the data of a project: its templates of the base type "faction" (logic/Project.cpp),
// each with a name, a color (banner, name tags), a description and where its camp lies (direction and distance from
// the world center). A project with factions lets them fight each other: players of the same faction cannot hurt each
// other, all others can (canDamage). Its members enter the game at the camp and are revived there after death. The
// server puts a new player on the side with the fewest players (rune node "Put player on a side", API "faction"),
// the save state keeps it. The camps follow from the world (seed) - or from the map, where a spawn point has the name
// of the faction -, server and game compute them the same.
// At most four: the player list packs the faction into 2 bits (Protocol.cpp, PlayerListMsg).
enum class Faction : uint8_t { First = 0 };
constexpr int     kMaxFactions = 4;
constexpr Faction kNoFactionWish = (Faction)255; // a player who wishes for no faction (ConnectMsg)

struct FactionDef {
    std::string name;        // the template's name: for the UI (data, not translated) and in save states
    std::string description; // a few words (where the camp lies)
    uint32_t    color = 0x8A8A8A; // sRGB 0xRRGGBB: banners, name tags
    float       campAngle = 0;    // direction of the camp from the world center (radians, 0 = -z, clockwise)
    float       campDistance = 70; // m from the world center
    // A spawn point of the map with the faction's name is its camp instead (Project::factionCatalogOf)
    bool        campOnMap = false;
    float       campX = 0, campZ = 0; // m
};

// The factions a match computes with (the server thread: its project; the game: the content of its server). Empty
// (nullptr): no factions. Set like useItems (rules/Equipment.h).
struct FactionCatalog {
    std::vector<FactionDef> factions; // (at most kMaxFactions; index = Faction)
};
void useFactions(std::shared_ptr<const FactionCatalog> catalog);
int               factionCount(); // of the current catalog (0: no factions)
const FactionDef& factionDef(Faction faction); // unknown: a neutral one without a name
// Unknown values (network) become the first faction
Faction                factionFromIndex(int index);
// A faction of the current catalog by its name (case does not matter); older save states: grove, iron, ember = 1st-3rd
std::optional<Faction> factionFromKey(std::string_view key);

// Who can damage whom: only players of different factions
inline bool canDamage(Faction attacker, Faction target) { return attacker != target; }

// A spot for a camp in the valley: in this direction (radians, 0 = -z, clockwise) at this distance from the center,
// moved inwards onto dry ground away from the pond
Vec3 campSpot(const World& world, float angle, float distance);
// Center of the camp (banner) of a faction on the terrain: the spawn point of its name on the map, or direction and
// distance from the center
Vec3 factionCamp(const World& world, Faction faction);
