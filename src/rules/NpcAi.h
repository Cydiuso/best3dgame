#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "rules/Faction.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"
#include "math/Math.h"

// Behavior of the computer-controlled enemies (NPC) – shared by server and local game.
//
// An NPC is a player figure like any other: it moves with simulatePlayer() (so with the same rules for speed, stamina
// and collision) and attacks with the same combat rules (Combat.h). This file only decides which keys it "presses" in a
// simulation step and whom it wants to attack. Whoever has the authority (server or local game) calls thinkNpc() once
// per tick and executes the result.
//
// The behavior is deliberately simple: run towards the nearest enemy (far away: sprint), strike within reach. Without
// an enemy it goes back to its camp. If it gets stuck at a tree trunk, it evades sideways for a while.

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
    uint32_t sequence = 0;
};

struct NpcAction {
    PlayerCommand command;
    int           attackTarget = -1; // player ID it wants to attack in this tick (-1 = none)
};

// The NPC belongs to the faction after the player's, so it is always an enemy
Faction     npcFactionAgainst(Faction player);
// Race matching the faction, so the enemies can be told apart by their look too
Race        npcRace(Faction faction);
std::string npcName(Faction faction); // e.g. "Ember Clan warrior" (fits into kMaxNameBytes)

// A match: simply walk towards target (the way comes from the flow field, rules/Pathing.h) – with the same turn speed
// and the same evasion as thinkNpc. stuckFor: this long (s) it has already made no progress
NpcAction steerNpc(NpcBrain& brain, const PlayerState& self, const Vec3& target, float& stuckFor);

// One tick (kTickDt). home = camp of its faction. enemies: only attackable enemies (alive, not protected). swingSeconds
// = duration of a blow with its equipment (swingSeconds() in Combat.h).
// paused: debug switch "stop NPCs" – it stands still and does not attack.
NpcAction thinkNpc(NpcBrain& brain, const PlayerState& self, const Vec3& home, std::span<const NpcTarget> enemies,
                   float swingSeconds, bool paused);
