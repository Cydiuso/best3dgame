#pragma once

#include <memory>

class PixelGround;

// One upright rigid body against the current 2D terrain. All persistent state lives in
// the caller, so a saved set of positions and velocities is enough to resume a simulation.
class GroundPhysics {
public:
    struct Body {
        double x, y;   // centre of the feet, metres
        double vx, vy; // m/s, positive y points up
    };
    struct Settings {
        double halfWidth, height, seconds, gravity, bounce, friction;
    };
    struct Result {
        Body body;
        bool resting;
    };

    GroundPhysics();
    ~GroundPhysics();
    Result step(const PixelGround& ground, Body body, Settings settings);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
