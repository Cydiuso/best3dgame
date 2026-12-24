#include "game/GrassField.h"

#include <algorithm>
#include <cmath>

#include "world/Grass.h"
#include "world/World.h"

namespace {
int64_t keyOf(int cx, int cz) { return ((int64_t)cx << 32) | (uint32_t)cz; }
int     keyX(int64_t key) { return (int)(key >> 32); }
int     keyZ(int64_t key) { return (int)(uint32_t)key; }

constexpr float kShowRadius = kGrassDrawDistance + 6.0f; // m: chunks whose center is this close are shown
constexpr float kLoadRadius = kShowRadius + 16.0f;       // m: generated this far in advance
constexpr float kForgetRadius = kLoadRadius + 40.0f;     // m: forgotten farther away
} // namespace

void GrassField::reset(const World& world, uint32_t seed) {
    world_ = &world;
    seed_ = seed;
    cache_.clear();
    shown_.clear();
    data_ = {};
}

void GrassField::setBare(std::vector<GrassBare> bare) {
    if (bare == bare_) return;
    bare_ = std::move(bare);
    cache_.clear(); // (the next update generates the chunks around the camera anew)
    shown_.clear();
}

void GrassField::setGrowth(const GrassGrowth& growth) {
    if (growth == growth_) return;
    growth_ = growth;
    cache_.clear();
    shown_.clear();
}

bool GrassField::update(const Vec3& camera) {
    if (!world_) return false;
    const float c = kGrassChunkSize;
    auto centerDistance = [&](int cx, int cz) {
        return std::hypot(((float)cx + 0.5f) * c - camera.x, ((float)cz + 0.5f) * c - camera.z);
    };

    // Missing chunks in the loading circle, the nearest first; only a few per frame
    const int x0 = (int)std::floor((camera.x - kLoadRadius) / c), x1 = (int)std::floor((camera.x + kLoadRadius) / c);
    const int z0 = (int)std::floor((camera.z - kLoadRadius) / c), z1 = (int)std::floor((camera.z + kLoadRadius) / c);
    std::vector<std::pair<float, int64_t>> missing;
    std::vector<int64_t> wanted;
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            const float d = centerDistance(cx, cz);
            if (d > kLoadRadius) continue;
            if (!cache_.contains(keyOf(cx, cz))) missing.push_back({d, keyOf(cx, cz)});
            else if (d <= kShowRadius) wanted.push_back(keyOf(cx, cz));
        }
    std::ranges::sort(missing);
    // What already lies clearly in the picture right away (after loading, after a jump); the edge bit by bit
    for (size_t i = 0; i < missing.size() && (i < (size_t)kChunksPerFrame || missing[i].first < kShowRadius - 15.0f); ++i) {
        const int64_t key = missing[i].second;
        std::vector<GrassInstance>& instances = cache_[key];
        generateGrassChunk(world_->terrain(), world_->occlusion(), keyX(key), keyZ(key), seed_, instances, bare_, growth_);
        if (missing[i].first <= kShowRadius) wanted.push_back(key);
    }

    // Forget far-away chunks
    std::erase_if(cache_, [&](const auto& entry) { return centerDistance(keyX(entry.first), keyZ(entry.first)) > kForgetRadius; });

    std::ranges::sort(wanted);
    if (wanted == shown_) return false;
    shown_ = std::move(wanted);
    data_.instances.clear();
    data_.chunks.clear();
    for (int64_t key : shown_) {
        const std::vector<GrassInstance>& instances = cache_[key];
        if (instances.empty()) continue;
        const float minX = (float)keyX(key) * c, minZ = (float)keyZ(key) * c;
        data_.chunks.push_back({minX, minZ, minX + c, minZ + c, (uint32_t)data_.instances.size(),
                                (uint32_t)instances.size()});
        data_.instances.insert(data_.instances.end(), instances.begin(), instances.end());
    }
    return true;
}
