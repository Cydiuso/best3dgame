#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

// Races of the player figures – shared by server and game.
//
// The race is chosen when first entering a world and stored in the save state (like a character); after that it is
// fixed in this world. Every race has a small advantage. As far as movement is concerned, server and prediction compute
// with the same values (simulatePlayer), everything else is decided by the server.
// At most four: the player list packs the race into 2 bits (Protocol.cpp, PlayerListMsg)
enum class Race : uint8_t { Human = 0, Elf = 1, Orc = 2, Moosling = 3 };
constexpr int kRaceCount = 4;

struct RaceDef {
    const char* name;      // for the UI (Latin-1 only)
    const char* key;       // in files and on the command line
    const char* advantage; // advantage in a few words
    float       moveSpeed; // factor on walking and sprinting speed
    float       jumpSpeed; // factor on the take-off speed (jump height grows with the square)
    int         chopPower; // chop points per axe blow, normally kChopPowerNormal (see treeToughness)
    int         bonusWood; // additional wood per felled tree
    int         staminaRegen; // stamina regeneration in tenths of a point per tick (normally kStaminaRegenPerTick = 2)
    float       eyeHeight;    // m above the feet: first-person camera (matching the model, PlayerModel.cpp)
};

// A normal axe blow counts 2 chop points – so an orc blow with 3 points can be worth "one and a half blows" without
// fractions, and different races may chop at one tree together.
constexpr int kChopPowerNormal = 2;

const RaceDef&      raceDef(Race race);
// Unknown values (network, files) become human
Race                raceFromIndex(int index);
std::optional<Race> raceFromKey(std::string_view key); // "human", "elf", "orc", "mossling" (case does not matter)
