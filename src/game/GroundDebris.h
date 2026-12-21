#pragma once

#include <vector>
#include "world/PixelGround.h"

struct FlatLayer;
class ScreenSprites;

// Local, decorative rigid fragments of a single cut. The graph supplies the
// clock, including pauses. The server only needs to replicate the actual cut.
class GroundDebris {
public:
    struct Impact {
        float event, elapsed, x, y, radius;
        int count;
        float gravity, speed, lifetime;
        float smallest = .36f, largest = 1.15f; // width of a piece (m)
    };
    void draw(FlatLayer& layer, const PixelGround& ground, const ScreenSprites* atlas, Impact impact);

private:
    struct Piece {
        float x, y, vx, vy, width, height, angle, spin;
        float u, v, du, dv;
        bool picture;
    };
    PixelGround before_;
    float event_ = 0;
    int tick_ = 0;
    uint64_t sampled_ = 0;
    std::vector<Piece> pieces_;
};
