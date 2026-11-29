#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "math/Math.h"
#include "rules/Race.h"

class Terrain;
struct BoxCollider;

// Play style "side view" (jump-and-run as in old 2D games): the figures only move in a vertical plane (x to the right,
// y up, z fixed = laneZ), the camera looks from the side. A character rune chooses it (rules/PlayStyle.h
// CharacterStyle); server and clients compute with the same rules (simulatePlayer gets them via MoveObstacles::side),
// the clients download them with the content from the server (net/Content.h).
//
// The movement follows what has proven itself in good 2D platformers (among others Maddy Thorson, "Celeste &
// Forgiveness"; GMTK "Platformer Toolkit"):
// - Speed: very short acceleration on the ground (almost immediately full speed, fast braking and turning), somewhat
// more sluggish in the air – you steer during the jump too.
// - Jump from height and duration to the apex (gravity and initial velocity follow from them), not the other way round:
// so you set what the level needs.
// - Variable jump height: releasing the key cuts the rise (short tap = small hop).
// - Half gravity at the apex while the key is held (more time to aim), afterwards you fall faster than you rose
// (fallGravity) – the jump feels snappy instead of floaty. Fall limit against tunneling.
// - Leniency: "coyote time" (shortly after the edge you may still jump), jump buffer (pressed shortly before landing =
// jump on landing), corner correction (whoever grazes a corner with the head is pushed past it; whoever just misses an
// edge is lifted up).
struct SideRules {
    float laneZ = 0.0f;           // m: plane in which the game is played
    float runSpeed = 7.5f;        // m/s
    float groundAccel = 70.0f;    // m/s² on the ground (full speed after ~0.1 s)
    float groundBrake = 90.0f;    // m/s² when releasing or turning
    float airControl = 0.65f;     // share of it in the air
    float jumpHeight = 3.1f;      // m with the key held (one 2 m block with room to spare, two not)
    float jumpSeconds = 0.36f;    // s to the apex
    float fallGravity = 1.6f;     // factor on gravity when falling
    float jumpCut = 0.45f;        // remaining rising speed when releasing the key
    float maxFall = 24.0f;        // m/s
    float coyoteSeconds = 0.1f;   // the jump still works this long after the edge
    float bufferSeconds = 0.12f;  // the key press counts this long before landing
    float abyss = 1.5f;           // m: whoever falls deeper has fallen off (logic event)

    float gravity() const { return 2.0f * jumpHeight / (jumpSeconds * jumpSeconds); } // m/s² while rising
    float jumpSpeed() const { return 2.0f * jumpHeight / jumpSeconds; }               // m/s at take-off
};

// Adjustable rules (editor: number fields; file: "rule KEY VALUE")
struct SideField {
    const char*       key;  // in the file, e.g. "jump_height"
    const char*       name; // displayed
    float SideRules::* member;
    float             min, max;
    const char*       unit;
    const char*       help;
};
std::span<const SideField> sideFields();

// Play style of older projects (project.txt "play side|standard", "rule KEY VALUE"): loading makes it runes of the
// kinds Character and Camera (rules/PlayStyle.h, logic/Project.cpp migratePlayStyle)
struct PlayRules {
    bool      sideView = false;
    SideRules side;
};
// Take over one line (already split into words); false = does not belong to the rules
bool      parsePlayRulesLine(const std::vector<std::string>& words, PlayRules& rules);

// Figures of the side view: selectable as in classic jump-and-runs, each plays differently (factors on the rules of the
// project). 0..3 look like the races (rules/Race.h, PlayerModel), 4 is the sprout from the model viewer
// (models/SproutModel, cel shading). The figure is part of the player state (PlayerState::figure), so prediction and
// server compute with the same one; it has nothing to do with the race of the world (save state).
// Deliberately so that the example level can be completed with each: none jumps 4 m high (two blocks) without double
// jump, none gets across a gap of four blocks without it
constexpr int     kSideFigures = 5;
constexpr uint8_t kFigureSprout = 4;
// Figures of vehicles (the look for the movement Drive, rules/PlayStyle.h; models/PlayerModel appendVehicleModel): a
// closed car, and an open kart with one of the five figures above at the wheel – kFigureKart + that figure. A kart
// is smaller and nimbler than the car (vehicleRules)
constexpr uint8_t kFigureCar = 5;
constexpr uint8_t kFigureKart = 16; // 16..20: kart with the driver 0..kSideFigures-1
constexpr uint8_t kNoFigure = 255; // none chosen yet: like the race
constexpr bool    isKart(uint8_t figure) { return figure >= kFigureKart && figure < kFigureKart + kSideFigures; }
constexpr uint8_t kartDriver(uint8_t figure) { return (uint8_t)(figure - kFigureKart); } // (only for a kart)
constexpr bool    isVehicleFigure(uint8_t figure) { return figure == kFigureCar || isKart(figure); }
// A figure of its own (not the look of the race)
constexpr bool isFixedFigure(uint8_t figure) { return figure < kSideFigures || isVehicleFigure(figure); }
struct SideCharacter {
    const char* name;      // figure choice (Latin-1 only)
    const char* strength;  // in a few words
    float       speed;     // factor on running speed
    float       height;    // factor on the jump height (the jump duration grows with its square root)
    float       fall;      // factor on the fall weight (< 1: sinks slower, glides farther)
    float       control;   // factor on acceleration and braking
};
const SideCharacter& sideCharacter(uint8_t figure);
// Figure someone plays with: the chosen one, otherwise that of their race
uint8_t figureOf(uint8_t figure, Race race);

// Powers of a figure (PlayerState::powers, granted by the logic – e.g. when picking something up – for a time or
// until it takes them). They are part of the state, so the prediction moves by them like the server and every client
// sees them at every figure. In the nodes "Give power" and "Player has the power" they are numbered from 1
enum SidePower : uint8_t {
    kPowerDoubleJump = 1 << 0, // 1: side view – a second jump in the air
    kPowerBoost      = 1 << 1, // 2: a vehicle is faster and pushes harder (DriveRules::boostSpeed, boostPush)
    kPowerSpin       = 1 << 2, // 3: a vehicle spins out – it turns on the spot, does not steer and loses its speed
    kPowerHold       = 1 << 3, // 4: the figure does not move by its keys (the countdown before a start)
    kPowerShield     = 1 << 4, // 5: no effect on the movement – a sign the rules ask for (and others see: a ring of light)
};
constexpr int kPowerCount = 5;

// Height a figure stands on at x: top edge of the highest box under (x, z) that is not higher than maxY, otherwise the
// terrain. For start points, enemies and goal of a map made of blocks
float standHeight(std::span<const BoxCollider> boxes, const Terrain& terrain, float x, float z, float maxY);
