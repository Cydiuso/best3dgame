#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/Equipment.h"      // Ingredient
#include "rules/PlayerMovement.h" // BoxCollider, TurnedBox, PlayerState

class Terrain;
class World;

// Structures: things that stand in a match – what the rules place, what players build and what enemies can be sent to
// attack. A structure comes from a template of the project with the base type "structure" (logic/Project.h); the
// template says everything about it: health, foot, look, whether it stands free or in the 2 m grid (a cell or an edge
// of it: floors, walls), its collision box, whether players can place it and what that costs, how many there may be,
// whether its owner starts at it and whether one can lie in it. It gets into the match by a rule ("Place structure"),
// by the map (scene asset "structure", scene/Scene.h) or by a player (build mode of the game, or the node "Player
// places a structure"). The rules know a structure by its name (those players build have none).
// Nothing follows from a hit by itself: the rules hear "Structure is hit" and "Structure is destroyed" and decide.
// What enemies are to attack, walls, beds and the buildings of a strategy game are all structures.
//
// The server decides (ServerStructures.cpp) and sends all of them as StructuresMsg on every change; the clients draw
// them from the template, which they have from the content of the server (net/Content.h). Collision (simulatePlayer)
// and the check of a spot are computed the same by server and client.
constexpr float kGridSize = 2.0f;        // m per cell of the grid
constexpr int   kMaxStructures = 640;    // per match (network: parts of kStructuresPerMsg; paths of the enemies)
constexpr float kBuildReach = 6.0f;      // m: placing and tearing down happens this close to the figure
constexpr float kPlaceDistance = 2.0f;   // m in front of the figure a structure that stands free is placed
constexpr float kGridDistance = 3.0f;    // m in front of the figure one in the grid is placed (then snapped)
constexpr float kRestReach = 2.5f;       // m from its center: this close you can lie down in one
constexpr float kStationReach = 4.0f;    // m: this close a structure serves as a station (a workbench)

// Where a structure stands: anywhere, facing any direction – or snapped into the grid, on a cell or on an edge between
// two cells, turned in steps of 90°
enum class StructureGrid : uint8_t { Free = 0, Cell = 1, Edge = 2 };
// Its built-in model (a custom .glb replaces it): models/StructureModels
enum class StructureLook : uint8_t {
    Crystal = 0,   // a crystal on a stone base (it turns red when badly damaged)
    Floor = 1,     // wooden planks
    WoodWall = 2,  // vertical logs with crossbeams
    StoneWall = 3, // offset blocks
    Door = 4,      // a plank door in a frame
    Palisade = 5,  // pointed stakes
    Workbench = 6,
    Bed = 7,       // blanket in the color of its owner
};
constexpr int kStructureLooks = 8;

// Values of a template of the base type "structure" (Project::structureDefs; index = number of the template, the
// same as for MonsterDef – a template of another base type has structure = false there)
struct StructureDef {
    std::string name;
    bool        structure = false;  // the template is one of the base type "structure"
    int         health = 100;       // 0 = cannot be hurt (enemies with the order to attack it only gather at it)
    float       radius = 1.3f;      // m, its foot: enemies strike from its edge, nothing else is placed inside
    float       height = 3.2f;      // m, where its health bar floats
    float       scale = 1.0f;       // look: factor on the model
    uint32_t    glow = 0x6FD3FF;    // look: color of the crystal of the built-in model (sRGB 0xRRGGBB)
    StructureLook look = StructureLook::Crystal;
    // Custom model instead of the built-in one: .glb in the project's "models" folder.
    // modelIndex is set by the client once it has loaded the file (renderer/ModelData.h; -1 = built-in)
    std::string model;
    int         modelIndex = -1;
    StructureGrid grid = StructureGrid::Free;
    // Collision: a box of this size around its center (width across, depth along its direction; an edge: width along
    // the edge), height above the ground – 0 = none, figures walk through it. In the grid it stops everyone and the
    // enemies find their way around it (or break through, rules/Pathing.h); one that stands free only stops players,
    // who can also stand on it
    float       boxWidth = 0, boxDepth = 0, boxHeight = 0; // m
    bool        door = false;       // players walk through its box, enemies do not
    // Players place it themselves (build mode): what it costs, and which share of it comes back when it is torn down
    bool        placeable = false;
    std::array<Ingredient, 2> cost{};
    float       refund = 0.5f;      // 0..1
    int         limit = 0;          // at most this many in a match (0 = any number)
    int         perPlayer = 0;      // at most this many per player (0 = any number); one more replaces the oldest
    bool        spawn = false;      // its owner starts at it (new round, revival)
    float       rest = 0;           // health per second for who lies in it; 0 = nobody can lie in it
    std::string station;            // what it serves as while a player stands near it (e.g. "workbench"); empty = nothing

    bool hasBox() const { return boxHeight > 0 && boxWidth > 0 && boxDepth > 0; }
    bool inGrid() const { return grid != StructureGrid::Free; }
    int  givesBack(const Ingredient& in) const { return (int)std::floor((float)in.count * refund + 0.001f); } // (whole pieces)
};
// Key of a built-in look, as in the files (templates: "property look wood_wall")
const char* structureLookKey(StructureLook look);
// The template of this number (a plain one if it does not exist)
const StructureDef& structureDef(std::span<const StructureDef> defs, int kind);

// What every client knows about a structure (StructuresMsg)
struct StructureView {
    uint16_t id = 0;
    uint8_t  kind = 0;          // number of its template
    Vec3     position;          // foot point (m; y as the server has it: terrain, or what it stands on). In the grid:
                                // the center of its cell or edge on the terrain
    float    yaw = 0;           // radians (in the network: whole 1/256 turns – structureYawStep)
    int16_t  i = 0, j = 0;      // in the grid: its cell (x = i * kGridSize .. + kGridSize, z likewise) or the edge at
    uint8_t  dir = 0;           // its border – edge: 0 = along x (at z = j * kGridSize), 1 = along z; cell: quarter turns
    uint16_t health = 0, maxHealth = 0; // maxHealth 0 = cannot be hurt (the client takes it from the template)
    uint8_t  owner = 255;       // player it belongs to (who placed one that is limited per player); 255 = nobody here
    bool     grid = false;      // it stands in the grid (its template says so; the network needs it without the template)
};

// Direction of a structure as it arrives in the network (1/256 turn). The server computes collision and lying spot
// with this value – otherwise prediction and server would deviate slightly
float structureYawStep(float yaw);

// --- In the grid ---
// Center of the cell or edge on the terrain
Vec3 gridCenter(const StructureDef& def, int i, int j, int dir, const Terrain& terrain);
// Lowest and highest point of the terrain below it (walls reach down on sloped ground)
void gridBase(const StructureDef& def, int i, int j, int dir, const Terrain& terrain, float& low, float& high);
// The cell or edge a structure at this spot with this direction snaps to (as when a map places one)
void gridSpot(const StructureDef& def, float x, float z, float yaw, int& i, int& j, int& dir);
// Puts the structure into the grid at (x, z) – or, one that stands free, there with this direction; fills position,
// yaw, i, j, dir
void setStructureSpot(StructureView& s, const StructureDef& def, float x, float z, float yaw, const Terrain& terrain);

// --- Collision ---
// Ground under a structure that stands free: the lowest spot under its center and the corners of its box – so no leg
// floats on a slope. Applies to picture, collision and lying spot
float structureGround(const Terrain& terrain, const StructureDef& def, float x, float z, float yaw);
// The colliders of the structures: boxes of those in the grid (everyone), turned boxes of those that stand free (only
// players). BoxCollider::structure names the structure
void appendStructureColliders(std::span<const StructureView> structures, std::span<const StructureDef> defs,
                              const World& world, std::vector<BoxCollider>& boxes, std::vector<TurnedBox>& furniture);
// Is a box between from and to (horizontally)? Then no blow passes through – neither enemy nor player
bool attackBlocked(std::span<const BoxCollider> boxes, const Vec3& from, const Vec3& to);

// --- Placing ---
// The structure of this template at the spot a figure looks at: in the grid kGridDistance in front of the feet,
// snapped; free kPlaceDistance in front, facing like the view. rotation 0..3: quarter turns (the key "turn")
StructureView structureInFront(const StructureDef& def, int kind, const Vec3& feet, float yaw, int rotation,
                               const Terrain& terrain);
// The structure of this owner one more of this template would replace (StructureDef::perPlayer reached): the oldest;
// -1 = none
int replacedStructure(std::span<const StructureView> structures, const StructureDef& def, int kind, uint8_t owner);
// May it stand there? Empty = yes, otherwise the reason (English, core/Text.h trKey): solid, dry, not too steep ground
// inside the player area, no tree, nothing else there, not too many, nobody in the way. people: feet of all figures
// (do not wall anyone in); ignore: id of a structure that does not count (the one that moves or gets replaced)
std::string structureSpotProblem(const World& world, std::span<const StructureView> structures,
                                 std::span<const StructureDef> defs, const StructureView& candidate,
                                 std::span<const Vec3> people, uint16_t ignore = 0);
// Structure a player may tear down that the figure looks at within reach (one players place); -1 if none
int findStructure(std::span<const StructureView> structures, std::span<const StructureDef> defs, const Vec3& feet,
                  float yaw);

// --- Lying in one (StructureDef::rest) ---
// State of the figure lying in this structure: on top of its box, feet towards its foot end, facing like it
PlayerState restingState(const World& world, const StructureDef& def, const StructureView& s, const PlayerState& before);
// Where its owner starts: next to it, outside its collision (x, z; the view like the structure)
Vec3 spawnBeside(const StructureDef& def, const StructureView& s);
// Does a structure that serves as this station stand within kStationReach of the feet?
bool nearStation(std::span<const StructureView> structures, std::span<const StructureDef> defs, const Vec3& feet,
                 std::string_view station);
