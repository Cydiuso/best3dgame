#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "rules/PlayerMovement.h"
#include "scene/Scene.h"

class Terrain;

// Live objects of a map: what the logic of a match moves, turns, hides and shows while it runs – a door, a lift, a
// moving platform, a trap, a bridge that appears (scene/Scene.h SceneEntity::live; nodes "Move object", "Turn
// object", "Show or hide object"). An object takes everything below it in the scene tree along, so a lift is a group
// with its floor, walls and a torch.
//
// Shared code: the server decides the state of every object (server/ServerRunes.cpp) and sends it to the clients
// (ObjectsMsg); both apply it to their copy of the scene with this class and collide with the same boxes and shapes.
// The fixed parts of the scene leave live objects out (SceneEntity::moves) – their colliders are here and are rebuilt
// when something moved (only the live objects: a few boxes), the client draws them per frame.
//
// The state is an offset from the place in the scene (m, along the axes of its parent; y = up), a turn around the
// vertical axis (degrees, on top of its own), hidden (not drawn, no collision) and another model file than its own (only
// the look: collision stays as built).
constexpr int kMaxLiveObjects = 64; // per map (one bit per player and object for "touches")

struct LiveObject {
    uint32_t    entity = 0;  // number of the object in the scene
    size_t      at = 0;      // its index in Scene::entities
    std::string name, rune;  // SceneEntity::name, ::rune
    std::string hint;        // SceneEntity::hint: what using it does
    bool        usable = false;
    int         parent = -1; // live object above it in the tree (it moves along with that one), -1 = none
    Vec3        basePosition; // SceneEntity::position and ::yaw as built
    float       baseYaw = 0;
    // The object and what is below it up to the next live object (indices into Scene::entities)
    std::vector<size_t> members;
    // State
    Vec3        offset;
    float       turn = 0;    // degrees
    bool        hidden = false;
    int         model = 0;   // 0 = its own (ownModel), otherwise LiveObjects::models[model - 1]
    std::string ownModel;    // SceneEntity::model as built
    Vec3        velocity;    // m/s right now (who stands on it rides along)
    // Sphere around its parts in the world as it is now (reach of "use"); its colliders in LiveObjects::boxes/shapes
    Vec3        center;
    float       radius = 0;
    size_t      firstBox = 0, boxCount = 0, firstShape = 0, shapeCount = 0;
};

class LiveObjects {
public:
    // Finds the live objects of the scene (at most kMaxLiveObjects, in the order of the scene – so server and clients
    // number them the same) and marks everything that moves with them (SceneEntity::moves). Then rebuild()
    void load(Scene& scene, const Terrain& terrain);
    void clear();
    bool empty() const { return objects_.empty(); }
    std::vector<LiveObject>&       objects() { return objects_; }
    const std::vector<LiveObject>& objects() const { return objects_; }
    int find(std::string_view name) const; // first object of that name, -1 = none

    // Gives an object a state and writes it into the scene; true if something changed (then call rebuild)
    bool set(Scene& scene, int index, const Vec3& offset, float turn, bool hidden, int model);
    // Model files an object can be given: those the templates name (Project::modelFilesOf), so the same list with the same
    // numbers on the server and on every client
    std::vector<std::string> models;
    // Colliders and bounds of all live objects from the scene as it is now; hidden ones have none
    void rebuild(const Scene& scene, const Terrain& terrain);
    bool hiddenNow(int index) const; // hidden itself or with a live object above it

    std::vector<BoxCollider>   boxes;  // blocks of live objects (with their velocity)
    std::vector<ShapeCollider> shapes; // shapes of live objects

private:
    std::vector<LiveObject> objects_;
};
