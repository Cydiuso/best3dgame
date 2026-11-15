#include "world/Wind.h"

#include <algorithm>
#include <cmath>

#include "math/Noise.h"
#include "world/DayCycle.h"

namespace {

constexpr double kStrengthPeriod = 12.0 * 60.0; // s: so lange dauert eine Phase der Windstärke
constexpr double kTurnPeriod = 10.0 * 60.0;     // s: langsames Drehen der Richtung (ein Abschnitt)
constexpr double kSwayPeriod = 30.0;            // s: kurzes Pendeln der Richtung
constexpr float  kTurnRange = 1.2f;             // Bogenmaß, ±69° um die Hauptrichtung
constexpr float  kSwayRange = 0.21f;            // Bogenmaß, ±12°
constexpr int    kDriftSteps = 32;              // Simpson-Schritte je Abschnitt (gerade Zahl)

// Zufallswert je Abschnitt, weich übergeblendet (Ableitung an den Grenzen 0: kein Knick)
float smoothHash(double t, double period, uint32_t seed) {
    const double cell = std::floor(t / period);
    const float f = (float)(t / period - cell), u = f * f * (3.0f - 2.0f * f);
    const float a = hashToUnit((int32_t)cell, 0, seed), b = hashToUnit((int32_t)cell + 1, 0, seed);
    return a + (b - a) * u;
}

float windAngle(double t, uint32_t seed, bool slowOnly) {
    const float main = hashToUnit(0, 0, seed + 555) * 2.0f * kPi; // Hauptrichtung der Welt
    float angle = main + (smoothHash(t, kTurnPeriod, seed + 556) - 0.5f) * 2.0f * kTurnRange;
    if (!slowOnly) angle += (smoothHash(t, kSwayPeriod, seed + 557) - 0.5f) * 2.0f * kSwayRange;
    return angle;
}

// Wie hashU in shaders/common.glsl (muss gleich bleiben: Böen auf CPU und GPU an derselben Stelle)
uint32_t hashU(uint32_t x, uint32_t y) {
    uint32_t h = x * 1597334673u ^ y * 3812015801u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

// Wertrauschen, wiederholt sich nach period Zellen (Zweierpotenz) – wie gustNoise in common.glsl
float gustNoise(float x, float y, int period) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = (int)fx, iy = (int)fy;
    const float tx = x - fx, ty = y - fy;
    const float ux = tx * tx * (3.0f - 2.0f * tx), uy = ty * ty * (3.0f - 2.0f * ty);
    const int m = period - 1;
    auto h = [&](int cx, int cy) {
        return (float)hashU((uint32_t)(cx & m), (uint32_t)(cy & m)) * (1.0f / 4294967295.0f);
    };
    const float a = h(ix, iy), b = h(ix + 1, iy), c = h(ix, iy + 1), d = h(ix + 1, iy + 1);
    return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
}

double positiveMod(double v, double m) {
    const double r = std::fmod(v, m);
    return r < 0 ? r + m : r;
}

} // namespace

float weatherWind(double serverSeconds, uint32_t seed, int weather) {
    // Meist eine leichte bis frische Brise (Mitte ~0,3), selten Flaute oder Sturm; "stürmisch": meist kräftig
    const float w = smoothHash(serverSeconds, kStrengthPeriod, seed + 4242);
    if (weather == 3) return std::clamp(0.35f + 0.65f * std::pow(w, 0.8f), 0.0f, 1.0f);
    return std::clamp(0.05f + 0.95f * std::pow(w, 1.8f), 0.0f, 1.0f);
}

float windStrength(const WorldClock& clock, double serverSeconds, uint32_t seed) {
    return clock.wind >= 0.0f ? clock.wind : weatherWind(serverSeconds, seed, clock.weather);
}

Vec3 windDirection(double serverSeconds, uint32_t seed, bool slowOnly) {
    const float a = windAngle(serverSeconds, seed, slowOnly);
    return {std::cos(a), 0.0f, std::sin(a)};
}

float windGust(const Wind& wind, float x, float z) {
    // Das Muster wandert mit dem Wind: an (x, z) liegt jetzt, was um die Verschiebung weiter gegen den Wind lag
    const float px = (x - wind.gustX) / kWindGustCell, pz = (z - wind.gustZ) / kWindGustCell;
    const float n = 0.65f * gustNoise(px, pz, kWindGustCells) +
                    0.35f * gustNoise(px * 2.0f + 0.5f, pz * 2.0f + 0.5f, kWindGustCells * 2);
    return smoothstep(0.35f, 0.75f, n);
}

void advanceClouds(WorldClock& clock, double serverSeconds, uint32_t seed, float dt) {
    const Vec3 dir = windDirection(serverSeconds, seed, true);
    const double step = (double)cloudSpeed(windStrength(clock, serverSeconds, seed)) * dt;
    clock.cloudX = std::fmod(clock.cloudX + dir.x * step, 200000.0);
    clock.cloudZ = std::fmod(clock.cloudZ + dir.z * step, 200000.0);
}

void WindModel::reset(uint32_t seed) {
    seed_ = seed;
    prefix_.clear();
}

void WindModel::drift(double t, double& x, double& z) const {
    t = std::max(t, 0.0);
    const size_t segment = (size_t)std::floor(t / kTurnPeriod);
    // Simpson über [start, end]: Richtung ohne das kurze Pendeln, Geschwindigkeit 1 m/s
    auto integrate = [&](double start, double end, double& ix, double& iz) {
        const double h = (end - start) / kDriftSteps;
        ix = iz = 0;
        for (int i = 0; i <= kDriftSteps; ++i) {
            const double w = (i == 0 || i == kDriftSteps) ? 1.0 : (i % 2 ? 4.0 : 2.0);
            const float a = windAngle(start + h * i, seed_, true);
            ix += w * std::cos(a);
            iz += w * std::sin(a);
        }
        ix *= h / 3.0;
        iz *= h / 3.0;
    };
    if (prefix_.empty()) prefix_ = {0.0, 0.0};
    while (prefix_.size() / 2 <= segment) { // Summen bis zum Beginn dieses Abschnitts nachtragen
        const size_t k = prefix_.size() / 2 - 1;
        double ix, iz;
        integrate(k * kTurnPeriod, (k + 1) * kTurnPeriod, ix, iz);
        prefix_.push_back(prefix_[2 * k] + ix);
        prefix_.push_back(prefix_[2 * k + 1] + iz);
    }
    double ix, iz;
    integrate(segment * kTurnPeriod, t, ix, iz);
    x = prefix_[2 * segment] + ix;
    z = prefix_[2 * segment + 1] + iz;
}

Wind WindModel::at(const WorldClock& clock, double serverSeconds) const {
    Wind w;
    w.direction = windDirection(serverSeconds, seed_);
    w.strength = windStrength(clock, serverSeconds, seed_);
    double x, z;
    drift(serverSeconds, x, z);
    w.gustX = (float)positiveMod(x * kWindGustSpeed, kWindGustPeriod);
    w.gustZ = (float)positiveMod(z * kWindGustSpeed, kWindGustPeriod);
    w.cloudX = (float)clock.cloudX;
    w.cloudZ = (float)clock.cloudZ;
    return w;
}
