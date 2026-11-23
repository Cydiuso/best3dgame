#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "world/Trees.h"
#include "renderer/TreeData.h"

// Generates a few detailed tree models (oaks, birches, spruces, pines; two detail levels each) and assigns one of them
// to every tree of the world. The models grow procedurally: trunk with root flare, branches forking several times and
// leaf or needle clusters of cards on which the shader draws individual leaves.
TreeData buildTreeData(std::span<const Tree> trees, uint32_t seed);
// Only the placements anew (models stay): editor, when trees are placed or moved
void setTreePlacements(TreeData& data, std::span<const Tree> trees, uint32_t seed);

// Trunk of a tree model for the collision (only the main trunk, not the branches): a vertical cylinder enclosing the
// real trunk between ground and head height – center (x, z) and radius in m in model space (size 1, unrotated).
// Server and game grow the same skeletons as buildTreeData for this (same seed), without generating meshes.
struct TrunkShape {
    float x = 0, z = 0, radius = 0.2f;
};
std::vector<TrunkShape> treeTrunkShapes(uint32_t seed); // per model, index as treeModelIndex
// Main trunk per model as a chain of points (model space, size 1, foot at the origin), from the ground upwards in
// pieces of about kTrunkPathStep, until it gets thinner than kTrunkPathMinRadius – for the physics of felled trunks
// (crooked trunks)
constexpr float kTrunkPathStep = 1.2f;       // m
constexpr float kTrunkPathMinRadius = 0.045f; // m
std::vector<std::vector<TrunkPoint>> treeTrunkPaths(uint32_t seed);
uint32_t                treeModelIndex(const Tree& tree);

// Name of the tree species as buildTreeData picks it (e.g. "Eiche")
const char* treeSpeciesName(const Tree& tree);
// Displayed name of the species with this key ("oak", "birch", "spruce", "pine"), nullptr = none
const char* treeSpeciesNameForKey(std::string_view key);
