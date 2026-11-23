#pragma once

#include <cstdint>

#include "math/Math.h"

class World;

// What lies under the feet – for footstep sounds (GameAudio). The same rules as the ground colors in
// shaders/terrain.frag, only coarse: valley floor by the grass mask (dense grass = meadow, leaves under crowns,
// otherwise earth), mud at the water, water in it, rock, scree and snow in the mountains. If you stand above the
// terrain (trunk, stump, building piece), it is wood.
enum class Surface : uint8_t { Grass, Leaves, Dirt, Gravel, Rock, Snow, Mud, Water, Wood };

Surface surfaceAt(const World& world, const Vec3& feet);
