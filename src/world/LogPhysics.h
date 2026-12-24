#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "rules/PlayerMovement.h" // LogCollider, BoxCollider

class World;
class Felling;

// Registers the types of Jolt once per process (every user of Jolt calls it before creating a physics system)
void initJolt();

// Physics of felled trunks with Jolt Physics (github.com/jrouwe/JoltPhysics, MIT license).
//
// A felled tree first tips along the fixed fall curve (Felling, fallTilt) – crown and trunk together, computed the same
// everywhere. At the first impact (Felling::impactSeconds) the trunk becomes a rigid body: a chain of tapered capsules
// along its crooked center line (logLocalPath, from the tree model), with the angular velocity of the curve. It
// bounces, rolls down the slope, bumps into standing trees (crooked as well), stumps, rocks, building pieces and other
// trunks and falls asleep when it lies still. The crown breaks into 1-2 billets at impact (Felling::spawnCrownBillets);
// these and the billets from chopping are small boxes that likewise fall, bounce and stay from Felling::billetStart on.
//
// Only the authority computes this (server or local game) and enters the pose into Felling (setLogPose); the clients get
// it via LogsMsg. The physics only builds the surroundings of a trunk once it exists: a height field kAreaSize x
// kAreaSize around it (from Terrain::heightAt, rebuilt when it rolls out) and the trees, stumps, rocks and building
// pieces in it. Performance: few bodies, one step per tick (60 Hz) – only while a trunk lies; a sleeping one costs
// almost nothing.
class LogPhysics {
public:
    static constexpr float kAreaSize = 64.0f;   // m edge length of the height field around a trunk (1 m per point)
    static constexpr float kAreaMargin = 20.0f; // m: if the center of the trunk comes this close to the edge, rebuild

    LogPhysics();
    ~LogPhysics();
    LogPhysics(const LogPhysics&) = delete;
    LogPhysics& operator=(const LogPhysics&) = delete;

    // One step (dt s) at time now: take in new trunks from impact on, remove chopped and vanished ones, compute and
    // enter the poses into felling. boxes = building pieces, rocks = rocks (capsules) as fixed obstacles
    void step(const World& world, Felling& felling, double now, float dt, std::span<const BoxCollider> boxes,
              std::span<const LogCollider> rocks);

    // Trunks or billets (tree, number) that are currently moving (not sleeping) – the server sends those more often
    void movingLogs(std::vector<uint16_t>& out) const;
    void movingBillets(std::vector<std::pair<uint16_t, int>>& out) const;
    bool empty() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
