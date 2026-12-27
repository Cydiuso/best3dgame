#pragma once

#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "rules/Combat.h"
#include "rules/Race.h"
#include "math/Math.h"

class World;
struct SideRules;
class PixelGround;

// Movement of the player figure as a deterministic function of state + input.
// Client (prediction) and server (authority) run exactly the same code with a fixed time step, so both results match
// and the client only rarely has to be corrected.

constexpr int   kTickRate = 60;                    // simulation steps per second
constexpr float kTickDt = 1.0f / (float)kTickRate; // s
constexpr float kPlayerEyeHeight = 1.7f;           // m, neutral figure; per race RaceDef::eyeHeight
constexpr float kPlayerMaxPitch = 1.55f;           // just below 90°
constexpr int   kCharacterMemory = 4;              // PlayerState::memory: variables of a character graph

// Stamina in tenths of a point (1000 = 100.0): whole numbers, so server and prediction compute bit-exactly the same.
// Sprinting and jumping cost stamina, otherwise it comes back by itself. How much of it there is and what that costs
// says the character (rules/Combat.h VitalRules)
constexpr uint16_t kFullStamina = 0xFFFF; // PlayerState::stamina of a fresh figure: the next step makes it the most
int staminaCapacity(const VitalRules& vitals);                  // tenths
int staminaTenths(uint16_t stamina, const VitalRules& vitals); // PlayerState::stamina as what the figure has

// Lying figure (in bed, PlayerState::lying) for the picture and the camera: body axis this far above the feet (m), the
// upper body raised by this much (radians) – the head lies on the pillow instead of in it
constexpr float kLyingLift = 0.08f;
constexpr float kLyingTilt = 0.1f;

// Keys of a simulation step
enum PlayerButton : uint8_t {
    kButtonForward = 1 << 0,
    kButtonBack    = 1 << 1,
    kButtonLeft    = 1 << 2,
    kButtonRight   = 1 << 3,
    kButtonSprint  = 1 << 4,
    kButtonJump    = 1 << 5, // when flying: rise
    kButtonFly     = 1 << 6, // debug F4: fly (noclip) – freely in the view direction, without gravity and collision
    kButtonDown    = 1 << 7, // when flying: sink
};

// Actions of a character that are held: a bit each, its index in CharacterStyle::actions
using ActionBits = uint32_t;

// What the graph of a character rune may change about one simulation step (rules/CharacterGraph.h)
struct StepTuning {
    float speed = 1.0f;   // factor on the walking speed
    float jump = 1.0f;    // factor on the height of a jump that starts in this step
    float gravity = 1.0f; // factor on the gravity
    float jumpNow = 0.0f; // > 0: take off in this step, also in the air (factor on the height)
};
struct PlayerState;
struct PlayerCommand;
struct DriveRules;
// The graph of the player's character: runs at the start of every step (server and prediction, the same code and state)
class MoveScript {
public:
    virtual ~MoveScript() = default;
    virtual void step(PlayerState& state, const PlayerCommand& command, StepTuning& tuning, float dt) = 0;
};

// Moving obstacles of a simulation step (in addition to the terrain and tree trunks of the world).
// Server and prediction must pass the same ones, otherwise the prediction deviates: the server takes the current
// positions, the client the displayed ones – so there can be small corrections at other figures.
constexpr float kStepUp = 0.4f;       // m: edges this high are walked onto (steps, trunks; higher: jump) - the standard
constexpr float kPlayerRadius = 0.35f; // m, collision radius of a figure (player, NPC)

struct LogCollider {        // lying (or obliquely lying) tree trunk or its crown as a capsule
    Vec3  a, b;             // center line (m)
    float radius;           // m
    bool  walkable = true;  // trunk: step over low ones, walk on top. Crown (false): branches, you cannot get through
};
// Something in the 2 m grid that stops the movement – a structure there (rules/Structure.h: a wall, a door, a
// palisade) or a block of a map: axis-aligned box, because it is only rotated in 90° steps
struct BoxCollider {
    float    minX, minZ, maxX, maxZ; // m
    float    bottom, top;            // m
    bool     door = false;           // players walk through, enemies do not
    uint16_t structure = 0;          // structure the box belongs to (enemies in whose way it stands attack it)
    Vec3     velocity{};             // m/s: a block the logic moves (scene/LiveObjects.h) carries who stands on it
};

// A structure that stands free (rules/Structure.h, e.g. a bed): box rotated arbitrarily about the vertical axis. Stops
// the movement; you can stand on top (jump up – higher than a step)
struct TurnedBox {
    float x = 0, z = 0;                // center (m)
    float halfWidth = 0, halfLength = 0; // half extent across (local x) and along (local z), m
    float yaw = 0;                     // rotation like the view direction (local -z points there), radians
    float bottom = 0, top = 0;         // m
};

// Shape of a map (scene/Scene.h, assets "shape.*"): a box rotated about the vertical axis whose top face may slant –
// it has its own height at each of the four corners (ramp, wedge; stairs are one box per step) – or a sphere. Stops
// players; low edges (up to kStepUp) and gentle slopes are walked onto, you can stand on top
struct ShapeCollider {
    float x = 0, z = 0;                  // center of the footprint (m)
    float halfWidth = 0, halfLength = 0; // half extent along local x and local z (m)
    float yaw = 0;                       // rotation like TurnedBox (local -z = front), radians
    float bottom = 0;                    // m
    // Top face at the corners (-x,-z), (+x,-z), (+x,+z), (-x,+z) in m: two triangles 0-1-2 and 0-2-3 (the editor draws
    // the same ones, game/SceneObjects)
    float top[4] = {};
    float radius = 0;                    // > 0: a sphere of this radius around (x, bottom + radius, z) instead of the box
    Vec3  velocity{};                    // m/s: a shape the logic moves (scene/LiveObjects.h) carries who stands on it
};
// Height of the top face at the local point (lx, lz) – the same two triangles as ShapeCollider::top
float shapeTopAt(const ShapeCollider& shape, float lx, float lz);

// A piece of road (scene/Scene.h SceneRoad): from a to b with half the width of its surface. Driving off every road is
// slower (DriveRules::offroad); a map without roads is all road
// A raised road (a point of it above the ground: ramp, bridge) carries what is on it – you drive and walk on its
// surface – and has rails at its edges from kRoadRailFrom; below it is a dam you cannot pass, except where a lower road
// runs beneath it (there it is a bridge: the opening is that road's width + kRoadUnderpassMargin)
constexpr float kRoadRailFrom = 0.8f;        // m above the ground: from here the deck has rails
constexpr float kRoadUnderpassMargin = 1.0f; // m beside a lower road that stay free under a bridge
constexpr float kRoadUnderpassDepth = 2.5f;  // m: a road counts as running beneath when it lies at least this much lower
struct RoadSegment {
    float ax = 0, az = 0, bx = 0, bz = 0; // m
    float halfWidth = 0;                  // m
    float ay = 0, by = 0;                 // m: height of the surface at a and b
    float raisedA = 0, raisedB = 0;       // m above the ground at a and b (0 = lies on the ground)
    // The pieces of one road follow each other in the list, in its direction
    float    along = 0;                   // m along its road at a
    float    roadLength = 0;              // m: the whole road
    uint16_t road = 0;                    // which road of the map
    bool     closed = false;              // its last piece leads back to its first
};
// Where a spot lies relative to one pass of a road: the nearest point of its center line. A road can pass a spot
// several times (a crossing, a bridge over itself, two roads): each pass is asked on its own, so the height of the
// surface and the distance across come from the right one. Measured along the whole pass – never against the piece
// ahead or behind, whose surface lies higher or lower on a ramp
struct RoadSpot {
    const RoadSegment* piece = nullptr; // the piece with the nearest point
    float t = 0;                        // share from its a to its b
    float ex = 0, ez = 0, dist = 0;     // from that point to the spot, horizontally (m)
    float surface = 0, raised = 0;      // height of the surface there, and how far above the ground it is (m)
    float along() const { return piece->along + t * std::hypot(piece->bx - piece->ax, piece->bz - piece->az); }
};
// The passes of roads within their half width + extra of the spot (at most max; returns how many)
constexpr int kMaxRoadSpots = 6;
int roadSpots(std::span<const RoadSegment> roads, const Vec3& feet, float extra, RoadSpot* out, int max = kMaxRoadSpots);

// The outline of a vehicle for collisions, seen from above: a box along its heading with rounded corners. Its rules
// name half its width (DriveRules::bodyRadius) and its length (bodyLength; not longer than wide: a circle)
constexpr float kVehicleCorner = 0.45f; // m: rounding of the corners (at most half the width)
struct VehicleOutline {
    float x = 0, z = 0;                  // m: the middle
    float fx = 0, fz = -1;               // forward (unit vector; right of it is (-fz, fx))
    float halfWidth = 0, halfLength = 0; // m: of the inner box – the outline lies `corner` around it
    float corner = 1.0f;                 // m
};
VehicleOutline vehicleOutline(const Vec3& feet, float yaw, float radius, float length);
// How far the spot (x, z) is outside the outline (m; negative: this deep inside) and, if asked for, the direction
// from the outline to the spot (inside: out through the nearest side)
float outlineDistance(const VehicleOutline& outline, float x, float z, float* nx = nullptr, float* nz = nullptr);
// Whether two outlines overlap: then (nx, nz) points from b to a, and a is free after moving depth m along it
bool outlinesOverlap(const VehicleOutline& a, const VehicleOutline& b, float& nx, float& nz, float& depth);

// Another vehicle (movement Drive) in the way: its outline, which can be shoved. A vehicle that drives into it gives
// it a share of its motion (by mass) and loses that share itself; figures on foot only cannot pass through it
struct VehicleBody {
    Vec3    feet;           // m
    float   yaw = 0;        // radians: its heading
    float   radius = 1.0f;  // m: half its width (DriveRules::bodyRadius)
    float   length = 0;     // m (DriveRules::bodyLength)
    VehicleOutline outline() const { return vehicleOutline(feet, yaw, radius, length); }
    float   mass = 1.0f;    // DriveRules::mass
    float   vx = 0, vz = 0; // motion in the world, m/s
    uint8_t id = 0;         // who it is (server: number of the client) – VehicleHit names it
};
// A shove a vehicle gave another in a step: the change of the other's motion in the world (m/s). Only the server
// collects them (MoveObstacles::hits) and applies them to the other – the prediction of the shoving one already
// computes its own share, the shoved one gets it with the next snapshot (and glides there)
struct VehicleHit {
    uint8_t id = 0;
    float   dvx = 0, dvz = 0;
};
// The motion of a state in the world (m/s) and back: velForward/velRight are along and across the yaw
Vec3 worldVelocity(const PlayerState& state);
void addWorldVelocity(PlayerState& state, float dvx, float dvz);

// How a figure of a character walks in 3D beyond the factors on speed, jump and stamina (rules/PlayStyle.h
// CharacterStyle::walk, lines "rule KEY VALUE" of its rune, table walkFields)
struct WalkRules {
    float sprint = 1.0f;       // factor on the sprinting speed (1 = 1.8 times walking)
    float swim = 1.0f;         // factor on the swimming speed, fast and slow
    float wading = 0.5f;       // factor on walking and sprinting in shallow water
    float acceleration = 1.0f; // factor on how fast the wanted speed is reached and lost (little = as on ice)
    float gravity = 1.0f;      // factor on the fall; a jump stays as high and gets shorter with more of it
    float stepUp = kStepUp;    // m: edges this high are walked onto
    bool operator==(const WalkRules&) const = default;
};
inline const WalkRules kPlainWalk{}; // of figures without a character (enemies)

struct MoveObstacles {
    std::span<const Vec3>        players; // feet of other figures (figures do not push through each other)
    std::span<const VehicleBody> vehicles; // other vehicles (larger, can be shoved: driveStep)
    std::vector<VehicleHit>*     hits = nullptr; // server: collects the shoves of this step (nullptr = not needed)
    std::span<const Vec3>        crowd;   // feet of further figures with their own distance (enemies among themselves, wider)
    float crowdDistance = 0.0f;           // m between the centers to the crowd
    std::span<const LogCollider> logs;    // felled trunks: block, low ones can be stepped over,
                                          // you can stand on all of them
    std::span<const BoxCollider> boxes;   // structures in the grid (walls, doors, palisades) and blocks of the map
    std::span<const uint8_t>     felled;  // per tree 1 = felled (Felling::felledFlags): only the stump blocks
    std::span<const TurnedBox>   furniture; // structures that stand free (only for players; enemies walk through, their pathfinder does not know them)
    std::span<const ShapeCollider> shapes;  // shapes of the map with collision (only for players, like the beds)
    // Side view only: tops you land on from above and stand on, but run through from the side (the crates of a map in
    // 2D: running into one shoves it, world/PropPhysics standTops). They move, so landing forgives kPlatformSnap
    std::span<const BoxCollider> platforms;
    // Side view only: the ground of pixels of a map in 2D (Scene::ground, with what was carved; nullptr = none)
    const PixelGround* ground = nullptr;
    bool throughDoors = true;             // doors let through (players yes, enemies no)
    bool roamFree = false;                // may leave the player area (enemies in a match)
    float speedFactor = 1.0f;             // factor on the speed (enemies: leisurely in the first rounds)
    float jumpFactor = 1.0f;              // factor on the jump height (free movement: character of the player)
    float staminaFactor = 1.0f;           // factor on what sprinting and jumping cost (character; 0 = endless stamina)
    const VitalRules* vitals = nullptr;   // stamina of the character (rules/Combat.h); nullptr = the standard
    const WalkRules* walk = nullptr;      // free movement of the character; nullptr = the standard
    // Play style side view (rules/SideScroller.h): set = jump-and-run movement in the plane z = laneZ, the boxes are
    // then blocks you stand on; other figures do not push (you jump on enemies)
    const SideRules* side = nullptr;
    // Movement "Drive" (rules/PlayStyle.h): set = the figure is a vehicle; roads of the map (empty: all is road)
    const DriveRules* drive = nullptr;
    std::span<const RoadSegment> roads;
    // Graph of the player's character (nullptr = none; enemies and the NPC have none)
    MoveScript* script = nullptr;
};

// How far along the segment from a to b (0..1) it first meets a box, a shape or a structure that stands free - where a
// camera behind the figure has to stop in a room, where the light of a lamp lands. 1 = nothing in between. Shapes count
// as boxes up to their highest corner; trees, trunks and figures do not count
float firstObstacleAlong(const MoveObstacles& obstacles, const Vec3& a, const Vec3& b);


// Input for exactly one simulation step (kTickDt)
struct PlayerCommand {
    uint32_t sequence = 0; // sequential per connection, 0 = invalid
    float    yaw = 0, pitch = 0;
    uint8_t  buttons = 0;
    ActionBits actions = 0; // actions of the character held in this step (bit = index in CharacterStyle::actions)
    // A vehicle: where the steering should go, -kFullSteer .. kFullSteer, instead of where the steering keys point
    // (kKeySteer = by the keys). Keys only reach full or none, so holding a bend between them means switching to and
    // fro; the computer players (server only, rules/DriveAi) give the steering they want here. Not sent over the
    // network: players steer by their keys
    int16_t  steer = kKeySteer;
    static constexpr int16_t kKeySteer = INT16_MIN;
};

constexpr int kFullSteer = 120; // PlayerState::steer at full steering (a whole number per step: no rounding drift)

struct PlayerState {
    Vec3  feet;                // position of the feet
    float yaw = 0, pitch = 0;  // view direction (radians)
    float velForward = 0, velRight = 0, velY = 0;
    bool  onGround = true;
    uint16_t stamina = kFullStamina; // tenths of a point
    // Lies in a structure one can rest in (rules/Structure.h, a bed): only the server decides (action LieDown), then
    // the figure lies still, yaw is the direction of the structure (head end), feet the foot point on top of it.
    // Walking or jumping: get up, next to it
    bool  lying = false;
    // Side view (rules/SideScroller.h): counters in ticks for the jump leniency, flags and powers.
    // Part of the state, so prediction and server compute exactly the same (go with the snapshot)
    uint8_t airTicks = 0;      // ticks since the last ground contact (coyote time), 255 = longer
    uint8_t jumpBuffer = 255;  // ticks since pressing "jump" (jump buffer), 255 = none open
    uint8_t sideFlags = 0;     // SideFlag
    uint8_t powers = 0;        // SidePower – granted by the server (logic)
    uint8_t figure = 255;      // the look (SideScroller.h kSideFigures, a vehicle; 255 = none, then like the race)
    uint8_t pick = 255;        // the figure chosen: its place among the figures of the project (FigureDef; 255 = none)
    // A vehicle (movement Drive): where its steering stands, -kFullSteer (left) .. kFullSteer (right). Moves towards
    // the keys over DriveRules::steerIn/steerOut; whole numbers, so server and prediction compute exactly the same
    int8_t  steer = 0;
    // How the player plays (rules/PlayStyle.h): number of the character and of the camera among the PlayStyles of the
    // match (0 = the default). Only the server changes them (logic); the movement depends on the character
    uint8_t character = 0, camera = 0;
    // Graph of the character rune: its variables (the first kCharacterMemory numbers of the rune) and the actions held
    // in the last step (a new press = held now and not then). Part of the state like the counters above
    float   memory[4] = {};
    ActionBits actionsHeld = 0;

    float horizontalSpeed() const;
};

enum SideFlag : uint8_t {
    kSideJumpHeld  = 1 << 0, // "jump" was pressed in the last tick (detects the new press)
    kSideRising    = 1 << 1, // rising from a jump: releasing the key cuts the rise
    kSideAirJumped = 1 << 2, // the second jump in the air is used up (kPowerDoubleJump)
    kSideCrouched  = 1 << 3, // crouches: the body is SideRules::crouchHeight high (it stays down under a low ceiling)
    kSideBurst     = 1 << 4, // defeated by falling apart (node "Defeat player", Burst): a map in 2D draws the figure
                             // bursting into pieces and blood instead of its state "defeat" (until it comes back)
};

constexpr float kFigureHeight = 1.8f; // m: a standing figure (collisions in the side view, enemies, pickups)
// m: how high the body of a figure in the side view is now - lower while it crouches
float sideBodyHeight(const PlayerState& s, const SideRules& rules);

// Height a figure with its feet here stands on: the terrain, or what carries it there – a raised road, a shape, a
// trunk – if it is no more than a step below it (the same the movement uses; for the picture: a vehicle leans by the
// heights below its wheels)
float standingHeight(const World& world, const Vec3& feet, const MoveObstacles& obstacles);

// Stands on the terrain at (x, z)
PlayerState spawnPlayerState(const World& world, float x, float z, float yaw, float pitch = 0);

// Is the figure swimming right now (water at this spot deeper than chest height, feet below it)? From position and
// world, so the same on every client (animation, sound) – no field of its own in the network
bool isSwimming(const PlayerState& state, const World& world, Race race);

// Get up from bed: next to the bed (from obstacles.furniture), on the side viewYaw looks towards. simulatePlayer does
// it itself as soon as you walk; the server too if you get hit or the bed is moved
void standUpFromBed(PlayerState& state, float viewYaw, const World& world, const MoveObstacles& obstacles);

// One step: take over the mouse look, walk/sprint, jump, gravity, collision with trees.
// race determines speed and jump power (RaceDef) – server and prediction must pass the same race.
void simulatePlayer(PlayerState& state, const PlayerCommand& command, const World& world, Race race,
                    const MoveObstacles& obstacles = {}, float dt = kTickDt);
