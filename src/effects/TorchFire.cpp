#include "effects/TorchFire.h"

#include <cmath>

namespace {
constexpr float kLightRadius = 10.0f;                        // m, so weit reicht der Schein
constexpr Vec3  kLightColor{1.0f * 11.0f, 0.48f * 11.0f, 0.15f * 11.0f}; // warmes Orange (linear) x Stärke
constexpr int   kTongues = 3;                                // Flammenzungen, steigen nacheinander auf
constexpr int   kSparks = 2;                                 // Funken

float fract(double x) { return (float)(x - std::floor(x)); }
} // namespace

float torchFlicker(double time, float seed) {
    // drei Wellen mit krummen Verhältnissen: unregelmäßig, aber weich (kein Stroboskop)
    const double t = time + seed * 97.0;
    return 0.88f + 0.07f * (float)std::sin(t * 11.3) + 0.04f * (float)std::sin(t * 23.9 + 1.7) +
           0.03f * (float)std::sin(t * 41.1 + 4.2);
}

void addTorchFire(const TorchFlame& torch, double time, const Vec3& lean, std::vector<ParticleInstance>& particles,
                  std::vector<PointLight>& lights) {
    const float flicker = torchFlicker(time, torch.seed);
    const Vec3 base = torch.position;

    // Licht etwas über der Flamme und leicht zitternd (die Schatten der Halme wandern mit)
    const Vec3 jitter{0.02f * (float)std::sin(time * 9.1 + torch.seed * 30.0), 0.0f,
                      0.02f * (float)std::sin(time * 7.3 + torch.seed * 50.0)};
    lights.push_back({.position = base + Vec3{0, 0.12f, 0} + jitter, .radius = kLightRadius,
                      .color = kLightColor * flicker});

    // Ein ruhiger Kern unten und darüber Zungen, die aufsteigen, schmaler werden und verlöschen
    const float k = (float)ParticleKind::Flame;
    particles.push_back({.position = base + Vec3{0, 0.045f, 0}, .size = 0.075f * flicker, .color = {1, 1, 1},
                         .alpha = 1.0f, .kind = k, .angle = 0, .phase = fract(time * 1.3 + torch.seed), .seed = torch.seed});
    for (int i = 0; i < kTongues; ++i) {
        const float p = fract(time * 1.9 + (double)i / kTongues + torch.seed); // 0 entsteht .. 1 verlischt
        const float side = (float)std::sin((double)i * 2.4 + torch.seed * 10.0) * 0.018f;
        const Vec3 pos = base + Vec3{side, 0.06f + 0.11f * p, side * 0.6f} + lean * (0.06f * p);
        particles.push_back({.position = pos, .size = 0.07f * (1.0f - 0.55f * p), .color = {1, 1, 1},
                             .alpha = std::sin(p * kPi) * 0.9f, .kind = k, .angle = 0,
                             .phase = fract(time * 2.7 + i * 0.37), .seed = torch.seed});
    }
    // Funken: steigen in einer kleinen Spirale auf und glühen aus (wie Leuchtkäfer gezeichnet: reines Licht)
    for (int i = 0; i < kSparks; ++i) {
        const float p = fract(time * 0.55 + i * 0.5 + torch.seed * 3.0);
        const float a = p * 9.0f + (float)i * 3.0f + torch.seed * 20.0f;
        const Vec3 pos = base + Vec3{std::cos(a) * 0.05f * p, 0.12f + 0.7f * p, std::sin(a) * 0.05f * p} + lean * (0.4f * p);
        particles.push_back({.position = pos, .size = 0.012f, .color = {1.0f, 0.45f, 0.1f}, .alpha = (1.0f - p) * 0.9f,
                             .kind = (float)ParticleKind::Firefly, .angle = 0, .phase = 0, .seed = torch.seed});
    }
}
