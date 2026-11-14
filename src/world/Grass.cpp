#include "world/Grass.h"

#include <algorithm>
#include <cmath>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {
constexpr float kDensity = 3.5f; // Büschel pro m² (vor dem Ausdünnen)

uint8_t toByte(float v) { return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }
} // namespace

void generateGrassChunk(const Terrain& terrain, const OcclusionMap& occlusion, int cx, int cz, uint32_t seed,
                        std::vector<GrassInstance>& out) {
    // Eigener Zufall je Stück (aus den Koordinaten): unabhängig davon, welche Stücke vorher erzeugt wurden
    Random rng(((uint64_t)(uint32_t)cx << 32 | (uint32_t)cz) ^ ((uint64_t)seed << 17) ^ 0x6A55u);
    const Pond& pond = terrain.pond();
    const float minX = (float)cx * kGrassChunkSize, minZ = (float)cz * kGrassChunkSize;
    const bool nearPond = pond.distanceTo(minX + kGrassChunkSize * 0.5f, minZ + kGrassChunkSize * 0.5f) <
                          pond.maxRadius() + kGrassChunkSize;
    const int candidates = (int)(kGrassChunkSize * kGrassChunkSize * kDensity);
    for (int i = 0; i < candidates; ++i) {
        const float x = minX + rng.uniform() * kGrassChunkSize;
        const float z = minZ + rng.uniform() * kGrassChunkSize;
        const float keep = rng.uniform(), rotation = rng.uniform(), sizeJitter = rng.uniform(), tint = rng.uniform();

        // Dichtere und lichtere Stellen
        if (keep > 0.45f + 0.55f * valueNoise(x * 0.06f, z * 0.06f, seed + 300)) continue;

        const float h = terrain.heightAt(x, z);
        if (nearPond && h < pond.waterLevel + 0.3f) continue; // Wasser und Schlamm
        // Hoch am Berg und an steilen Hängen (Fels, Geröll) wächst kein Gras
        if (h > 420.0f || terrain.normalAt(x, z, 1.0f).y < 0.78f) continue;

        const float size = 0.25f + 0.55f * valueNoise(x * 0.1f, z * 0.1f, seed + 400) + 0.3f * sizeJitter;
        out.push_back({
            .position = {x, h - 0.03f, z},
            .rotation = toByte(rotation),
            .scale = toByte(size),
            .occlusion = toByte(occlusion.sample(x, z)),
            .tint = toByte(tint),
        });
    }
}
