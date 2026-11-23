#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "renderer/GrassData.h"

class Terrain;

// Grass gives way to figures: every figure (own, other players, NPCs) leaves a short trail of footprints. Under the
// feet the grass is pressed fully aside, behind the figure it rises again within a few seconds. grass.vert bends every
// tuft away from the points (FrameLight.grassBenders).
// Visuals only and only from the positions every client knows anyway – the same for everyone, without network.
class GrassTrail {
public:
    struct Walker {
        uint32_t id;   // constant per figure (trail assignment)
        Vec3     feet; // m
    };

    // Once per frame: current figures, time (s), camera (the nearest points count if there are too many)
    void update(std::span<const Walker> walkers, float time, const Vec3& camera, const Terrain& terrain);
    void clear() { trails_.clear(); benders_.clear(); }

    std::span<const GrassBender> benders() const { return benders_; }

private:
    struct Step {
        Vec3  position;
        float time;
    };
    struct Trail {
        uint32_t          id;
        Vec3              feet;
        bool              onGround = false;
        bool              seen = false;
        std::vector<Step> steps; // oldest first
    };
    std::vector<Trail>       trails_;
    std::vector<GrassBender> benders_;
};
