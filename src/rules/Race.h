#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

// Races of the player figures – shared by server and game.
//
// The engine only knows four built-in figure looks (Race: human, elf, orc, mossling), each with its eye height. What a
// race can do is the data of a project: its templates of the base type "race" (logic/Project.cpp) each name the look
// they apply to and its values (speed, jump, stamina, chopping, wood). A project without such templates has no races:
// every figure computes with the neutral values, the look is only a look.
//
// The race is chosen in the main menu and stored in the save state of a world (like a character); after that it is
// fixed in this world. As far as movement is concerned, server and prediction compute with the same values
// (simulatePlayer), everything else is decided by the server.
// At most four: the player list packs the race into 2 bits (Protocol.cpp, PlayerListMsg)
enum class Race : uint8_t { Human = 0, Elf = 1, Orc = 2, Moosling = 3 };
constexpr int kRaceCount = 4;

// A normal axe blow counts 2 chop points – so a blow with 3 points can be worth "one and a half blows" without
// fractions, and different races may chop at one tree together.
constexpr int kChopPowerNormal = 2;

struct RaceDef {
    std::string name;      // for the UI: the name of the look (translated) or of the project's template (data)
    const char* key = "";  // the look in files and on the command line
    std::string advantage; // what sets it apart, in a few words (a look alone: what it looks like)
    float       moveSpeed = 1.0f;              // factor on walking and sprinting speed
    float       jumpSpeed = 1.0f;              // factor on the take-off speed (jump height grows with the square)
    int         chopPower = kChopPowerNormal;  // chop points per axe blow (see treeToughness)
    int         bonusWood = 0;                 // additional wood per felled tree
    int         staminaRegen = 2;              // stamina regeneration in tenths of a point per tick (kStaminaRegenPerTick)
    float       eyeHeight = 1.7f;              // m above the feet: first-person camera (matching the model, PlayerModel.cpp)
    bool        translated = true;             // name and advantage are English texts of the engine (tr), not data
};

// The races a match computes with: per look its values; offered = the project has a template for this look
struct RaceCatalog {
    std::array<RaceDef, kRaceCount> races;
    std::array<bool, kRaceCount>    offered{};
    bool any() const { return offered[0] || offered[1] || offered[2] || offered[3]; }
};

// The catalog the current thread computes with (the server thread: its project; the game: the content of its server).
// Empty (nullptr): the neutral looks. Set like useItems (rules/Equipment.h).
void useRaces(std::shared_ptr<const RaceCatalog> catalog);
// The neutral values of a look (no project); a new catalog starts with these
const RaceDef& raceLook(Race race);

const RaceDef& raceDef(Race race); // of the current catalog (no allocation: simulatePlayer calls it every tick)
bool           racesOffered();      // the current project has races
// The race a player plays with this wish: the wish if the project offers it (or has no races), otherwise its first race
Race           offeredRace(Race wish);
// Name and advantage for the UI (translated where they are texts of the engine)
std::string    raceName(Race race);
std::string    raceAdvantage(Race race);

// Unknown values (network, files) become human
Race                raceFromIndex(int index);
std::optional<Race> raceFromKey(std::string_view key); // "human", "elf", "orc", "mossling" (case does not matter)
