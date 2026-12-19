#include "models/HumanoidMotion.h"

#include "models/ModelKit.h"
#include "rules/PlayerMovement.h"

#include <algorithm>
#include <cmath>

namespace {
// Fast attack and a longer recovery, evaluated in seconds even at low frame rates.
float pulse(float seconds, float peak) {
    const float t = seconds / peak;
    return t * std::exp(1.0f - t);
}
} // namespace

void HumanoidMotion::update(const PlayerState& state, float dt, float crouch, const Ground& ground) {
    using modelkit::rotY;
    footfall = false;
    if (dt <= 0) return;
    Vec3 delta = state.feet - lastFeet_;
    if (known_ && length(delta) > 2.5f) *this = {}; // respawn, not a very long step
    const float yawDelta = known_ ? std::remainder(state.yaw - lastYaw_, 2 * kPi) : 0;
    const auto toLocal = rotY(-state.yaw);
    delta.y = 0;
    Vec3 input{state.velRight, 0, -state.velForward};
    Vec3 travelled = toLocal * delta;
    // Measure the rendered displacement, including strafing along a wall. Do not
    // mistake a network correction or a moving platform for a sprint.
    if (!ground && length(delta) == 0) {
        travelled = input * dt; // in-place animation previews
    } else if (known_) {
        const float distance = length(travelled);
        input = travelled * std::min(1.0f / dt, length(input) / std::max(distance, 0.00001f));
    }

    const float response = 1 - std::exp(-16 * dt);
    const Vec3 accel = input - rotY(-yawDelta) * velocity_;
    drive += (std::clamp(-accel.z * 0.28f, -1.0f, 1.0f) - drive) * response;
    bank += (std::clamp(accel.x * 0.28f, -1.0f, 1.0f) - bank) * response;
    turn += (std::clamp(yawDelta / (dt * 4), -1.0f, 1.0f) - turn) * response;
    velocity_ = velocity_ + (input - velocity_) * (1 - std::exp(-22 * dt));
    const float speed = length(velocity_);
    // At a reversal, pass through a narrow stance instead of flipping the
    // stride and both knees to the other side in a single frame.
    const float inv = 1 / std::max(speed, 1.45f);
    lateral += (velocity_.x * inv - lateral) * response;
    forward += (-velocity_.z * inv - forward) * response;
    move += (smoothstep(0.06f, 1.25f, speed) - move) * response;
    jog = smoothstep(1.6f, 4.5f, speed);
    sprint = smoothstep(5.5f, 10.5f, speed);

    // One recoil impulse per shot. Hold the sight picture between shots, then lower the arms.
    sinceShot_ = std::min(sinceShot_ + dt, 2.0f);
    recoil = pulse(sinceShot_, 0.033f) - 0.16f * pulse(sinceShot_, 0.105f);
    raise_ = std::clamp(raise_ + dt * (sinceShot_ < 0.96f ? 8.0f : -2.1f), 0.0f, 1.0f);
    aim = smoothstep(0, 1, raise_);
    // Carry a pistol with two hands while jogging. Free the off-hand to pump in a sprint.
    if (state.onGround) {
        const float carry = smoothstep(0.2f, 1.7f, speed) * smoothstep(10.0f, 7.0f, speed);
        carry_ += std::clamp(carry - carry_, -dt * 4.5f, dt * 5.5f);
    }
    ready = std::max(aim, smoothstep(0, 1, carry_));

    // Keep the leading knee across takeoff, unfold on descent and restart with a
    // supporting leg. The depth of the following compression depends on the fall.
    const bool landed = airborne_ && state.onGround;
    if (!state.onGround) {
        if (!airborne_) lead_ = std::sin(phase) < 0 ? 0 : 1;
        fallSpeed_ = std::max(fallSpeed_, -state.velY);
    } else if (landed) {
        impact_ = smoothstep(1.0f, 9.0f, fallSpeed_);
        sinceTouch_ = 0;
        fallSpeed_ = 0;
    }
    sinceTouch_ = std::min(sinceTouch_ + dt, 1.0f);
    landing = impact_ * pulse(sinceTouch_, 0.074f);
    air += ((state.onGround ? 0.0f : 1.0f) - air) * (1 - std::exp(-18 * dt));
    const float airborneTuck = smoothstep(-5.4f, 0.4f, state.velY) * (0.54f + 0.46f * smoothstep(8, 1, state.velY));
    tuck += ((state.onGround ? 0.0f : airborneTuck) - tuck) * response;

    // Cadence is in two-step cycles/s. Faster running adds a flight phase
    // instead of spinning the legs faster than a human can move them.
    const float cadence = std::min(speed / 1.34f, 0.90f + 0.12f * speed + 0.28f * jog);
    const float rate = std::min(2.35f, cadence + 0.15f * std::abs(lateral));
    const float pivot = std::abs(turn) * (1 - move);

    const float across = std::abs(lateral);
    const float width = 0.15f - 0.044f * move + 0.135f * across + 0.044f * crouch;
    // Shorten the contact window before the inner boot would cross the other
    // track. Clamping the foot itself would drag it sideways during contact.
    const float reach = std::min(0.32f + 0.045f * jog + 0.025f * sprint,
                                 (width - 0.084f) / std::max(across, 0.01f));
    const float cycle = speed / std::max(rate, 0.01f);
    const float support = std::min(2 * reach / std::max(cycle, 0.01f), 0.56f);
    const float halfStep = 0.5f * support * cycle * move;
    if (landed) phase = (lead_ - 0.64f * support) * kPi;
    else if (state.onGround)
        phase = std::remainder(phase + 2 * kPi * dt * std::max(rate, pivot * 1.65f), 2 * kPi);
    sinceStep_ = std::min(sinceStep_ + dt, 1.0f);
    const auto heading = rotY(state.yaw);
    for (int i = 0; i < 2; ++i) {
        const float side = i ? 1.0f : -1.0f;
        const float t = phase / (2 * kPi) + i * 0.5f + support * 0.5f;
        const float step = t - std::floor(t);
        const float swing = std::max(0.0f, (step - support) / (1 - support));
        const float lift = std::sin(kPi * swing);
        const float push = std::sin(2 * kPi * swing);
        // The heel trails the hip early in recovery. Bring the knee through
        // before extending the lower leg and drawing the foot back to land.
        const float stride = step < support ? 1 - 2 * step / support
            : 2 * smoothstep(0.11f, 0.90f, swing) - 1 - 0.16f * push;
        const float travel = halfStep * stride;
        const float height = lift * ((0.09f + jog * (0.13f + 0.073f * push) + 0.08f * sprint)
                                      * move * (1 - 0.42f * across) + 0.056f * pivot);
        const float toe = move * lift * (0.16f - (0.60f + 0.82f * jog) * smoothstep(0.78f, 0.24f, swing))
                          * (0.25f + 0.75f * forward);
        Vec3 target{side * width + travel * lateral, height,
                    -travel * forward + side * (0.05f * (1 - move) + 0.095f * across)};
        const float angle = side * 0.11f + lateral * (0.38f + 0.22f * sprint);
        auto& foot = feet[i];
        auto& contact = contacts_[i];
        const bool planted = state.onGround && (step < support || (move + pivot < 0.04f));
        // Retain a contact in world space through changes of speed and heading.
        // Release unreachable contacts and fade the correction through toe-off.
        if (planted && foot.planted) {
            Vec3 error = rotY(-yawDelta) * foot.ankle - travelled - target;
            error.y = 0;
            const float twist = foot.yaw - yawDelta - angle;
            contact.offset = error * std::min(1.0f, 0.15f / std::max(length(error), 0.001f));
            contact.yaw = std::clamp(twist, -0.55f, 0.55f);
        } else {
            // Even when a change of direction shortens a swing, unwind the
            // old plant over time. Do not snap to the new heading at takeoff.
            const float unwind = std::exp(-26 * dt);
            contact.offset = contact.offset * unwind;
            contact.yaw *= unwind;
        }
        target = target + contact.offset;
        // Keep the boots on separate tracks, including during a reversal.
        target.x = side * std::max(0.082f, side * target.x);
        foot.yaw = angle + contact.yaw;
        // A short contact at sprint speed can fall entirely between two frames.
        const bool crossed = step < rate * dt;
        if (state.onGround && (planted || crossed) && !foot.planted && known_ && !landed &&
            move > 0.4f && sinceStep_ > 0.13f) {
            footfall = true;
            sinceStep_ = 0;
        }
        foot.planted = planted;

        const bool leading = i == lead_;
        const Vec3 jump{side * 0.16f, leading ? 0.036f + 0.24f * tuck : 0.08f + 0.06f * tuck,
                        leading ? -0.15f - 0.055f * tuck : 0.09f + 0.20f * tuck};
        if (planted) {
            target.y = 0;
            foot.pitch = 0;
        } else {
            target = target + (jump - target) * air;
            foot.pitch = toe * (1 - air) - air * (leading ? 0.23f : 0.58f) * tuck;
        }
        // Cast from the foot rather than the pelvis so each knee can take a different stair.
        float floor = 0;
        if (ground && state.onGround && !state.lying) {
            const Vec3 probe = state.feet + heading * Vec3{target.x, 0, target.z};
            const float rise = ground(probe) - state.feet.y;
            if (std::abs(rise) <= kStepUp) floor = rise;
        }
        contact.floor += (floor - contact.floor) * (1 - std::exp(-35 * dt));
        // Roll about the low edge of the sole, never through the floor.
        const float tilt = std::sin(foot.pitch);
        target.y += 0.055f * std::cos(foot.pitch) + std::max(0.09f * tilt, -0.20f * tilt) + contact.floor;
        foot.ankle = target;
    }
    lastFeet_ = state.feet;
    lastYaw_ = state.yaw;
    airborne_ = !state.onGround;
    known_ = true;
}
