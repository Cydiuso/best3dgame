#include "game/Trees.h"

#include <cmath>

#include "game/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {

constexpr float kForestHalfSize = 190.0f; // Bäume von -190 bis +190 m
constexpr float kCellSize = 7.0f;         // pro Zelle höchstens ein Baum
constexpr float kSpawnClearRadius = 12.0f;

} // namespace

std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed) {
    Random rng(seed);
    const Pond& pond = terrain.pond();
    const int cellsPerSide = (int)(2.0f * kForestHalfSize / kCellSize);

    std::vector<Tree> trees;
    for (int cz = 0; cz < cellsPerSide; ++cz) {
        for (int cx = 0; cx < cellsPerSide; ++cx) {
            float x = -kForestHalfSize + (cx + rng.uniform()) * kCellSize;
            float z = -kForestHalfSize + (cz + rng.uniform()) * kCellSize;
            float roll = rng.uniform();

            // Waldstücke und Lichtungen über großflächiges Rauschen
            float density = fbm(x * 0.01f, z * 0.01f, 3, seed + 100);
            float chance = smoothstep(0.42f, 0.62f, density) * 0.75f + 0.04f;
            if (roll > chance) continue;
            if (x * x + z * z < kSpawnClearRadius * kSpawnClearRadius) continue;
            if (pond.distanceTo(x, z) < pond.maxRadius() + 5.0f) continue;

            Tree t;
            t.type = valueNoise(x * 0.02f, z * 0.02f, seed + 200) > 0.5f ? TreeType::Conifer : TreeType::Broadleaf;
            t.x = x;
            t.z = z;
            t.y = terrain.heightAt(x, z) - 0.1f;
            t.scale = rng.range(0.8f, 1.35f);
            t.rotation = rng.range(0.0f, 2.0f * kPi);
            bool conifer = t.type == TreeType::Conifer;
            t.trunkRadius = (conifer ? 0.22f : 0.28f) * t.scale;
            t.crownRadius = (conifer ? 2.8f : 3.8f) * t.scale;
            // eigener Hash statt rng: die Verteilung oben bleibt so unverändert
            t.variant = hashToUnit((int32_t)std::floor(x * 16.0f), (int32_t)std::floor(z * 16.0f), seed + 300);
            trees.push_back(t);
        }
    }
    return trees;
}

float treeHeight(const Tree& tree) {
    // Mittlere Modellhöhe je Art bei Größe 1; die Arten werden wie in TreeModels.cpp (modelFor) gewählt:
    // Laubbäume unter Variante 0,3 sind Birken, sonst Eichen; Nadelbäume unter 0,35 Kiefern, sonst Fichten
    float height;
    if (tree.type == TreeType::Broadleaf) height = tree.variant < 0.3f ? 13.5f : 8.5f;
    else height = tree.variant < 0.35f ? 17.0f : 13.9f;
    return height * tree.scale;
}
