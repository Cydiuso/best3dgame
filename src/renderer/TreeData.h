#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "math/Math.h"
#include "renderer/MeshData.h"

// Trees are drawn instanced: a few pre-generated tree models (two detail levels of bark and leaves per model), every
// tree of the world is an instance of one with its own position, rotation and size.
//
// The trunk is split at the height of the cut face (cutHeight): the stump below (with the cut face on top), the rest
// above (with the cut face at the bottom). A standing tree draws both, a felled one only the stump, a falling one the
// stump and – tipped about the cut face – the rest with the leaves. From the impact on the trunk is free (physics,
// world/LogPhysics.h): then main trunk (trunk) and branches with leaves (branches, leaves) separately.
//
// Vertex color of the models (see tree.vert, bark.frag, leaves.frag):
//   bark:  r = circumference periods K + share of the circumference (0..1), g = length along the branch in m,
//          b = 2 * bark pattern + occlusion (0..1)
//   cut face: r = distance from the center (0..1), g = radius in m, b = 2 * BarkPattern::Cut + 1
//   leaves: r, g = position on the card (-1..1), b = 2 * (kLeafKindBase + leaf shape) + occlusion
// (patterns and shapes: world/Plants.h; the colors of the species come with the instance, PlantLook)
constexpr int kTreeLodCount = 2;      // 0 = near (full detail), 1 = far (simplified)
constexpr int kLeafKindBase = 8;      // leaf kinds in the color channel from here on, so tree.vert recognizes them

// Colors of a species as tree.vert and treefar.vert get them: sRGB, red in the lowest byte, a value in the highest
constexpr float kBarkTopScale = 51.0f; // m: the height in the highest byte of PlantLook::bark at 255
// Outline of a plant in the distance (treefar.frag, treefarshadow.frag): a round crown on a trunk, a pointed cone, a bare
// plant (trunk and branches), a rosette of fronds on a trunk, a crown down to the ground (a bush)
enum class FarOutline : uint8_t { Round = 0, Pointed = 1, Bare = 2, Fronds = 3, Bush = 4 };
struct PlantLook {
    uint32_t leaf = 0, through = 0; // reflected light, light through the leaf
    uint32_t bark = 0;              // highest byte: from which height on barkTop takes over (0 = nowhere)
    uint32_t furrow = 0;            // highest byte: 255 = moss on one side of the foot
    uint32_t barkTop = 0, wood = 0; // highest byte of barkTop: 255 = spines on the ribs
};

// Index range of a part (bark or leaves) in the shared mesh
struct TreeMeshRange {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    int32_t  vertexOffset = 0;
};

struct TreeModelRanges {
    TreeMeshRange bark[kTreeLodCount];  // whole bark = stump + upper (lie directly after each other)
    TreeMeshRange stump[kTreeLodCount]; // stump up to the cut face
    TreeMeshRange upper[kTreeLodCount]; // bark above it = trunk + branches (lie directly after each other)
    TreeMeshRange trunk[kTreeLodCount];    // main trunk above the cut face (felled: rolls alone, physics)
    TreeMeshRange branches[kTreeLodCount]; // branches (felled: stay lying with the leaves)
    TreeMeshRange leaves[kTreeLodCount];
    float         height = 10;      // m at size 1
    float         boundRadius = 6;  // sphere around (0, height/2, 0), for culling
    float         cutHeight = 0.45f; // m at size 1
    float         crownRadius = 3;   // m at size 1: largest horizontal extent of the leaves (distant trees as impostors)
    FarOutline    outline = FarOutline::Round; // as an impostor
    float         farTrunk = 0;      // half width of its trunk as a share of crownRadius (Bare and Fronds), below 1
    PlantLook     look;
};

// A tree of the world
struct TreePlacement {
    float    x, y, z;
    float    rotation;
    float    scale;
    float    tint;     // 0..1, color variation of the leaves
    uint32_t model;
};

// Must match the instance inputs of tree.vert
struct TreeInstance {
    float position[3];
    float rotation;
    float scale;
    float tint;
    // The share keepFrom..keepTo of the pixels is drawn (fixed dither pattern): this way the detail levels blend into
    // each other (near 0..a, far a..1) and felled trees fade out
    float keepFrom, keepTo;
    // Felled: rotation about the center of the cut face (quaternion x, y, z, w; identity = standing) and offset of this
    // center (m) – falling only tipped, lying the trunk as the physics moves it
    float turn[4];
    float shift[3];
    float cutHeight; // m at size 1
    PlantLook look;
};
static_assert(sizeof(TreeInstance) == 88, "TreeInstance must be tightly packed");

// A tree that currently looks different from "just standing there" (axe blow, felling, stump, regrowth)
struct TreeMotion {
    uint32_t tree = 0;      // index into TreeData::trees
    bool     crown = true;  // draw the tree above the cut face (false: only the stump left)
    bool     stump = false; // draw the stump on its own (felled, falling, wobbling)
    float    tilt = 0;      // tilt about the cut face (radians)
    float    tiltYaw = 0;   // where it tilts to
    float    fade = 1;      // 1 = visible ... 0 = faded out (lying tree disappears)
    float    grow = 1;      // size while growing back (share of the full size)
    // From the impact on: the trunk lies where the physics has it (center of the cut face, rotation relative to the
    // standing tree); branches and leaves stay lying tipped (tilt)
    bool     crownGone = false; // broke apart at impact: only the trunk left (do not draw branches and leaves anymore)
    bool     freeTrunk = false;
    Vec3     trunkBase{};
    Quat     trunkTurn{};
    // Editor: tree is being dragged right now – stands here instead of at the uploaded spot (foot in m, rotation in
    // radians, size). This way it moves smoothly every frame, it is only uploaded anew when released
    bool     placed = false;
    Vec3     foot{};
    float    rotation = 0, scale = 1;
};

// Pose of a tree in this frame (TreeMotion::placed replaces the uploaded one)
inline TreePlacement placedTree(const TreePlacement& t, const TreeMotion* motion) {
    if (!motion || !motion->placed) return t;
    TreePlacement out = t;
    out.x = motion->foot.x;
    out.y = motion->foot.y;
    out.z = motion->foot.z;
    out.rotation = motion->rotation;
    out.scale = motion->scale;
    return out;
}

// Assignment tree -> TreeMotion for one frame
class TreeMotionTable {
public:
    void set(size_t treeCount, std::span<const TreeMotion> motions) {
        index_.assign(treeCount, -1);
        motions_.assign(motions.begin(), motions.end());
        for (size_t i = 0; i < motions_.size(); ++i)
            if (motions_[i].tree < treeCount) index_[motions_[i].tree] = (int32_t)i;
    }
    std::span<const TreeMotion> all() const { return motions_; }
    const TreeMotion* find(size_t tree) const {
        return tree < index_.size() && index_[tree] >= 0 ? &motions_[(size_t)index_[tree]] : nullptr;
    }

private:
    std::vector<int32_t>    index_;
    std::vector<TreeMotion> motions_;
};

struct TreeData {
    MeshData                     mesh;   // all models one after the other
    std::vector<TreeModelRanges> models;
    std::vector<TreePlacement>   trees;
};
