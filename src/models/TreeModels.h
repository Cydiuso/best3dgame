#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "world/Trees.h"
#include "renderer/TreeData.h"

// Grows a few detailed models of every species of the catalog (world/Plants.h; two detail levels each) and assigns one of
// them to every tree of the world. The models grow procedurally from the numbers of the species: trunk with root flare,
// branches that fork several times or stand in tiers around the trunk, and leaves as cards on which the shader draws
// individual leaves.
TreeData buildTreeData(std::span<const Tree> trees, const PlantCatalog& plants, uint32_t seed);
// Only the placements anew (models stay): editor, when trees are placed or moved
void setTreePlacements(TreeData& data, std::span<const Tree> trees, uint32_t seed);

// What server and game compute with of the models (PlantShape), without generating meshes: the same skeletons as
// buildTreeData with the same seed. Per model (Tree::model)
std::vector<PlantShape> growPlantShapes(const PlantCatalog& plants, uint32_t seed);

// A small picture of the first shape of a species for cards and lists (size x size pixels, RGBA8 sRGB, transparent
// around it): drawn here in a few milliseconds, without the renderer - simple light, the leaves only roughly in shape
std::vector<uint32_t> plantPicture(const PlantDef& plant, int size);
