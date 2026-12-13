#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "math/Math.h"
#include "rules/PlayerMovement.h" // RoadSegment, ShapeCollider, BoxCollider

class Terrain;

// Loose objects of a map (scene assets "loose.*": traffic cones, crates) as rigid bodies with Jolt Physics: they stand
// where the map puts them, and vehicles and figures shove them away – they fall over, roll, fly and come to rest.
//
// Vehicles and figures are kinematic bodies here (PropMover: an upright cylinder, a vehicle the box of its body, moved
// to where the movement put it):
// they push the objects, the objects never push back. That keeps the movement of the players free of physics – it
// stays the shared deterministic simulatePlayer. One exception: on a map in 2D figures stand on the crates
// (standTops: the top faces of those at rest, one-way platforms of the side movement) - server and client each take
// them from their own physics, which agree for a crate at rest.
//
// The server computes the objects (Server::props_) and sends their poses (PropsMsg); it puts an object back at its
// place after kReturnSeconds of rest away from it. The client runs the same physics with its own figure where the
// prediction has it, so a shove shows at once; it takes the server's poses over softly (Game::onProps) except for
// objects its own figure touched a moment ago – there it is ahead of the server.
// The fixed surroundings: a height field of the terrain around the objects, raised roads, shapes and blocks of the map.

enum class LooseKind : uint8_t { Cone, Crate, Count };

// A loose object as the map places it
struct LooseSpot {
    uint32_t  entity = 0;
    LooseKind kind = LooseKind::Cone;
    Vec3      position;  // foot point (m)
    float     yaw = 0;   // radians
};

// Pose of an object: the foot point and its rotation (the model is built standing on the origin), with its motion
struct PropPose {
    Vec3 position;
    Quat rotation;
    Vec3 velocity; // m/s
    Vec3 spin;     // rad/s
};

// What shoves: a figure as an upright cylinder from the feet up, a vehicle as a box along its heading
struct PropMover {
    uint32_t id = 0;       // who it is (stays the same from step to step: the body follows it)
    Vec3     feet;         // m
    float    radius = 0.35f, height = 1.8f; // m (a box: half its width)
    float    yaw = 0;        // radians: the heading of a box
    float    halfLength = 0; // m: larger than the radius = a box this long to the front and to the back
};

class PropPhysics {
public:
    static constexpr float kReturnSeconds = 20.0f; // s at rest away from its place, then it stands there again
    static constexpr int   kMaxProps = 256;        // per map

    PropPhysics();
    ~PropPhysics();
    PropPhysics(const PropPhysics&) = delete;
    PropPhysics& operator=(const PropPhysics&) = delete;

    // Builds the objects at their places and the surroundings around them (anew: all previous ones go). plane: a map in
    // 2D (Scene::flat) - the objects only move in their plane (x and y) and only turn about z, as in a 2D game
    void build(const Terrain& terrain, std::span<const LooseSpot> spots, std::span<const RoadSegment> roads,
               std::span<const ShapeCollider> shapes, std::span<const BoxCollider> blocks, bool plane = false);
    void   clear(); // no objects (another world)
    size_t size() const;
    LooseKind kind(size_t i) const;

    // One step of dt s with the movers where they are now (a mover that is missing leaves). returnHome: objects at rest
    // away from their place go back after kReturnSeconds (only the server decides that)
    void step(std::span<const PropMover> movers, float dt, bool returnHome);

    PropPose pose(size_t i) const;
    void     setPose(size_t i, const PropPose& pose); // (client: the pose of the server)
    bool     moving(size_t i) const;                  // not at rest
    // Seconds since mover touched object i (a large number if never)
    float    touchedAgo(size_t i, uint32_t mover) const;
    // A map in 2D: the top faces of the crates figures stand on (MoveObstacles::platforms - one way, from above), of
    // those at rest (one that slides or tumbles carries nobody) that lie on a side (turned less than kStandTilt from a multiple of 90 degrees; a crate on its edge has no
    // face to stand on, it is only shoved). Nothing in 3D (there the figures shove crates, they do not climb them)
    static constexpr float kStandTilt = 0.35f; // radians (20 degrees)
    // m: in 2D the body of a figure begins this far above its feet, so one that stands on a crate does not shove it
    static constexpr float kStandGap = 0.15f;
    void     standTops(std::vector<BoxCollider>& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
