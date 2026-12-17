#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "rules/Faction.h"
#include "rules/Pathing.h"
#include "rules/PlayerMovement.h"
#include "math/Math.h"

// What a computer player on foot does (Server::fightAsBot; the server alone runs it).
//
// It is a player figure like any other: it moves with simulatePlayer() (so with the same rules for speed, stamina
// and collision) and attacks with the same combat rules (Combat.h). This file only decides which keys it "presses" in a
// simulation step and whom it wants to attack.
//
// The behavior is deliberately simple: run towards the nearest enemy (far away: sprint; around structures in the grid
// by the way of a flow field the server gives it), strike within reach. Without
// an enemy it goes back home (the camp of its side, or the start). If it gets stuck at a tree trunk, it evades sideways
// for a while.

struct NpcTarget {
    uint8_t id;   // player ID
    Vec3    feet;
};

// Memory of an NPC between the ticks
struct NpcBrain {
    Vec3     lastFeet;
    float    stuckSeconds = 0; // this long it has not made progress although it wants to walk
    float    detourSeconds = 0; // > 0: currently evading sideways
    float    detourSide = 1;    // +1 to the right, -1 to the left
    float    swingCooldown = 0; // s until the next blow (as with players: one blow per animation)
    // Fighting from afar (aimNpc): when it may press again, how far its aim is off this time (radians), to which side
    // it steps and how long still
    float    shotCooldown = 0;
    float    aimOffYaw = 0, aimOffPitch = 0;
    float    strafeSide = 1, strafeSeconds = 0;
    uint32_t sequence = 0;
};

struct NpcAction {
    PlayerCommand command;
    int           attackTarget = -1; // player ID it wants to attack in this tick (-1 = none)
    uint16_t      attackStructure = 0; // ... or the structure that blocks its way to a target (0 = none; with a way)
    int           chasing = -1;      // player ID it goes for (-1 = none: homewards)
};

// A computer player on the side after the player's, so it is always an enemy (also with fewer than two sides)
Faction     npcFactionAgainst(Faction player);

// A match: simply walk towards target (the way comes from the flow field, rules/Pathing.h) – with the same turn speed
// and the same evasion as thinkNpc. stuckFor: this long (s) it has already made no progress
NpcAction steerNpc(NpcBrain& brain, const PlayerState& self, const Vec3& target, float& stuckFor);

// One tick (kTickDt). home = camp of its faction. enemies: only attackable enemies (alive, not protected). swingSeconds
// = duration of a blow with its equipment (swingSeconds() in Combat.h).
// paused: debug switch "stop NPCs" – it stands still and does not attack. way: a flow field to the goal it chooses
// (nearestNpcTarget, else home) around the structures in the grid - nullptr: straight towards it
// waypoint: the next point of a way over the map (WalkGrid; nullptr: none) - it walks there instead of straight on
NpcAction thinkNpc(NpcBrain& brain, const PlayerState& self, const Vec3& home, std::span<const NpcTarget> enemies,
                   float swingSeconds, bool paused, const FlowField* way = nullptr, const Vec3* waypoint = nullptr);

// Fighting from afar (CharacterStyle::botAction), on top of what thinkNpc decided: with the target in sight and within
// range it aims at it (view and pitch from the eyes to the chest, a little off - a new error for every shot, so not
// every one hits), and says when to press the action (once per pressSeconds). Close enough and on its level it stops
// walking and steps to the side now and then (only to a side where it can stand: left/rightFree - not over an edge);
// farther, or on another level (a gallery above), it keeps walking its way while it shoots. Not in sight: thinkNpc's
// walking stays. True = press the action in this tick
bool aimNpc(NpcBrain& brain, const PlayerState& self, const Vec3& eyes, const Vec3& target, bool sees, float range,
            float pressSeconds, float randomA, float randomB, bool leftFree, bool rightFree, NpcAction& action);
// The enemy thinkNpc goes for: the nearest one, measured horizontally (nullptr = none)
const NpcTarget* nearestNpcTarget(const PlayerState& self, std::span<const NpcTarget> enemies);
