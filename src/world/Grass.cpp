#include "world/Grass.h"

#include <algorithm>
#include <cmath>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {
constexpr float kDensity = 4.2f; // tufts per m² (before thinning; on average about half remains)

uint8_t toByte(float v) { return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// Which kind of tuft grows at (x, z). A meadow is not the same everywhere: large closely grazed areas and wilder ones
// with tall tussocks, in them groups of tall tussocks and patches with flowers. Shared with GrassKind in grass.vert.
GrassKind grassKind(float x, float z, float roll, uint32_t seed) {
    const float wild = valueNoise(x * 0.025f, z * 0.025f, seed + 310);  // ~40 m: short or wild meadow
    const float tussock = valueNoise(x * 0.3f, z * 0.3f, seed + 320);   // ~3 m: single groups of tall tussocks
    const float flowers = valueNoise(x * 0.12f, z * 0.12f, seed + 330); // ~8 m: flower patches
    if (tussock > 0.78f - 0.3f * wild && roll < 0.85f) return GrassKind::Tall;
    if (flowers > 0.68f && roll < 0.22f) return GrassKind::Flower;
    if (roll < 0.25f + 0.55f * (1.0f - wild)) return GrassKind::Short;
    return GrassKind::Medium;
}
} // namespace

GrassMask grassMask(float x, float z, float occlusion, uint32_t seed) {
    // Denser and sparser spots at two sizes (~16 m and ~4 m): some patches almost bare, others dense – without this the
    // meadow looks like a uniform mass despite many blades
    const float density = 0.65f * valueNoise(x * 0.06f, z * 0.06f, seed + 300) +
                          0.35f * valueNoise(x * 0.25f, z * 0.25f, seed + 301);
    const float open = smoothstep(0.25f, 0.7f, density);
    // Under dense crowns the light is missing: only scattered tufts there (the ground under plants). The border frays with noise
    // (~6 m) instead of following the round shadow of the crown
    const float edge = (valueNoise(x * 0.17f, z * 0.17f, seed + 302) - 0.5f) * 0.18f;
    const float light = smoothstep(0.6f, 0.93f, occlusion + edge);
    return {open, light};
}

float grassCover(float x, float z, float occlusion, uint32_t seed) {
    const GrassMask m = grassMask(x, z, occlusion, seed);
    return m.open * (0.08f + 0.92f * m.light); // a tuft here and there even deep under the crowns
}

void generateGrassChunk(const Terrain& terrain, const OcclusionMap& occlusion, int cx, int cz, uint32_t seed,
                        std::vector<GrassInstance>& out, std::span<const GrassBare> bare,
                        const GrassGrowth& growth) {
    // Own random value per chunk (from the coordinates): independent of which chunks were generated before
    Random rng(((uint64_t)(uint32_t)cx << 32 | (uint32_t)cz) ^ ((uint64_t)seed << 17) ^ 0x6A55u);
    const Pond& pond = terrain.pond();
    const float minX = (float)cx * kGrassChunkSize, minZ = (float)cz * kGrassChunkSize;
    const bool nearPond = pond.distanceTo(minX + kGrassChunkSize * 0.5f, minZ + kGrassChunkSize * 0.5f) <
                          pond.maxRadius() + kGrassChunkSize;
    const int candidates = (int)(kGrassChunkSize * kGrassChunkSize * kDensity * growth.density);
    // Covered ground that reaches into this chunk (a circle around each rectangle as the quick test), a little larger
    // than the object so no blade pokes through its edge
    constexpr float kBareMargin = 0.25f; // m
    std::vector<const GrassBare*> covers;
    for (const GrassBare& b : bare) {
        const float reach = std::sqrt(b.halfWidth * b.halfWidth + b.halfLength * b.halfLength) + kBareMargin;
        if (b.x + reach >= minX && b.x - reach <= minX + kGrassChunkSize && b.z + reach >= minZ &&
            b.z - reach <= minZ + kGrassChunkSize)
            covers.push_back(&b);
    }
    auto covered = [&](float x, float z) {
        for (const GrassBare* b : covers) {
            const float c = std::cos(b->yaw), s = std::sin(b->yaw), dx = x - b->x, dz = z - b->z;
            if (std::abs(c * dx + s * dz) <= b->halfWidth + kBareMargin && std::abs(-s * dx + c * dz) <= b->halfLength + kBareMargin)
                return true;
        }
        return false;
    };
    for (int i = 0; i < candidates; ++i) {
        const float x = minX + rng.uniform() * kGrassChunkSize;
        const float z = minZ + rng.uniform() * kGrassChunkSize;
        const float keep = rng.uniform(), rotation = rng.uniform(), sizeJitter = rng.uniform(), tint = rng.uniform();
        const float roll = rng.uniform();

        // Density by the shared mask (bare spots, the ground under crowns); a few tufts stand there too,
        // otherwise the border would look cut out
        const float shade = occlusion.sample(x, z);
        const float cover = grassCover(x, z, shade, seed);
        if (keep > cover * 0.9f + 0.06f) continue;
        if (!covers.empty() && covered(x, z)) continue;

        const float h = terrain.heightAt(x, z);
        if (nearPond && h < pond.waterLevel + 0.3f) continue; // water and mud
        if (!terrain.water().empty() && h < terrain.water().levelAt(x, z) + 0.3f) continue; // lakes and rivers
        // No grass grows high on the mountain and on steep slopes (rock, scree)
        if (h > 420.0f || terrain.normalAt(x, z, 1.0f).y < 0.78f) continue;

        // Where the grass is patchy (edge of bare spots, under crowns), no tall tussocks and smaller tufts
        GrassKind kind = grassKind(x, z, roll, seed);
        if (kind == GrassKind::Tall && cover < 0.45f) kind = GrassKind::Medium;
        if (kind == GrassKind::Flower && !growth.flowers) kind = GrassKind::Medium;
        const float size = (0.25f + 0.55f * valueNoise(x * 0.1f, z * 0.1f, seed + 400) + 0.3f * sizeJitter) *
                           (0.7f + 0.3f * std::min(cover * 2.0f, 1.0f));
        out.push_back({
            .position = {x, h - 0.03f, z},
            .rotation = toByte(rotation),
            .scale = toByte(size),
            .occlusion = toByte(shade),
            .tint = (uint8_t)((uint8_t)kind << 6 | (uint8_t)(tint * 63.0f + 0.5f)),
        });
    }
    // Sorted by rank: when thinning in the distance, GrassRenderer only draws the front part (GrassData.h)
    std::ranges::stable_sort(out, {}, &GrassInstance::rotation);
}
