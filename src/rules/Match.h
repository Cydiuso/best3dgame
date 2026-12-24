#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/PlayerMovement.h"
#include "rules/Structure.h"
#include "world/WorldSettings.h"

class World;

// Game mode "defense" (docs/CONCEPT.md) – rules that server and game know the same way.
//
// A match consists of rounds. Before the first round (Setup) and between rounds (Prepare) the players gather and build;
// the first preparation has no time limit, the others last the configured time. If all players vote "ready", the attack
// begins immediately. In the attack (Attack) enemies march from a spawn point beyond the border of the player area
// towards the nexus; the round ends when all are defeated or kAttackSeconds are over (the rest vanish). Afterwards
// everyone is healed. Whoever survives all rounds wins (Won); if the nexus falls, the match is lost (Lost).
// (That is the example "Verteidigung". Its nexus is a structure of the project, rules/Structure.h – the engine only
// knows structures, and enemies that can be ordered to attack one.)
//
// The server decides everything (ServerMatch.cpp); it sends the state as MatchMsg and the enemies as MonstersMsg to
// everyone. The single-player game runs in this mode through a server inside the game (like "host game").
//
// The flow itself (phases, rounds, waves, reward, victory and defeat) is no longer here in C++ but a graph in the
// project (logic/Project.h, assets/projects/verteidigung) – what stays here are the building blocks the graph uses:
// enemy spawn point, player area. PhaseKind is the kind of a phase of the project (ModePhase::kind).

enum class PhaseKind : uint8_t { Setup = 0, Prepare = 1, Attack = 2, Won = 3, Lost = 4 };

constexpr float kAttackSeconds = 600.0f;        // an attack lasts at most this long
constexpr float kCorpseSeconds = 2.5f;           // a defeated enemy still lies there this long (death animation)
constexpr float kMatchRespawnSeconds = 10.0f; // players come back after this many seconds
constexpr float kSpawnBeyond = 45.0f;         // m: without one on the map the enemy spawn point lies this far behind the border
constexpr int   kMaxMonsters = 60;              // at most this many enemies at once (network, performance)

float areaRadius(const WorldSettings& s);       // radius of the player area around the world center (m), 0 = none
const char* matchPhaseName(PhaseKind phase);

// Where a match starts as long as its rules do not say otherwise ("Set start place"): at the first spawn point of the
// map, on a custom map without one in its middle, in a landscape from a seed 70 m north of its middle.
// (A player who owns a structure one starts at – StructureDef::spawn, a bed – starts there instead.)
Vec3 defaultStart(const World& world);
// Enemy spawn point number `round` (from 1): those of the map in turn, on a map without one behind the border of the
// player area, direction from seed and number, on dry ground
Vec3 enemySpawnFor(const World& world, uint32_t seed, int round);
// Is (x, z) in the player area? And the nearest point in it
bool insideArea(const WorldSettings& s, float x, float z);
void clampToArea(const WorldSettings& s, float& x, float& z);

// Solid, dry, not too steep ground without a tree inside the player area? Empty = yes, otherwise the reason
std::string groundProblem(const World& world, float x, float z);

// State of the match as the server sends it to everyone (MatchMsg)
struct MatchState {
    PhaseKind phase = PhaseKind::Setup;
    float        secondsLeft = -1;  // until the end of the phase, < 0 = no time limit
    float        spawnX = 0, spawnZ = 0; // enemy spawn point of the current wave, 0 0 = none
    bool         camp = false;      // a camp stands there during the attack (models appendCamp)
    uint8_t      enemiesLeft = 0;   // living and still coming enemies
    uint8_t      changes = 0;       // counts phase changes (the client reports them)
    uint32_t     pickupsTaken = 0;    // pickups of the map (scene/Scene.h): bit i = number i is currently gone
};

// --- Play style side view (rules/SideScroller.h): what the server additionally handles there ---
// Enemies patrol (back and forth, turning at edges and walls). If a player touches an enemy from above (falling, feet
// above its center), the enemy is defeated and the player bounces; otherwise the enemy hits them (damage of the
// template, knockback, briefly invulnerable afterwards). Pickups disappear on touch and come back after kPickupSeconds.
// (The goal of a level is a volume of its map: the rules hear "Player enters a volume".)
constexpr float kPickupSeconds = 20.0f;   // s until a pickup is back (kind 0, the jump spring)
constexpr float kPickupBoxSeconds = 5.0f; // s until an item box is back (kind 1: many players want one in a row)
constexpr float kPickupReach = 0.9f;      // m horizontally to the center (plus the body of a vehicle)
constexpr float kStompBounce = 0.8f;      // share of the jump speed after jumping on an enemy
constexpr float kTouchProtectSeconds = 1.2f; // s invulnerable after a hit by touch

// --- Enemies ---
// Enemy kind = number of the template in the project (logic/Project.h, at most 64: 6 bits in the network)
enum class MonsterKind : uint8_t {};

// The built-in looks of an enemy (property "look" of its template; the order is that of its options)
enum class EnemyLook : uint8_t {
    Figure = 0, // an upright, human-like figure (models/PlayerModel)
    Brute = 1,  // a stooped, gnarled creature with long arms, moss and antlers (models/MonsterModel)
};
constexpr int kEnemyLooks = 2;

// Look of an enemy kind (properties of the template; models/MonsterModel builds the model from it). Colors sRGB
// 0xRRGGBB
struct MonsterStyle {
    EnemyLook look = EnemyLook::Figure;
    float    scale = 1.0f;   // size: factor on the whole model (and on body radius and height)
    float    width = 1.0f;   // width: < 1 slim and wiry, > 1 bulky
    float    antlers = 1.0f; // brute: 0 = none, 1 = normal, 2 = sweeping
    float    stoop = 0.0f;   // figure: 0 = upright .. 1 = bent forwards, arms hanging in front
    uint32_t body = 0x4A3626;   // figure: clothes; brute: hide
    uint32_t growth = 0x4E6A2A; // brute: growth (moss on shoulders and head, beard)
    uint32_t skin = 0xC98F66;   // figure
    uint32_t hair = 0x2B1E16;   // figure
    uint32_t eyes = 0xF2B83E;   // eyes (brute: also the embers in its chest; they glow)
    bool     glowingEyes = false; // figure: its eyes glow
    // Custom model instead of a built-in look: .glb file in the project's "models" folder (empty = none).
    // modelIndex is set by the client once it has loaded the file (index for drawing, renderer/ModelData.h; -1 =
    // built-in)
    std::string model;
    int         modelIndex = -1;
    // Picture in a map in 2D (game/FlatView.h): an image file of the project (folder "images", PNG or a pixel picture
    // .pix with its frames); empty = the slime of the engine in the body color
    std::string picture;
};

// Values of an enemy kind, from the properties of its template (Project::monsterDefs). The server packs the templates
// for the clients (net/Content.h) – everyone computes with the same values
struct MonsterDef {
    std::string name = "Enemy";
    float       radius = 0.4f;       // m, body (collision, hits)
    float       height = 1.85f;      // m, for health bar and name tag
    float       swingSeconds = 2.0f; // s between two blows
    float       reach = 2.0f;        // m between the body centers from which it hits
    float       aggroRange = 9.0f;   // m: players this close divert it from its way
    bool        strikesSide = false; // map in 2D: winds up and strikes a player ahead (otherwise it hurts by touch only)
    MonsterStyle style;              // look (only the client draws)
};
// Blow of an enemy: it visibly winds up over its head and strikes from above forwards; the hit only lands when the hand
// is all the way in front (as with the axe). Until then you can dodge back or to the side – the direction of the blow
// is fixed when winding up. Server (hit) and model (animation) use the same time
constexpr float kMonsterStrikeAt = 0.95f; // s from the start of the wind-up to the hit

// --- Guards ---
// Enemies that the map puts at a spot (scene/Scene.h, AssetKind::Enemy): they guard their spot (as every enemy does
// that has no order – but these go back to it and recover there). If a player comes closer than the template's attention, they attack and chase that player while the player
// stays within kGuardLeash around their spot; afterwards they go back and recover there. Whoever hits them is chased
// twice as far (no risk-free back and forth at the border). They do not count towards the wave
// (MatchState::enemiesLeft) and stay over the rounds; the save state remembers the defeated ones (match.txt), a
// new match puts all of them back
constexpr int   kMaxGuards = 30;              // at most this many per map (room for the wave: kMaxMonsters)
constexpr float kGuardLeash = 30.0f;          // m around their spot
constexpr float kGuardRegenPerSecond = 0.1f;  // back at the spot: share of the full health per s

// What every client knows about an enemy (MonstersMsg)
struct MonsterView {
    uint16_t    id = 0;
    MonsterKind kind = MonsterKind{};
    Vec3        feet;
    float       yaw = 0;
    uint16_t    health = 0, maxHealth = 1;
    uint8_t     swings = 0;  // counts the blows (animation)
    bool        moving = false;
    bool        missed = false; // last blow missed (the arm then swings on through)
};
