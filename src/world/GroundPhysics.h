#pragma once

#include <memory>

class PixelGround;

// One upright rigid body, or a ball that rolls, against the current 2D terrain. All persistent state lives in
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

    // A round body: it rolls down slopes and over edges, up a ramp as far as its pace carries it, and jumps off
    struct Ball {
        double x, y;   // its middle, metres
        double vx, vy; // m/s
    };
    struct BallSettings {
        double radius, seconds, gravity;
        double bounce;  // share of the speed into the ground it leaves it with, 0..1
        double rolling; // rolling resistance as a share of its weight: 0 rolls for ever, 0.1 grass, 0.5 deep snow. It stays
                        // lying on a slope of up to about atan(1.4 x rolling)
    };
    struct BallResult {
        Ball   ball;
        bool   touching = false; // it lay on the ground at the end of the step
        double strike = 0;       // the hardest hit against the ground in this step, m/s into it
        double turned = 0;       // degrees it rolled, positive to the right (clockwise); in the air it only flies
        bool   resting = false;
    };
    static BallResult roll(const PixelGround& ground, Ball ball, BallSettings settings);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
