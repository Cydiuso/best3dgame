#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

#include <algorithm>

// Grass thins out with distance instead of ending at a line: every tuft has a fixed rank 0..1 (the rotation byte, the
// tufts of a chunk are sorted by it), and at distance d to the camera only those with rank < grassKeep(d) remain. The
// rest stay full size (grass.vert). Distant chunks thus only draw the front part of their tufts – this saves real
// vertex work. The ground takes over the rest: terrain.frag colors the meadow to the same degree as grass (same curve
// grassKeep in common.glsl).
constexpr float kGrassThinStart = 15.0f; // m: full density up to here
constexpr float kGrassThinEnd = 75.0f;   // m: no tuft is left here
constexpr float kGrassDrawDistance = kGrassThinEnd + 1.0f;
// A tuft does not vanish abruptly but shrinks while grassKeep falls this much below its rank (rank = byte / 255 * (1 -
// kGrassRankFade): at full density even the last one stands fully)
constexpr float kGrassRankFade = 0.08f;

// Share of the tufts still standing at distance d (m). Like grassKeep in shaders/common.glsl. The shaders take the
// distance in space, GrassRenderer the horizontal one (never larger: at most too much is drawn, never too little).
inline float grassKeep(float d) {
    const float t = std::clamp((d - kGrassThinStart) / (kGrassThinEnd - kGrassThinStart), 0.0f, 1.0f);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

// A spot where grass is pushed aside (effects/GrassTrail: figures and their trail). strength 1 = fully pressed down ..
// 0 = standing again. At most kMaxGrassBenders per frame (FrameLight.grassBenders in common.glsl).
struct GrassBender {
    Vec3  position; // m, foot point
    float strength;
};
constexpr int kMaxGrassBenders = 64;

// One grass tuft = 3 crossed sprites. Must match the inputs of grass.vert.
struct GrassInstance {
    Vec3    position;  // foot point on the ground
    uint8_t rotation;  // 0..255: rank when thinning (grassKeep), together with the place also the rotation
    uint8_t scale;     // 0..255 -> size 0.6..1.4
    uint8_t occlusion; // 0..255 -> occlusion 0..1 (1 = free)
    uint8_t tint;      // bits 0-5: brightness variation (0..63), bits 6-7: GrassKind
};

// Kind of a tuft (grass.vert, grass.frag: height, width, blades, color)
enum class GrassKind : uint8_t {
    Short = 0,  // short ground grass: low, forms the base surface
    Medium = 1, // medium tufts
    Tall = 2,   // tall tussocks, gray-green, in groups
    Flower = 3, // blades with small flowers, in patches
};
static_assert(sizeof(GrassInstance) == 16, "GrassInstance must be tightly packed");

// Contiguous block of tufts in a rectangle; unit for culling
struct GrassChunk {
    float    minX, minZ, maxX, maxZ;
    uint32_t firstInstance;
    uint32_t instanceCount;
};

struct GrassData {
    std::vector<GrassInstance> instances; // sorted by chunks
    std::vector<GrassChunk>    chunks;
};
