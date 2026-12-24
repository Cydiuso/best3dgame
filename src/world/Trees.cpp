#include "world/Trees.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {

constexpr float kCoreHalfSize = 190.0f; // core: trees from -190 to +190 m as always (tests know them)
constexpr float kValleyHalfSize = 1240.0f; // in the whole valley (fine terrain grid) up to ±1240 m
constexpr float kCellSize = 7.0f;         // at most one tree per cell
constexpr float kSpawnClearRadius = 12.0f;
constexpr float kTreeLine = 380.0f;       // m: above this no (drawn) trees grow anymore
constexpr float kMaxSlopeNormalY = 0.82f; // steeper slopes (over ~35°) stay free

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The catalog of the species and which of them grow in a landscape (world/Plants.h)
// ---------------------------------------------------------------------------------------------------------------------
void PlantCatalog::finish() {
    firstModel.clear();
    models = 0;
    for (const PlantDef& def : plants) {
        firstModel.push_back((uint16_t)models);
        models += std::clamp(def.shapes, 1, kMaxPlantShapes);
    }
}

int PlantCatalog::named(std::string_view name) const {
    const auto lower = [](char c) { return std::tolower((unsigned char)c); };
    for (size_t i = 0; i < plants.size(); ++i)
        if (std::ranges::equal(plants[i].name, name, {}, lower, lower)) return (int)i;
    return -1;
}

int PlantCatalog::meant(std::string_view name) const {
    const int i = named(name);
    return i < 0 && !plants.empty() ? 0 : i;
}

int PlantCatalog::modelOf(int species, float variant) const {
    const int count = std::clamp(plants[(size_t)species].shapes, 1, kMaxPlantShapes);
    return firstModel[(size_t)species] + std::clamp((int)(variant * (float)count), 0, count - 1);
}

const PlantCatalog& noPlants() {
    static const PlantCatalog none;
    return none;
}

PlantMix PlantMix::parse(std::string_view text, const PlantCatalog& plants) {
    PlantMix mix;
    const auto trim = [](std::string_view s) {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        return s;
    };
    const auto cut = [](std::string_view& rest, char divider) { // the part in front of the divider, off the rest
        const size_t end = rest.find(divider);
        const std::string_view part = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        return part;
    };
    while (!text.empty()) {
        std::string_view entries = cut(text, '|');
        std::vector<Share> group;
        float total = 0;
        while (!entries.empty()) {
            std::string_view name = trim(cut(entries, ','));
            float share = 1;
            // The number at the end is the share – unless the template itself is called like that ("Oak 2")
            if (const size_t space = name.rfind(' '); space != std::string_view::npos && plants.named(name) < 0) {
                const std::string number(name.substr(space + 1));
                char* end = nullptr;
                const float value = std::strtof(number.c_str(), &end);
                if (end != number.c_str() && *end == 0) {
                    share = std::max(value, 0.0f);
                    name = trim(name.substr(0, space));
                }
            }
            const int species = plants.named(name);
            if (species < 0 || !(share > 0)) continue;
            group.push_back({species, total, total + share});
            total += share;
        }
        for (Share& s : group) s.from /= total, s.to /= total;
        if (!group.empty()) mix.groups.push_back(std::move(group));
    }
    return mix;
}

int PlantMix::pick(float grove, float& variant) const {
    // The noise lies mostly around its middle: spread out like this it gives each group about the same area (with five
    // groups between 19 and 21 %)
    const float even = smoothstep(0.03f, 0.97f, grove);
    // (a value right on a border belongs to the group before it)
    const int count = (int)groups.size();
    const std::vector<Share>& group = groups[(size_t)std::clamp((int)std::ceil(even * (float)count) - 1, 0, count - 1)];
    for (const Share& s : group) {
        if (variant >= s.to && &s != &group.back()) continue;
        variant = std::clamp((variant - s.from) / std::max(s.to - s.from, 1e-6f), 0.0f, 0.9999f);
        return s.species;
    }
    return group.back().species;
}

Tree makeTree(const Terrain& terrain, const PlantCatalog& plants, int species, float x, float z, float scale,
              float rotation, float variant) {
    const PlantDef& def = plants.plants[(size_t)species];
    Tree t;
    t.species = (uint8_t)species;
    t.model = (uint16_t)plants.modelOf(species, variant);
    t.x = x;
    t.z = z;
    t.y = terrain.heightAt(x, z) - 0.1f;
    t.scale = scale;
    t.rotation = rotation;
    t.trunkRadius = def.trunkRadius * scale; // coarse; World::fitTrunks takes trunk and height of the model
    t.trunkX = x;
    t.trunkZ = z;
    t.height = (def.trunkMin + def.trunkMax) * 0.5f * scale;
    t.crownRadius = def.shade * scale;
    t.blocks = def.blocks;
    t.variant = variant;
    return t;
}

namespace {
// Plants per level (WorldSettings::trees): noise thresholds for the patches where they stand (below: clearing), density
// in them, single ones outside
struct PatchDensity {
    float clearing, full, fill, scattered;
    float chance(float density) const { return smoothstep(clearing, full, density) * fill + scattered; }
};
constexpr PatchDensity kPatchDensity[] = {
    {0.50f, 0.68f, 0.55f, 0.02f}, // sparse
    {0.42f, 0.62f, 0.75f, 0.04f}, // normal (previous world)
    {0.36f, 0.56f, 0.85f, 0.06f}, // dense
    {0.30f, 0.50f, 0.92f, 0.08f}, // very dense
};
} // namespace

std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, const PlantCatalog& plants, const PlantMix& mix,
                             int density) {
    if (mix.empty()) return {}; // nothing grows here
    const PatchDensity& patches = kPatchDensity[std::clamp(density, 0, 3)];
    // Which plant: groves by a slow noise, in them mixed by a hash of the place (not by the random numbers of the
    // distribution: the same places whatever grows there)
    const auto plantAt = [&](float x, float z, float& variant) {
        variant = hashToUnit((int32_t)std::floor(x * 16.0f), (int32_t)std::floor(z * 16.0f), seed + 300);
        return mix.pick(valueNoise(x * 0.02f, z * 0.02f, seed + 200), variant);
    };
    Random rng(seed);
    const Pond& pond = terrain.pond();
    const int cellsPerSide = (int)(2.0f * kCoreHalfSize / kCellSize);

    std::vector<Tree> trees;
    for (int cz = 0; cz < cellsPerSide; ++cz) {
        for (int cx = 0; cx < cellsPerSide; ++cx) {
            float x = -kCoreHalfSize + (cx + rng.uniform()) * kCellSize;
            float z = -kCoreHalfSize + (cz + rng.uniform()) * kCellSize;
            float roll = rng.uniform();

            // Patches and clearings via large-scale noise
            float chance = patches.chance(fbm(x * 0.01f, z * 0.01f, 3, seed + 100));
            if (roll > chance) continue;
            if (x * x + z * z < kSpawnClearRadius * kSpawnClearRadius) continue;
            if (pond.distanceTo(x, z) < pond.maxRadius() + 5.0f) continue;

            float variant;
            const int species = plantAt(x, z, variant);
            const PlantDef& def = plants.plants[(size_t)species];
            const float scale = rng.range(def.sizeMin, def.sizeMax);
            const float rotation = rng.range(0.0f, 2.0f * kPi);
            trees.push_back(makeTree(terrain, plants, species, x, z, scale, rotation, variant));
        }
    }

    // Rest of the valley: the same rules, but every cell with its own random value (from its coordinates) – the core
    // above stays unchanged this way. Plus tree line and no trees on steep slopes.
    const int valleyCells = (int)(2.0f * kValleyHalfSize / kCellSize);
    for (int cz = 0; cz < valleyCells; ++cz) {
        for (int cx = 0; cx < valleyCells; ++cx) {
            const float cellX = -kValleyHalfSize + (float)cx * kCellSize, cellZ = -kValleyHalfSize + (float)cz * kCellSize;
            if (cellX >= -kCoreHalfSize - kCellSize && cellX < kCoreHalfSize && cellZ >= -kCoreHalfSize - kCellSize &&
                cellZ < kCoreHalfSize)
                continue; // core (above)
            Random cell(((uint64_t)(uint32_t)cx << 32 | (uint32_t)cz) ^ ((uint64_t)seed << 20) ^ 0x7EE5u);
            const float x = cellX + cell.uniform() * kCellSize, z = cellZ + cell.uniform() * kCellSize;
            if (std::abs(x) < kCoreHalfSize && std::abs(z) < kCoreHalfSize) continue; // belongs to the core
            const float chance = patches.chance(fbm(x * 0.01f, z * 0.01f, 3, seed + 100));
            if (cell.uniform() > chance) continue;
            if (terrain.heightAt(x, z) > kTreeLine || terrain.normalAt(x, z, 2.0f).y < kMaxSlopeNormalY) continue;
            if (!terrain.water().empty() && terrain.water().shoreDistance(x, z) < 4.0f) continue; // lakes, rivers
            float variant;
            const int species = plantAt(x, z, variant);
            const PlantDef& def = plants.plants[(size_t)species];
            const float scale = cell.range(def.sizeMin, def.sizeMax);
            const float rotation = cell.range(0.0f, 2.0f * kPi);
            trees.push_back(makeTree(terrain, plants, species, x, z, scale, rotation, variant));
        }
    }
    // Tree numbers are uint16 in the network (kMaxPlants): the densest level can give more.
    // Then thin out evenly over the valley (by a hash of the place) instead of cutting the list off – otherwise one
    // edge would stay bare.
    // The core stays untouched. Below the limit (all standard worlds) nothing changes.
    constexpr size_t kMaxTrees = 65000;
    if (trees.size() > kMaxTrees) {
        const size_t core = (size_t)std::ranges::count_if(trees, [](const Tree& t) {
            return std::abs(t.x) < kCoreHalfSize && std::abs(t.z) < kCoreHalfSize;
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
