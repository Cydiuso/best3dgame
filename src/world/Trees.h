#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

class Terrain;

enum class TreeType { Conifer, Broadleaf };

struct Tree {
    TreeType type = TreeType::Conifer;
    float    x = 0, y = 0, z = 0; // foot point of the trunk
    float    scale = 1;
    float    rotation = 0;        // radians about the vertical axis
    float    trunkRadius = 0.2f;  // m, trunk for the collision (World fits it to the model, treeTrunkShapes)
    float    trunkX = 0, trunkZ = 0; // center of the trunk for the collision (slanted trunks do not stand exactly on x, z)
    float    crownRadius = 2.0f;  // for the darkening on the ground
    float    variant = 0;         // 0..1, picks the tree model (species and growth, see TreeModels.cpp)
};

// Point on the center line of the main trunk (World::trunkPath): position (m) and radius (m)
struct TrunkPoint {
    Vec3  pos;
    float radius;
};

// Approximate height in m (species and size). Shared by server and game: the fall physics and the collision of felled
// trunks compute with it (only the game knows the exact model, see TreeModels.cpp).
float treeHeight(const Tree& tree);

// A tree at (x, z) on the terrain (foot point, rough dimensions; World fits the trunk to the model)
Tree makeTree(const Terrain& terrain, TreeType type, float x, float z, float scale, float rotation, float variant);
// Distributes trees in groups; start point and pond stay free.
std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, int density = 1); // density: WorldSettings::trees
// Test world (--testworld): few trees at fixed, known spots around the pond (table in Trees.cpp)
std::vector<Tree> placeTestTrees(const Terrain& terrain);
