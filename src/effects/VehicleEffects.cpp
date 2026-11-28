#include "effects/VehicleEffects.h"

#include <algorithm>
#include <cmath>

#include "rules/SideScroller.h" // powers

namespace {
constexpr float kRearZ = 1.6f, kRearX = 0.85f;   // m: where the rear wheels are, behind and beside the middle
constexpr float kSmokePerSecond = 46.0f;         // puffs of tire smoke at a full slide
constexpr float kDustPerSecond = 26.0f;          // puffs of dust off the road at speed
constexpr float kSparksPerSecond = 60.0f;        // sparks of a boost
constexpr float kDustFrom = 6.0f;                // m/s: slower than this a car raises no dust
} // namespace

void VehicleEffects::clear() {
    puffs_.clear();
    trails_.clear();
}

void VehicleEffects::emit(const Puff& puff) {
    if (puffs_.size() < kMaxPuffs) puffs_.push_back(puff);
}

void VehicleEffects::track(uint32_t id, const PlayerState& state, float slide, bool onRoad, float dt) {
    Trail& trail = trails_[id];
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const float sy = std::sin(state.yaw), cy = std::cos(state.yaw); // forward = (sy, -cy), right = (cy, sy)
    const Vec3  forward{sy, 0, -cy}, right{cy, 0, sy};
    const Vec3  motion = forward * state.velForward + right * state.velRight;
    const float speed = std::abs(state.velForward);
    auto rearWheel = [&](float side) { return state.feet - forward * kRearZ + right * (side * kRearX) + Vec3{0, 0.15f, 0}; };

    // Tire smoke: while it slides on the road, from both rear wheels, drifting after the car and upwards
    trail.smoke += (state.onGround && onRoad ? slide : 0.0f) * kSmokePerSecond * dt;
    for (; trail.smoke >= 1.0f; trail.smoke -= 1.0f) {
        const float life = 0.7f + 0.3f * u(rng_);
        emit({.pos = rearWheel(u(rng_) > 0 ? 1.0f : -1.0f) + Vec3{u(rng_), 0, u(rng_)} * 0.15f,
              .vel = motion * 0.25f + Vec3{u(rng_) * 0.6f, 0.9f + 0.5f * u(rng_), u(rng_) * 0.6f},
              .life = life, .maxLife = life, .size = 0.35f, .color = {0.78f, 0.78f, 0.8f}, .alpha = 0.42f, .spark = false,
              .seed = 0.5f + 0.5f * u(rng_)});
    }
    // Dust: off the road at speed (grass and earth fly), browner and lower
    const float dusty = state.onGround && !onRoad ? std::clamp((speed - kDustFrom) / 14.0f, 0.0f, 1.0f) : 0.0f;
    trail.dust += dusty * kDustPerSecond * dt;
    for (; trail.dust >= 1.0f; trail.dust -= 1.0f) {
        const float life = 0.9f + 0.3f * u(rng_);
        emit({.pos = rearWheel(u(rng_) > 0 ? 1.0f : -1.0f) + Vec3{u(rng_), 0, u(rng_)} * 0.25f,
              .vel = motion * 0.15f + Vec3{u(rng_) * 0.8f, 0.6f + 0.4f * u(rng_), u(rng_) * 0.8f},
              .life = life, .maxLife = life, .size = 0.45f, .color = {0.52f, 0.44f, 0.31f}, .alpha = 0.36f, .spark = false,
              .seed = 0.5f + 0.5f * u(rng_)});
    }
    // A boost: sparks fly out of the back
    trail.sparks += ((state.powers & kPowerBoost) ? 1.0f : 0.0f) * kSparksPerSecond * dt;
    for (; trail.sparks >= 1.0f; trail.sparks -= 1.0f) {
        const float life = 0.25f + 0.1f * u(rng_);
        emit({.pos = state.feet - forward * 2.3f + right * (u(rng_) * 0.5f) + Vec3{0, 0.36f + 0.1f * u(rng_), 0},
              .vel = motion * 0.4f - forward * (5.0f + 3.0f * u(rng_)) + Vec3{u(rng_), 0.8f + u(rng_), u(rng_)} * 1.2f,
              .life = life, .maxLife = life, .size = 0.07f, .color = {1.0f, 0.62f, 0.22f}, .alpha = 1.0f, .spark = true,
              .seed = 0.5f});
    }
}

void VehicleEffects::update(float dt) {
    for (Puff& p : puffs_) {
        p.life -= dt;
        p.pos = p.pos + p.vel * dt;
        if (p.spark) {
            p.vel.y -= 9.0f * dt; // sparks fall
        } else {
            p.vel = p.vel * std::exp(-2.2f * dt); // smoke comes to rest in the air and spreads
            p.size += 0.9f * dt;
        }
    }
    std::erase_if(puffs_, [](const Puff& p) { return p.life <= 0; });
}

void VehicleEffects::appendParticles(std::vector<ParticleInstance>& out) const {
    for (const Puff& p : puffs_) {
        const float t = std::clamp(p.life / p.maxLife, 0.0f, 1.0f); // 1 = new, 0 = gone
        if (p.spark) {
            out.push_back({.position = p.pos, .size = p.size * (0.5f + 0.5f * t), .color = p.color, .alpha = t,
                           .kind = (float)ParticleKind::Firefly, .angle = 0, .phase = 0, .seed = p.seed});
        } else { // thickest shortly after it appears, then it thins out
            const float thick = std::min(1.0f, (1.0f - t) * 6.0f) * t;
            out.push_back({.position = p.pos, .size = p.size, .color = p.color, .alpha = p.alpha * thick,
                           .kind = (float)ParticleKind::Fog, .angle = 0, .phase = 0, .seed = p.seed});
        }
    }
}
