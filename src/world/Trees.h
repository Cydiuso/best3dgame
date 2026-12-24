#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"
#include "world/Plants.h"

class Terrain;

// A plant that stands in the world (its species: world/Plants.h)
struct Tree {
    uint8_t  species = 0;  // number in the PlantCatalog of the world
    uint16_t model = 0;    // which of the grown models it is (PlantCatalog::modelOf species and variant)
    float    x = 0, y = 0, z = 0; // foot point of the trunk
    float    scale = 1;
    float    rotation = 0;        // radians about the vertical axis
    float    variant = 0;         // 0..1, picks one of the models of its species
    float    height = 10;         // m, of the grown model at its size (World::fitTrunks)
    float    trunkRadius = 0.2f;  // m, trunk for the collision (World fits it to the model, growPlantShapes)
    float    trunkX = 0, trunkZ = 0; // center of the trunk for the collision (slanted trunks do not stand exactly on x, z)
    float    crownRadius = 2.0f;  // for the darkening on the ground
    bool     blocks = true;       // PlantDef::blocks: false = no collision with its trunk
};

// Point on the center line of the main trunk (World::trunkPath): position (m) and radius (m)
struct TrunkPoint {
    Vec3  pos;
    float radius;
};

// What the rules need of a grown model (models/TreeModels growPlantShapes), in model space: size 1, unrotated, foot at
// the origin
constexpr float kTrunkPathStep = 1.2f;        // m
constexpr float kTrunkPathMinRadius = 0.045f; // m
struct PlantShape {
    // Trunk for the collision (only the main trunk, not the branches): a vertical cylinder enclosing the real trunk
    // between ground and head height – center (x, z) and radius in m
    float x = 0, z = 0, radius = 0.2f;
    float height = 10; // m up to its highest leaf
    // Main trunk as a chain of points, from the ground upwards in pieces of about kTrunkPathStep, until it gets thinner
    // than kTrunkPathMinRadius – for the physics of felled trunks (crooked trunks)
    std::vector<TrunkPoint> path;
};

// A tree at (x, z) on the terrain (foot point, rough dimensions; World fits the trunk to the model)
Tree makeTree(const Terrain& terrain, const PlantCatalog& plants, int species, float x, float z, float scale,
              float rotation, float variant);
// Distributes the plants of the mix in patches with clearings between them; start point and water stay free.
// density: WorldSettings::trees
std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, const PlantCatalog& plants, const PlantMix& mix,
                             int density = 1);
