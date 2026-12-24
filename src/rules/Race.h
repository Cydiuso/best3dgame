#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "math/Math.h"

// What an upright figure looks like (FigureShape) and the races of the players - shared by server and game.
//
// The engine knows no peoples: a figure is put together from building blocks with neutral names (build, face, hair,
// horns, clothes, colors), and which of them make up whom is the data of a project - templates of the base types
// "race" and "figure" (logic/Project.cpp figureShapeOf). models/PlayerModel builds the mesh from a shape. A project
// without such templates has the neutral figure: plain human proportions in plain clothes.

// Several colors a figure takes by turns: which one a player has follows from their number, so the players of a match
// look different and everyone sees the same
struct FigureColors {
    std::array<uint32_t, 8> colors{};
    uint8_t                 count = 0;
    constexpr FigureColors(std::initializer_list<uint32_t> list) {
        for (const uint32_t color : list)
            if (count < colors.size()) colors[count++] = color;
    }
    uint32_t pick(uint32_t index) const { return count > 0 ? colors[index % count] : 0x808080u; }
    bool     operator==(const FigureColors&) const = default;
};

// The building blocks. Their order is that of the options in the templates (logic/Project.cpp figureProperties)
enum class FigureEars : uint8_t { None, Round, Long, Pointed, Flat };
enum class FigureBrows : uint8_t { None, Straight, Fine, Heavy, Ridge };
enum class FigureNose : uint8_t { Narrow, Wide, Knob };
enum class FigureMouth : uint8_t { Straight, Smile, Pout };
enum class FigureTeeth : uint8_t { None, Tusks };
enum class FigureHair : uint8_t { None, Short, Long, Ponytail, Crest, Hood, Thin };
enum class FigureBeard : uint8_t { None, Short, Long };
enum class FigureHorns : uint8_t { None, Twigs, Horns };
enum class FigureClothes : uint8_t { Underwear, Plain, Tunic };
enum class FigureHeadgear : uint8_t { None, Cap, Hat, Helmet };

struct FigureShape {
    // Build: factors on the human one
    Vec3  body{1, 1, 1};    // whole figure: width, height, depth
    Vec3  head{1, 1, 1};    // only the head
    float legLength = 1;    // thigh and shin (short, stocky legs); the feet stay
    float armLength = 1;    // upper and lower arm; the hands stay
    float hunch = 0;        // upper body tilted forwards (radians), the head still looks straight ahead
    float eyeSize = 1;
    float earSize = 1;
    float eyeHeight = 1.7f; // m above the feet: first-person camera, swimming, name tag

    FigureEars     ears = FigureEars::Round;
    FigureBrows    brows = FigureBrows::Straight;
    FigureNose     nose = FigureNose::Narrow;
    FigureMouth    mouth = FigureMouth::Straight;
    FigureTeeth    teeth = FigureTeeth::None;
    FigureHair     hair = FigureHair::Short;
    FigureBeard    beard = FigureBeard::None;
    FigureHorns    horns = FigureHorns::None;
    FigureClothes  clothes = FigureClothes::Plain;     // what it wears where no item covers it
    FigureHeadgear headgear = FigureHeadgear::None;    // the same on the head
    bool           glowingEyes = false;
    bool           skinLips = false; // the lips are a darker skin instead of lipColor (enemies)

    // Colors (sRGB 0xRRGGBB); the shirt has the color of the player (PlayerPose::shirtColor)
    FigureColors skin{0xF2CBA8, 0xE3B08A, 0xC98F66, 0x9E6B47, 0x6F4A32};
    FigureColors hairColor{0x2B1E16, 0x5A3A22, 0x8A5A2B, 0xC9A060, 0x161616, 0x7A3A1E};
    FigureColors eyes{0x4A3020, 0x3A6EA5, 0x4F7A4A};
    uint32_t     lipColor = 0xA85A55;
    uint32_t     hornColor = 0x4A3826;  // horns, twigs and brows without hair (FigureBrows::Ridge)
    uint32_t     trousers = 0x3A4152;   // also the underpants
    uint32_t     shoes = 0x4A3526;
    uint32_t     hatColor = 0x6B5A4A, hatAccent = 0x3A2E24; // headgear and its band, visor or crest
};
// Height of the eyes of a figure of this build (m above the feet), upright
float standingEyeHeight(const FigureShape& shape);
// The figure of everyone who has no other: human proportions, plain clothes
const FigureShape& neutralFigure();

// The race of a player: the place among the templates "race" of the project (rules like Faction, rules/Faction.h).
// Each has a look and its values (speed, jump, stamina, work, yield). A project without such templates has no races:
// everyone is the neutral figure with neutral values.
//
// A player chooses it (before the world or in it, where the project offers that); it is stored in the save state of the
// world like a character. As far as movement is concerned, server and prediction compute with the same values
// (simulatePlayer), everything else is decided by the server.
enum class Race : uint8_t { First = 0, None = 255 }; // None: the neutral values (enemies move with them)
constexpr int kMaxRaces = 8; // (the player list packs the race into 3 bits: Protocol.cpp, PlayerListMsg)

struct RaceDef {
    std::string name;                          // of the template (data of the project; empty: no races)
    std::string advantage;                     // what sets it apart, in a few words
    float       moveSpeed = 1.0f;              // factor on walking and sprinting speed
    float       jumpSpeed = 1.0f;              // factor on the take-off speed (jump height grows with the square)
    float       workPower = 1.0f;              // factor on the work points of a blow with a tool (blowPoints)
    int         extraYield = 0;                // so much more of what a felled plant gives
    int         staminaRegen = 2;              // stamina regeneration in tenths of a point per tick (kStaminaRegenPerTick)
    float       eyeHeight = 1.7f;              // m above the feet: first-person camera (that of its shape)
    FigureShape shape;
};

// The races a match computes with, in the order of their templates
struct RaceCatalog {
    std::vector<RaceDef> races;
};

// The catalog the current thread computes with (the server thread: its project; the game: the content of its server).
// Empty (nullptr): no races. Set like useItems (rules/Equipment.h).
void useRaces(std::shared_ptr<const RaceCatalog> catalog);

// Of the current catalog, the neutral values for a place it does not have (no allocation: simulatePlayer calls it
// every tick)
const RaceDef& raceDef(Race race);
int            raceCount();        // of the current project; 0 = it has none
bool           racesOffered();     // the current project has races
// The race a player plays with this wish (the name of a race, a wish of another project or none): that one if the
// project has it, otherwise its first
Race           offeredRace(std::string_view wish);

Race                raceFromIndex(int index); // unknown places (network) become the first
// A race of the current catalog by its name (case does not matter) or its place from 1
std::optional<Race> raceFromName(std::string_view name);
