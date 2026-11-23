#include "world/Trees.h"

#include <algorithm>
#include <cmath>

#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {

constexpr float kForestHalfSize = 190.0f; // core: trees from -190 to +190 m as always (tests know them)
constexpr float kValleyHalfSize = 1240.0f; // in the whole valley (fine terrain grid) up to ±1240 m
constexpr float kCellSize = 7.0f;         // at most one tree per cell
constexpr float kSpawnClearRadius = 12.0f;
constexpr float kTreeLine = 380.0f;       // m: above this no (drawn) trees grow anymore
constexpr float kMaxSlopeNormalY = 0.82f; // steeper slopes (over ~35°) stay free

} // namespace

Tree makeTree(const Terrain& terrain, TreeType type, float x, float z, float scale, float rotation, float variant) {
    Tree t;
    t.type = type;
    t.x = x;
    t.z = z;
    t.y = terrain.heightAt(x, z) - 0.1f;
    t.scale = scale;
    t.rotation = rotation;
    const bool conifer = type == TreeType::Conifer;
    t.trunkRadius = (conifer ? 0.22f : 0.28f) * scale; // coarse; World::fitTrunks takes the trunk of the model
    t.trunkX = x;
    t.trunkZ = z;
    t.crownRadius = (conifer ? 2.8f : 3.8f) * scale;
    t.variant = variant;
    return t;
}

namespace {
// Forest per level (WorldSettings::trees): noise thresholds for forest patches (below: clearing), density in them,
// single trees
struct ForestDensity {
    float clearing, forest, fill, scattered;
    float chance(float density) const { return smoothstep(clearing, forest, density) * fill + scattered; }
};
constexpr ForestDensity kForestDensity[] = {
    {0.50f, 0.68f, 0.55f, 0.02f}, // sparse
    {0.42f, 0.62f, 0.75f, 0.04f}, // normal (previous world)
    {0.36f, 0.56f, 0.85f, 0.06f}, // dense
    {0.30f, 0.50f, 0.92f, 0.08f}, // primeval forest
};
} // namespace

std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, int density) {
    const ForestDensity& forest = kForestDensity[std::clamp(density, 0, 3)];
    Random rng(seed);
    const Pond& pond = terrain.pond();
    const int cellsPerSide = (int)(2.0f * kForestHalfSize / kCellSize);

    std::vector<Tree> trees;
    for (int cz = 0; cz < cellsPerSide; ++cz) {
        for (int cx = 0; cx < cellsPerSide; ++cx) {
            float x = -kForestHalfSize + (cx + rng.uniform()) * kCellSize;
            float z = -kForestHalfSize + (cz + rng.uniform()) * kCellSize;
            float roll = rng.uniform();

            // Forest patches and clearings via large-scale noise
            float chance = forest.chance(fbm(x * 0.01f, z * 0.01f, 3, seed + 100));
            if (roll > chance) continue;
            if (x * x + z * z < kSpawnClearRadius * kSpawnClearRadius) continue;
            if (pond.distanceTo(x, z) < pond.maxRadius() + 5.0f) continue;

            const TreeType type =
                valueNoise(x * 0.02f, z * 0.02f, seed + 200) > 0.5f ? TreeType::Conifer : TreeType::Broadleaf;
            const float scale = rng.range(0.8f, 1.35f);
            const float rotation = rng.range(0.0f, 2.0f * kPi);
            // own hash instead of rng: the distribution above stays unchanged this way
            const float variant = hashToUnit((int32_t)std::floor(x * 16.0f), (int32_t)std::floor(z * 16.0f), seed + 300);
            trees.push_back(makeTree(terrain, type, x, z, scale, rotation, variant));
        }
    }

    // Rest of the valley: the same rules, but every cell with its own random value (from its coordinates) – the core
    // above stays unchanged this way. Plus tree line and no trees on steep slopes.
    const int valleyCells = (int)(2.0f * kValleyHalfSize / kCellSize);
    for (int cz = 0; cz < valleyCells; ++cz) {
        for (int cx = 0; cx < valleyCells; ++cx) {
            const float cellX = -kValleyHalfSize + (float)cx * kCellSize, cellZ = -kValleyHalfSize + (float)cz * kCellSize;
            if (cellX >= -kForestHalfSize - kCellSize && cellX < kForestHalfSize && cellZ >= -kForestHalfSize - kCellSize &&
                cellZ < kForestHalfSize)
                continue; // core (above)
            Random cell(((uint64_t)(uint32_t)cx << 32 | (uint32_t)cz) ^ ((uint64_t)seed << 20) ^ 0x7EE5u);
            const float x = cellX + cell.uniform() * kCellSize, z = cellZ + cell.uniform() * kCellSize;
            if (std::abs(x) < kForestHalfSize && std::abs(z) < kForestHalfSize) continue; // belongs to the core
            const float chance = forest.chance(fbm(x * 0.01f, z * 0.01f, 3, seed + 100));
            if (cell.uniform() > chance) continue;
            if (terrain.heightAt(x, z) > kTreeLine || terrain.normalAt(x, z, 2.0f).y < kMaxSlopeNormalY) continue;
            if (!terrain.water().empty() && terrain.water().shoreDistance(x, z) < 4.0f) continue; // lakes, rivers
            const TreeType type =
                valueNoise(x * 0.02f, z * 0.02f, seed + 200) > 0.5f ? TreeType::Conifer : TreeType::Broadleaf;
            const float scale = cell.range(0.8f, 1.35f);
            const float rotation = cell.range(0.0f, 2.0f * kPi);
            const float variant = hashToUnit((int32_t)std::floor(x * 16.0f), (int32_t)std::floor(z * 16.0f), seed + 300);
            trees.push_back(makeTree(terrain, type, x, z, scale, rotation, variant));
        }
    }
    // Tree numbers are uint16 in the network (kMaxForestTrees): a very dense forest (primeval forest) can give more.
    // Then thin out evenly over the valley (by a hash of the place) instead of cutting the list off – otherwise one
    // edge would stay bare.
    // The core stays untouched. Below the limit (all standard worlds) nothing changes.
    constexpr size_t kMaxTrees = 65000;
    if (trees.size() > kMaxTrees) {
        const size_t core = (size_t)std::ranges::count_if(trees, [](const Tree& t) {
            return std::abs(t.x) < kForestHalfSize && std::abs(t.z) < kForestHalfSize;
        });
        auto rank = [&](const Tree& t) {
            return hashToUnit((int32_t)std::floor(t.x * 8.0f), (int32_t)std::floor(t.z * 8.0f), seed + 400);
        };
        std::vector<float> ranks;
        for (size_t i = core; i < trees.size(); ++i) ranks.push_back(rank(trees[i]));
        std::vector<float> sorted = ranks;
        const size_t keep = kMaxTrees - core;
        std::ranges::nth_element(sorted, sorted.begin() + (long)keep);
        const float limit = sorted[keep]; // everything below stays
        std::vector<Tree> kept(trees.begin(), trees.begin() + (long)core);
        for (size_t i = core; i < trees.size() && kept.size() < kMaxTrees; ++i)
            if (ranks[i - core] < limit) kept.push_back(trees[i]);
        trees = std::move(kept);
    }
    return trees;
}

std::vector<Tree> placeTestTrees(const Terrain& terrain) {
    // Positions in m, pond: center (4, -32), radius ~13 m (south shore at z = -19). Variants pick the species (see
    // treeHeight): broadleaf < 0.3 birch, otherwise oak; conifer < 0.35 pine, otherwise spruce.
    struct Spot {
        TreeType type;
        float    x, z, scale, variant;
        float    sink = 0; // m deeper into the ground: crown hangs at eye height (reflection tests)
    };
    constexpr TreeType B = TreeType::Broadleaf, C = TreeType::Conifer;
    static constexpr Spot kSpots[] = {
        {B, 6.5f, -12.5f, 1.3f, 0.6f, 3.5f}, // foreground: oak between camera point (4, -9) and pond, crown at
                                             // eye height; ends shortly before the shore, so it must not be reflected
        {B, -9.5f, -30.0f, 1.2f, 0.7f, 2.5f}, // west shore: oak, crown low over the water – must be reflected
        {B, -1.5f, -16.0f, 0.3f, 0.6f}, // south shore: small tree on the line of sight from the leaf point
                                        // (--pos -2 -13 --view 9 -4) to the spruce – partly hides it in the picture,
                                        // SSR finds nothing there (the reflection then comes from the reflection probe)
        {C, 4.0f, -51.0f, 1.2f, 0.8f},  // north shore, opposite the camera point: spruce
        {B, -6.0f, -49.0f, 1.1f, 0.1f}, // north shore: birch (light, easy to recognize in the reflection)
        {B, 14.0f, -50.0f, 1.2f, 0.6f}, // north shore: oak
        {C, -14.0f, -42.0f, 1.0f, 0.2f}, // northwest: pine
        {C, 22.0f, -42.0f, 1.1f, 0.8f}, // northeast: spruce
        // Trees fell trees (--pos 28.8 5 --view 90 5 --chop): the large spruce falls east onto two small pines (they
        // fall too), next to it (--pos 28.8 16 --view 90 5) a birch leans against a thick oak after 2.5 m
        {C, 30.0f, 5.0f, 1.25f, 0.8f},
        {C, 37.0f, 5.3f, 0.75f, 0.2f},
        {C, 42.0f, 4.6f, 0.7f, 0.25f},
        {B, 30.0f, 16.0f, 0.9f, 0.15f},
        {B, 32.5f, 16.2f, 1.4f, 0.6f},
    };
    std::vector<Tree> trees;
    for (const Spot& s : kSpots) {
        trees.push_back(makeTree(terrain, s.type, s.x, s.z, s.scale, 0.0f, s.variant));
        trees.back().y -= s.sink;
    }
    return trees;
}

float treeHeight(const Tree& tree) {
    // Mean model height per species at size 1; the species are chosen as in TreeModels.cpp (modelFor): broadleaf trees
    // below variant 0.3 are birches, otherwise oaks; conifers below 0.35 pines, otherwise spruces
    float height;
    if (tree.type == TreeType::Broadleaf) height = tree.variant < 0.3f ? 13.5f : 8.5f;
    else height = tree.variant < 0.35f ? 17.0f : 13.9f;
    return height * tree.scale;
}
