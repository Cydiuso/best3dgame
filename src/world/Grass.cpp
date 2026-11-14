#include "world/Grass.h"

#include <algorithm>
#include <cmath>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {
constexpr float kChunkSize = 8.0f; // m, Einheit fürs Culling
constexpr float kDensity = 3.5f;   // Büschel pro m² (vor dem Ausdünnen)

uint8_t toByte(float v) { return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }
} // namespace

GrassData generateGrass(const Terrain& terrain, const OcclusionMap& occlusion, float halfSize, uint32_t seed) {
    Random rng(seed ^ 0x6A55u);
    const Pond& pond = terrain.pond();
    const int chunksPerSide = (int)std::ceil(2.0f * halfSize / kChunkSize);
    const int candidatesPerChunk = (int)(kChunkSize * kChunkSize * kDensity);

    GrassData data;
    data.instances.reserve((size_t)chunksPerSide * chunksPerSide * candidatesPerChunk * 3 / 4);
    data.chunks.reserve((size_t)chunksPerSide * chunksPerSide);

    for (int cz = 0; cz < chunksPerSide; ++cz) {
        for (int cx = 0; cx < chunksPerSide; ++cx) {
            GrassChunk chunk{
                .minX = -halfSize + cx * kChunkSize,
                .minZ = -halfSize + cz * kChunkSize,
                .maxX = -halfSize + (cx + 1) * kChunkSize,
                .maxZ = -halfSize + (cz + 1) * kChunkSize,
                .firstInstance = (uint32_t)data.instances.size(),
                .instanceCount = 0,
            };
            const bool nearPond = pond.distanceTo((chunk.minX + chunk.maxX) * 0.5f, (chunk.minZ + chunk.maxZ) * 0.5f) <
                                  pond.maxRadius() + kChunkSize;

            for (int i = 0; i < candidatesPerChunk; ++i) {
                float x = chunk.minX + rng.uniform() * kChunkSize;
                float z = chunk.minZ + rng.uniform() * kChunkSize;
                float keep = rng.uniform(), rotation = rng.uniform(), sizeJitter = rng.uniform(), tint = rng.uniform();

                // Dichtere und lichtere Stellen
                if (keep > 0.45f + 0.55f * valueNoise(x * 0.06f, z * 0.06f, seed + 300)) continue;

                float h = terrain.heightAt(x, z);
                if (nearPond && h < pond.waterLevel + 0.3f) continue; // Wasser und Schlamm

                float size = 0.25f + 0.55f * valueNoise(x * 0.1f, z * 0.1f, seed + 400) + 0.3f * sizeJitter;
                data.instances.push_back({
                    .position = {x, h - 0.03f, z},
                    .rotation = toByte(rotation),
                    .scale = toByte(size),
                    .occlusion = toByte(occlusion.sample(x, z)),
                    .tint = toByte(tint),
                });
            }

            chunk.instanceCount = (uint32_t)data.instances.size() - chunk.firstInstance;
            if (chunk.instanceCount > 0) data.chunks.push_back(chunk);
        }
    }
    return data;
}
