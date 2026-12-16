#include "effects/TorchFire.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kLightRadius = 10.0f;                        // m, the glow reaches this far
constexpr Vec3  kLightColor{1.0f * 11.0f, 0.48f * 11.0f, 0.15f * 11.0f}; // warm orange (linear) x strength
constexpr int   kTongues = 3;                                // flame tongues, rise one after the other
constexpr int   kSparks = 2;                                 // sparks

float fract(double x) { return (float)(x - std::floor(x)); }
} // namespace

float torchFlicker(double time, float seed) {
    // three waves with odd ratios: irregular but smooth (no strobe)
    const double t = time + seed * 97.0;
    return 0.88f + 0.07f * (float)std::sin(t * 11.3) + 0.04f * (float)std::sin(t * 23.9 + 1.7) +
           0.03f * (float)std::sin(t * 41.1 + 4.2);
}

void addTorchFire(const TorchFlame& torch, double time, const Vec3& lean, std::vector<ParticleInstance>& particles,
                  std::vector<PointLight>& lights) {
    const float flicker = torchFlicker(time, torch.seed);
    const Vec3 base = torch.position;

    // Light somewhat above the flame and slightly trembling (the shadows of the stalks move with it)
    const Vec3 jitter{0.02f * (float)std::sin(time * 9.1 + torch.seed * 30.0), 0.0f,
                      0.02f * (float)std::sin(time * 7.3 + torch.seed * 50.0)};
    lights.push_back({.position = base + Vec3{0, 0.12f, 0} + jitter, .radius = kLightRadius,
                      .color = kLightColor * flicker});

    // A calm core at the bottom and tongues above it that rise, get narrower and die out
    const float k = (float)ParticleKind::Flame;
    particles.push_back({.position = base + Vec3{0, 0.045f, 0}, .size = 0.075f * flicker, .color = {1, 1, 1},
                         .alpha = 1.0f, .kind = k, .angle = 0, .phase = fract(time * 1.3 + torch.seed), .seed = torch.seed});
    for (int i = 0; i < kTongues; ++i) {
        const float p = fract(time * 1.9 + (double)i / kTongues + torch.seed); // 0 appears .. 1 dies out
        const float side = (float)std::sin((double)i * 2.4 + torch.seed * 10.0) * 0.018f;
        const Vec3 pos = base + Vec3{side, 0.06f + 0.11f * p, side * 0.6f} + lean * (0.06f * p);
        particles.push_back({.position = pos, .size = 0.07f * (1.0f - 0.55f * p), .color = {1, 1, 1},
                             .alpha = std::sin(p * kPi) * 0.9f, .kind = k, .angle = 0,
                             .phase = fract(time * 2.7 + i * 0.37), .seed = torch.seed});
    }
    // Sparks: rise in a small spiral and burn out (drawn like fireflies: pure light)
    for (int i = 0; i < kSparks; ++i) {
        const float p = fract(time * 0.55 + i * 0.5 + torch.seed * 3.0);
        const float a = p * 9.0f + (float)i * 3.0f + torch.seed * 20.0f;
        const Vec3 pos = base + Vec3{std::cos(a) * 0.05f * p, 0.12f + 0.7f * p, std::sin(a) * 0.05f * p} + lean * (0.4f * p);
        particles.push_back({.position = pos, .size = 0.012f, .color = {1.0f, 0.45f, 0.1f}, .alpha = (1.0f - p) * 0.9f,
                             .kind = (float)ParticleKind::Firefly, .angle = 0, .phase = 0, .seed = torch.seed});
    }
}

void addLampLight(const TorchFlame& lamp, float reach, std::vector<PointLight>& lights) {
    constexpr Vec3 kLampColor{1.0f, 0.95f, 0.84f}; // a warm white bulb, a little cooler than the fire
    lights.push_back({.position = lamp.position + lamp.beam * 0.15f, .radius = 1.6f, .color = kLampColor * 1.2f});
    // the pool stops half a metre before what it hits, so it lights that surface and not its back
    const float d = std::clamp(reach - 0.5f, 0.4f, kLampRange);
    const float near = 1.0f - d / kLampRange;
    lights.push_back({.position = lamp.position + lamp.beam * d, .radius = 2.5f + 0.22f * d,
                      .color = kLampColor * (3.0f + 9.0f * near * near)});
}
