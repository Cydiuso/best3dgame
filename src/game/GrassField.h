#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "math/Math.h"
#include "renderer/GrassData.h"
#include "world/Grass.h"

class World;

// Grass around the camera (client only): the valley is too large to generate all grass in advance (millions of tufts),
// so it is streamed in chunks of kGrassChunkSize m (world/Grass.h) when the camera comes close and forgotten again when
// it moves away. Every chunk follows only from its coordinates and the seed – a regenerated chunk looks exactly as
// before (and the same for every player).
//
// Performance: generating costs (terrain height per tuft), hence at most kChunksPerFrame chunks per frame, the nearest
// first; the ring reaches somewhat beyond the view distance so new chunks are ready before you see them.
class GrassField {
public:
    void reset(const World& world, uint32_t seed);
    // Ground covered by objects of the map (Scene::grassBare): no grass there. Another set than before generates the
    // chunks anew
    void setBare(std::vector<GrassBare> bare);
    void setGrowth(const GrassGrowth& growth); // how dense, with flowers or not (likewise)

    // Stream chunks around the camera; true if the tufts changed (then pass data() again)
    bool update(const Vec3& camera);
    const GrassData& data() const { return data_; }

private:
    static constexpr int kChunksPerFrame = 6;

    const World*                                              world_ = nullptr;
    uint32_t                                                  seed_ = 0;
    std::vector<GrassBare>                                    bare_;
    GrassGrowth                                               growth_;
    std::unordered_map<int64_t, std::vector<GrassInstance>>   cache_; // key: chunk coordinates
    std::vector<int64_t>                                      shown_; // chunks in data_, sorted
    GrassData                                                 data_;
};
