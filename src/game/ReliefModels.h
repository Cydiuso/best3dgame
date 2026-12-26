#pragma once

// Models and loose pieces in the scene of a ground in depth (renderer/overlay/ReliefData.h): a model file of the project
// as a screen rune places it ("Draw model in depth"), and what a blast tears out of rock and models ("Draw ground
// fragments" while the ground is shown in depth). Purely visual.

#include <memory>
#include <vector>

#include "game/GroundDebris.h"
#include "math/Math.h"
#include "renderer/ModelData.h"
#include "renderer/overlay/ReliefData.h"
#include "world/PixelGround.h"

// A model of the project as meshes of the scene: what has the colors of its corners, and the parts whose material is
// called "image...", which show a picture (null: it has none)
struct ReliefModel {
    std::shared_ptr<const ReliefMesh> body, picture;
};
ReliefModel reliefModelOf(const ModelData& model);

// Where and how a model stands. Turned about its own origin: first stretched along its x, then pitch (about x), yaw
// (about y), roll (clockwise on the screen), then pressed flat along a direction of the screen
struct ReliefPose {
    Vec3  position;
    float size = 1, stretch = 1;
    float yaw = 0, pitch = 0, roll = 0;     // radians
    float squash = 0, squashDirection = 0;  // share lost along the direction (radians clockwise, 0 = along the width)
    bool  mirror = false;                   // left and right swapped
};
void placeRelief(ReliefInstance& instance, const ReliefPose& pose);

// The pieces of one blast in three dimensions: angular chunks cut from the rock that keep its material, and the triangles
// of printed models in clusters. The clock is that of the graph (GroundDebris::Impact)
class ReliefDebris {
public:
    void throwInto(ReliefPicture& scene, const PixelGround& ground, const GroundDebris::Impact& impact);
    void clear() { *this = {}; }

private:
    struct Piece {
        Vec3     rest, at, velocity, axis; // rest: where it was part of the body
        float    angle = 0, spin = 0, radius = 0.3f;
        uint32_t first = 0, count = 0;     // its indices in the mesh
        bool     rock = true;
    };
    void sample(const ReliefPicture& scene, const PixelGround& ground, const GroundDebris::Impact& impact);
    void step(const PixelGround& ground, float gravity, float depth);

    PixelGround before_;
    std::vector<std::shared_ptr<const ReliefMesh>> bodies_; // of the ground as it was before
    std::shared_ptr<const ReliefMesh> mesh_;                // of all pieces, where they were
    std::vector<Piece> pieces_;
    float    event_ = 0;
    int      tick_ = 0;
    uint64_t sampled_ = 0;
};
