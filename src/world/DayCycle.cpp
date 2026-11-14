#include "world/DayCycle.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "math/Math.h"
#include "math/Noise.h"

void WorldClock::advance(float dt) {
    if (stopped) return;
    const bool wasNight = isNight();
    time = std::fmod(time + dt, kCycleSeconds);
    if (time < 0) time += kCycleSeconds;
    if (!wasNight && isNight()) moonPhase = std::fmod(moonPhase + kMoonStepPerNight, 1.0f);
}

float WorldClock::sunAngle() const {
    if (!isNight()) return kPi * time / kDaySeconds;
    return kPi + kPi * (time - kDaySeconds) / kNightSeconds;
}

float WorldClock::hours() const {
    constexpr float kDayHours = 14.0f; // 6 bis 20 Uhr
    if (!isNight()) return 6.0f + kDayHours * time / kDaySeconds;
    return std::fmod(20.0f + (24.0f - kDayHours) * (time - kDaySeconds) / kNightSeconds, 24.0f);
}

WorldClock clockAtHours(float hours, float moonPhase) {
    hours = std::fmod(std::fmod(hours, 24.0f) + 24.0f, 24.0f);
    WorldClock clock;
    if (hours >= 6.0f && hours < 20.0f) clock.time = (hours - 6.0f) / 14.0f * kDaySeconds;
    else clock.time = kDaySeconds + (hours >= 20.0f ? hours - 20.0f : hours + 4.0f) / 10.0f * kNightSeconds;
    clock.moonPhase = moonPhase - std::floor(moonPhase);
    return clock;
}

std::string clockText(const WorldClock& clock) {
    const int minutes = (int)(clock.hours() * 60.0f) % (24 * 60);
    return std::format("{:02}:{:02}", minutes / 60, minutes % 60);
}

std::string moonPhaseName(float phase) {
    phase = phase - std::floor(phase);
    if (phase < 0.04f || phase > 0.96f) return "Neumond";
    if (std::abs(phase - 0.5f) < 0.04f) return "Vollmond";
    if (std::abs(phase - 0.25f) < 0.04f) return "zunehmender Halbmond";
    if (std::abs(phase - 0.75f) < 0.04f) return "abnehmender Halbmond";
    return phase < 0.5f ? "zunehmend" : "abnehmend";
}

float moonIllumination(float phase) { return 0.5f - 0.5f * std::cos(2.0f * kPi * phase); }

float weatherCirrus(double serverSeconds, uint32_t seed) {
    // Wie weatherClouds, aber eigener Takt (20 min) und eigene Zufallswerte: Schleier und Haufenwolken wechseln
    // unabhängig voneinander
    constexpr double kPeriod = 20.0 * 60.0;
    const double t = serverSeconds / kPeriod;
    const double cell = std::floor(t);
    const float f = (float)(t - cell), u = f * f * (3.0f - 2.0f * f);
    const float a = hashToUnit((int32_t)cell, 0, seed + 991), b = hashToUnit((int32_t)cell + 1, 0, seed + 991);
    const float w = a + (b - a) * u;
    // Unter 0,35 keine Schleier (etwa ein Drittel der Zeit), darüber zunehmend mehr
    return std::clamp((w - 0.35f) / 0.6f, 0.0f, 1.0f);
}

float weatherClouds(double serverSeconds, uint32_t seed) {
    // Glattes Rauschen über die Zeit: alle 15 min ein neuer Zufallswert, dazwischen weich übergeblendet
    constexpr double kPeriod = 15.0 * 60.0;
    const double t = serverSeconds / kPeriod;
    const double cell = std::floor(t);
    const float f = (float)(t - cell), u = f * f * (3.0f - 2.0f * f);
    const float a = hashToUnit((int32_t)cell, 0, seed + 777), b = hashToUnit((int32_t)cell + 1, 0, seed + 777);
    const float w = a + (b - a) * u;
    // Verteilung: oft locker, manchmal klar, manchmal dicht
    return std::clamp(w * 1.15f - 0.1f, 0.0f, 1.0f);
}
