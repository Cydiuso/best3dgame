#include "world/Grass.h"

#include <algorithm>
#include <cmath>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {
constexpr float kDensity = 4.2f; // Büschel pro m² (vor dem Ausdünnen; im Mittel bleibt etwa die Hälfte)

uint8_t toByte(float v) { return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// Welche Art Büschel an (x, z) wächst. Eine Wiese ist nicht überall gleich: großräumig kurz abgegraste Flächen und
// wildere mit hohen Horsten, darin Gruppen hoher Horste und Flecken mit Blumen. Gemeinsam mit GrassKind in grass.vert.
GrassKind grassKind(float x, float z, float roll, uint32_t seed) {
    const float wild = valueNoise(x * 0.025f, z * 0.025f, seed + 310);  // ~40 m: kurze oder wilde Wiese
    const float tussock = valueNoise(x * 0.3f, z * 0.3f, seed + 320);   // ~3 m: einzelne Gruppen hoher Horste
    const float flowers = valueNoise(x * 0.12f, z * 0.12f, seed + 330); // ~8 m: Blumenflecken
    if (tussock > 0.78f - 0.3f * wild && roll < 0.85f) return GrassKind::Tall;
    if (flowers > 0.68f && roll < 0.22f) return GrassKind::Flower;
    if (roll < 0.25f + 0.55f * (1.0f - wild)) return GrassKind::Short;
    return GrassKind::Medium;
}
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
        const float roll = rng.uniform();

        // Dichtere und lichtere Stellen auf zwei Größen (~16 m und ~4 m): manche Flecken fast kahl, andere dicht –
        // ohne das wirkt die Wiese trotz vieler Halme wie eine gleichmäßige Masse
        const float density = 0.65f * valueNoise(x * 0.06f, z * 0.06f, seed + 300) +
                              0.35f * valueNoise(x * 0.25f, z * 0.25f, seed + 301);
        if (keep > smoothstep(0.25f, 0.7f, density) * 0.9f + 0.1f) continue;

        const float h = terrain.heightAt(x, z);
        if (nearPond && h < pond.waterLevel + 0.3f) continue; // Wasser und Schlamm
        // Hoch am Berg und an steilen Hängen (Fels, Geröll) wächst kein Gras
        if (h > 420.0f || terrain.normalAt(x, z, 1.0f).y < 0.78f) continue;

        const GrassKind kind = grassKind(x, z, roll, seed);
        const float size = 0.25f + 0.55f * valueNoise(x * 0.1f, z * 0.1f, seed + 400) + 0.3f * sizeJitter;
        out.push_back({
            .position = {x, h - 0.03f, z},
            .rotation = toByte(rotation),
            .scale = toByte(size),
            .occlusion = toByte(occlusion.sample(x, z)),
            .tint = (uint8_t)((uint8_t)kind << 6 | (uint8_t)(tint * 63.0f + 0.5f)),
        });
    }
}
