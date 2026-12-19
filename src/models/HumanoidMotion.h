#pragma once

#include "math/Math.h"

#include <functional>

struct PlayerState;

// Visual state for a rigged humanoid. Local coordinates, metres, looking down -Z.
// The same clock drives the feet, the torso, the first-person grip and the step sounds.
struct HumanoidMotion {
    using Ground = std::function<float(const Vec3&)>;

    struct Foot {
        Vec3 ankle;
        float yaw = 0, pitch = 0;
        bool planted = false;
    };
    Foot feet[2]{{{-0.15f, 0.055f, -0.05f}, -0.11f}, {{0.15f, 0.055f, 0.05f}, 0.11f}};
    float phase = 0; // radians, zero at mid-stance of the left foot
    float move = 0, jog = 0, sprint = 0;
    float lateral = 0, forward = 0;
    float drive = 0, bank = 0, turn = 0;
    float air = 0, tuck = 0, landing = 0;
    float recoil = 0, aim = 0, ready = 0;
    bool footfall = false;

    void fire() { sinceShot_ = 0; }
    void update(const PlayerState& state, float dt, float crouch, const Ground& ground);

private:
    struct Contact {
        Vec3 offset;
        float yaw = 0, floor = 0;
    };
    Contact contacts_[2];
    Vec3 lastFeet_, velocity_;
    float lastYaw_ = 0, fallSpeed_ = 0, impact_ = 0;
    float sinceTouch_ = 1, sinceShot_ = 2, sinceStep_ = 1;
    float raise_ = 0, carry_ = 0;
    int lead_ = 0;
    bool known_ = false, airborne_ = false;
};
