#pragma once

#include <cstdint>
#include <span>

#include "rules/PlayStyle.h"
#include "rules/PlayerMovement.h"
#include "math/Math.h"

// A computer player at the wheel (movement Drive, rules/PlayStyle.h): which keys it "presses" in a simulation step.
// Like the NPC (rules/NpcAi.h) it is a player figure like any other – it drives with simulatePlayer(), so with the
// same rules for speed, grip, shoving and powers as the humans. Whoever has the authority (the server) asks once per
// tick and executes the result.
//
// It follows the roads of the map (scene/Scene.h SceneRoad, here as their pieces): it steers at a point some way ahead
// on the road – the faster, the further –, a little to one side of the middle (every driver has a line of its own),
// passes slower vehicles beside them, brakes before a bend it cannot take at its speed, backs up when it is stuck, and
// asks to be put back on the road when it has lost it. A map without roads: it stands still.

// Memory of a driver between the ticks
struct DriveBrain {
    int      piece = -1;      // the piece of road it is on (index among the roads), -1 = not found yet
    float    line = 0;        // -1..1: where between the edges of the road it likes to drive (0 = the middle)
    float    skill = 1;       // 0.8..1: the share of the speed a bend allows that it dares
    float    pace = 1;        // share of the top speed of its vehicle it drives at on a free road
    float    stuckFor = 0;    // s it has not got on although it wants to
    float    reverseFor = 0;  // > 0: it still backs up for this long
    float    lostFor = 0;     // s far from every road or stuck for good
    float    time = 0;        // s it has been driving (its line sways slowly)
    // What it aims at and how it steers change smoothly, as with a driver: a vehicle to pass moves its line aside at
    // kSideSpeed instead of at once, and the steering it wants follows the arc through its point over kSteerFollow
    // (that point jumps when it passes from one piece of road to the next, or another vehicle comes into view)
    float    offset = 0;      // m beside the middle of the road it aims at now
    float    steer = 0;       // -1..1: the steering it gives (PlayerCommand::steer)
    uint32_t sequence = 0;
};

struct DriveAiAction {
    PlayerCommand command;
    bool  wantsAction = false; // a vehicle is right in front of it: a good moment for an action of its character
    bool  lost = false;        // it cannot find back by itself: put it on the road (backAt, backYaw) standing
    Vec3  backAt;              // m, on the surface of the road
    float backYaw = 0;         // radians, along the road
};

// One tick (kTickDt). others = the other vehicles as in MoveObstacles::vehicles
DriveAiAction driveAlongRoad(DriveBrain& brain, const PlayerState& self, const DriveRules& rules,
                             std::span<const RoadSegment> roads, std::span<const VehicleBody> others);

// The pass of a road a figure is on or nearest to (by distance beside it and by height: on a bridge the deck, below it
// the road beneath); false = the map has no road within 60 m. For the share of a lap a player has driven (node "Way
// along the road") and for the computer drivers
bool roadUnder(std::span<const RoadSegment> roads, const Vec3& feet, RoadSpot& spot);
