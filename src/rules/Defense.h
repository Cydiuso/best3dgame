#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/PlayerMovement.h"
#include "world/WorldSettings.h"

class World;

// Game mode "defense" (docs/CONCEPT.md) – rules that server and game know the same way.
//
// A match consists of rounds. Before the first round (Setup) and between rounds (Prepare) the players gather and build;
// the first preparation has no time limit, the others last the configured time. If all players vote "ready", the attack
// begins immediately. In the attack (Attack) forest creatures march from a village beyond the border of the player area
// towards the nexus; the round ends when all are defeated or kAttackSeconds are over (the rest vanish). Afterwards
// everyone is healed. Whoever survives all rounds wins (Won); if the nexus falls, the match is lost (Lost).
//
// The server decides everything (ServerDefense.cpp); it sends the state as DefenseMsg and the enemies as MonstersMsg to
// everyone. The single-player game runs in this mode through a server inside the game (like "host game").
//
// The flow itself (phases, rounds, waves, reward, victory and defeat) is no longer here in C++ but a graph in the
// project (logic/Project.h, assets/projects/verteidigung) – what stays here are the building blocks the graph uses:
// nexus, beds, enemy village, player area. DefensePhase is the kind of a phase of the project (ModePhase::kind).

enum class DefensePhase : uint8_t { Setup = 0, Prepare = 1, Attack = 2, Won = 3, Lost = 4 };

constexpr int   kNexusHealth = 100;
constexpr float kNexusRadius = 1.3f;            // m, foot of the nexus (enemies strike from there)
constexpr float kAttackSeconds = 600.0f;        // an attack lasts at most this long
constexpr float kCorpseSeconds = 2.5f;           // a defeated enemy still lies there this long (death animation)
constexpr float kDefenseRespawnSeconds = 10.0f; // players come back after this many seconds
constexpr float kVillageBeyond = 45.0f;         // m: the enemy village lies this far behind the border
constexpr int   kMaxMonsters = 60;              // at most this many enemies at once (network, performance)

int   roundCount(const WorldSettings& s);       // 5, 10, 15, 20
float prepareSeconds(const WorldSettings& s);   // 120..300 s between two rounds
float areaRadius(const WorldSettings& s);       // radius of the player area around the world center (m)
const char* defensePhaseName(DefensePhase phase);

float difficultyFactor(const WorldSettings& s); // 0.75 / 1 / 1.3 / 1.6: factor on count, health, damage of the enemies

// Nexus at the start: where the map puts it (World::places), otherwise where the camp of the Hainbund stands in free
// play
Vec3 defaultNexus(const World& world);
// Enemy village of a round: one of the villages of the map (in turn), otherwise behind the border, direction from seed
// and round, on dry ground
Vec3 villageFor(const World& world, uint32_t seed, int round);
// Is (x, z) in the player area? And the nearest point in it
bool insideArea(const WorldSettings& s, float x, float z);
void clampToArea(const WorldSettings& s, float& x, float& z);

// --- Beds and moving the nexus ---
// Every player sets up a bed (spawn point at the start of every round and after death). Before the first round the
// faction may move the nexus once. Both spots are checked the same by the client (hint right away) and the server
// (decides).
constexpr float kBedDistance = 2.0f;   // m in front of the figure
constexpr float kBedSpacing = 1.6f;    // m distance to other beds
constexpr float kNexusFromEdge = 30.0f; // m: the nexus has to stay this far from the border
constexpr int   kMaxBeds = 32;

struct BedView {
    uint8_t owner = 255; // player ID, 255 = currently not here
    float   x = 0, z = 0, yaw = 0;
};

// May a bed stand here or the nexus go here? Empty = yes, otherwise the reason (for the UI)
std::string bedSpotProblem(const World& world, float x, float z, float nexusX, float nexusZ,
                           const std::vector<BedView>& beds, uint8_t self);
std::string nexusSpotProblem(const World& world, float x, float z, const std::vector<BedView>& beds);

// Direction of a bed as it arrives in the network (1/256 turn). The server computes collision and lying spot with this
// value – otherwise prediction and server would deviate slightly at beds
float bedYawStep(float yaw);

// --- Lying in bed ---
// Dimensions of the bed (assets/models/bed, origin bottom center, head end -z): frame 1.2 x 2.3 m with a straw
// mattress you can stand on, a higher board at the head end (the footboard is only 0.1 m higher than the mattress and
// does not count extra). The fallback model (appendBed) has other dimensions but the same collision
constexpr float kBedHalfWidth = 0.6f, kBedHalfLength = 1.15f; // m
constexpr float kBedTop = 0.55f;          // m above the lowest leg: top edge of the mattress
constexpr float kHeadboardTop = 1.0f;     // m, headboard
constexpr float kHeadboardDepth = 0.16f;  // m, thickness of the headboard (at the -kBedHalfLength end)
constexpr float kBedLegX = 0.52f, kBedLegZ = 1.07f; // m, center of the legs across and along
constexpr float kBedReach = 2.5f;         // m from the bed center: you have to be this close to lie down in it
constexpr float kRestFootEnd = 0.88f;     // m in front of the center (towards the foot end): the feet of the one lying there are here

// Ground under the bed: the lowest spot under the center and legs (kBedLegX, kBedLegZ) – so no leg floats on a slope.
// Applies to picture, collision and lying spot
float bedGroundHeight(const World& world, float x, float z, float yaw);
// Collision of a bed for simulatePlayer (frame, headboard)
void appendBedColliders(const World& world, const BedView& bed, std::vector<TurnedBox>& out);
// State of the figure lying in this bed (feet at the foot end on the mattress, facing like the bed)
PlayerState restingState(const World& world, const BedView& bed, const PlayerState& before);

// A match without the building block "nexus" (rules/PlayStyle.h kFeatureNexus): the rules that keep a distance to the
// nexus (bedSpotProblem, placementProblem) get this place far outside the world instead
constexpr float kNoNexusAt = 1e9f;

// State of the match as the server sends it to everyone (DefenseMsg)
struct DefenseState {
    DefensePhase phase = DefensePhase::Setup;
    uint8_t      round = 1;         // current or next round (from 1)
    uint8_t      rounds = 10;       // rounds of the match
    float        secondsLeft = -1;  // until the end of the phase, < 0 = no time limit
    uint16_t     nexusHealth = kNexusHealth;
    float        nexusX = 0, nexusZ = 0;
    float        villageX = 0, villageZ = 0; // village of the current round (only during the attack)
    uint8_t      enemiesLeft = 0;   // living and still coming enemies
    uint8_t      ready = 0, voters = 0; // ready votes / players
    uint8_t      changes = 0;       // counts phase changes (the client reports them)
    bool         nexusMovable = true; // before the first round and not yet moved
    uint32_t     pickupsTaken = 0;    // pickups of the map (scene/Scene.h): bit i = number i is currently gone
};

// --- Play style side view (rules/SideScroller.h): what the server additionally handles there ---
// Enemies patrol (back and forth, turning at edges and walls). If a player touches an enemy from above (falling, feet
// above its center), the enemy is defeated and the player bounces; otherwise the enemy hits them (damage of the
// template, knockback, briefly invulnerable afterwards). Pickups disappear on touch and come back after kPickupSeconds.
// The nexus is the goal of the level
constexpr float kPickupSeconds = 20.0f;   // s until a pickup is back (kind 0, the jump spring)
constexpr float kPickupBoxSeconds = 5.0f; // s until an item box is back (kind 1: many players want one in a row)
constexpr float kPickupReach = 0.9f;      // m horizontally to the center (plus the body of a vehicle)
constexpr float kStompBounce = 0.8f;      // share of the jump speed after jumping on an enemy
constexpr float kTouchProtectSeconds = 1.2f; // s invulnerable after a hit by touch
constexpr float kGoalReach = 2.0f;        // m horizontally to the nexus: goal reached

// --- Enemies ---
// Enemy kind = number of the template in the project (logic/Project.h, at most 64: 6 bits in the network). For now the
// model is the forest creature made of roots, bark and moss for all
enum class MonsterKind : uint8_t { Treant = 0 };

// Look of an enemy kind (properties of the template; models/MonsterModel builds the model from it). Colors sRGB
// 0xRRGGBB. The defaults give the forest creature
struct MonsterStyle {
    float    scale = 1.0f;   // size: factor on the whole model (and on body radius and height)
    float    width = 1.0f;   // width: < 1 slim and wiry, > 1 bulky
    float    antlers = 1.0f; // antlers: 0 = none, 1 = normal, 2 = sweeping
    uint32_t body = 0x4A3626;   // body (bark)
    uint32_t growth = 0x4E6A2A; // growth (moss on shoulders and head, beard)
    uint32_t eyes = 0xF2B83E;   // eyes and embers in the chest (glows)
    // Custom model instead of the forest creature: .glb file in the project's "models" folder (empty = none).
    // modelIndex is set by the client once it has loaded the file (index for drawing, renderer/ModelData.h; -1 =
    // built-in)
    std::string model;
    int         modelIndex = -1;
};

// Values of an enemy kind, from the properties of its template (Project::monsterDefs). The server packs the templates
// for the clients (net/Content.h) – everyone computes with the same values
struct MonsterDef {
    std::string name = "Forest creature";
    float       radius = 0.45f;      // m, body (collision, hits)
    float       height = 2.1f;       // m, for health bar and name tag
    float       swingSeconds = 2.0f; // s between two blows
    float       reach = 2.0f;        // m between the body centers from which it hits
    float       aggroRange = 9.0f;   // m: players this close divert it from the nexus
    MonsterStyle style;              // look (only the client draws)
};
// Blow of an enemy: it visibly winds up over its head and strikes from above forwards; the hit only lands when the hand
// is all the way in front (as with the axe). Until then you can dodge back or to the side – the direction of the blow
// is fixed when winding up. Server (hit) and model (animation) use the same time
constexpr float kMonsterStrikeAt = 0.95f; // s from the start of the wind-up to the hit

// --- Guards ---
// Enemies that the map puts at a spot (scene/Scene.h, AssetKind::Enemy): they do not march to the nexus but guard their
// spot. If a player comes closer than the template's attention, they attack and chase that player while the player
// stays within kGuardLeash around their spot; afterwards they go back and recover there. Whoever hits them is chased
// twice as far (no risk-free back and forth at the border). They do not count towards the wave
// (DefenseState::enemiesLeft) and stay over the rounds; the save state remembers the defeated ones (defense.txt), a
// new match puts all of them back
constexpr int   kMaxGuards = 30;              // at most this many per map (room for the wave: kMaxMonsters)
constexpr float kGuardLeash = 30.0f;          // m around their spot
constexpr float kGuardRegenPerSecond = 0.1f;  // back at the spot: share of the full health per s

// What every client knows about an enemy (MonstersMsg)
struct MonsterView {
    uint16_t    id = 0;
    MonsterKind kind = MonsterKind::Treant;
    Vec3        feet;
    float       yaw = 0;
    uint16_t    health = 0, maxHealth = 1;
    uint8_t     swings = 0;  // counts the blows (animation)
    bool        moving = false;
    bool        missed = false; // last blow missed (the arm then swings on through)
};
