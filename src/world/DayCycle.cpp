#include "world/DayCycle.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "core/Text.h"
#include "math/Math.h"
#include "math/Noise.h"

void WorldClock::advance(float dt) {
    if (stopped) return;
    const bool wasNight = isNight();
    time = std::fmod(time + dt, cycleSeconds());
    if (time < 0) time += cycleSeconds();
    if (!wasNight && isNight()) moonPhase = std::fmod(moonPhase + kMoonStepPerNight, 1.0f);
}

float WorldClock::sunAngle() const {
    if (!isNight()) return kPi * time / daySeconds();
    return kPi + kPi * (time - daySeconds()) / nightSeconds();
}

float WorldClock::hoursOfDay(float rise, float set) const {
    if (!isNight()) return rise + (set - rise) * time / daySeconds();
    return std::fmod(set + (24.0f - (set - rise)) * (time - daySeconds()) / nightSeconds(), 24.0f);
}

WorldClock clockAtHours(float hours, float moonPhase, const WorldClock& base) {
    hours = std::fmod(std::fmod(hours, 24.0f) + 24.0f, 24.0f);
    WorldClock clock = base;
    const float rise = (float)clock.sunrise / 60.0f, set = (float)clock.sunset / 60.0f;
    if (hours >= rise && hours < set) clock.time = (hours - rise) / (set - rise) * clock.daySeconds();
    else clock.time = clock.daySeconds() + (hours >= set ? hours - set : hours + 24.0f - set) / (24.0f - (set - rise)) * clock.nightSeconds();
    clock.moonPhase = moonPhase - std::floor(moonPhase);
    return clock;
}

std::string clockText(const WorldClock& clock) {
    const int minutes = (int)(clock.hours() * 60.0f) % (24 * 60);
    return std::format("{:02}:{:02}", minutes / 60, minutes % 60);
}

std::string moonPhaseName(float phase) {
    phase = phase - std::floor(phase);
    if (phase < 0.04f || phase > 0.96f) return trKey("New moon");
    if (std::abs(phase - 0.5f) < 0.04f) return trKey("Full moon");
    if (std::abs(phase - 0.25f) < 0.04f) return trKey("Waxing half moon");
    if (std::abs(phase - 0.75f) < 0.04f) return trKey("Waning half moon");
    return phase < 0.5f ? trKey("waxing") : trKey("waning");
}

float moonIllumination(float phase) { return 0.5f - 0.5f * std::cos(2.0f * kPi * phase); }

float weatherCirrus(double serverSeconds, uint32_t seed, int weather) {
    // Like weatherClouds, but its own cycle (20 min) and its own random values: cirrus and cumulus change independently
    // of each other
    constexpr double kPeriod = 20.0 * 60.0;
    const double t = serverSeconds / kPeriod;
    const double cell = std::floor(t);
    const float f = (float)(t - cell), u = f * f * (3.0f - 2.0f * f);
    const float a = hashToUnit((int32_t)cell, 0, seed + 991), b = hashToUnit((int32_t)cell + 1, 0, seed + 991);
    const float w = a + (b - a) * u;
    // Below 0.35 no cirrus (about a third of the time), above that increasingly more; overcast: more cirrus
    const float bias = weather == 2 || weather == 3 ? 0.2f : 0.0f;
    return std::clamp((w + bias - 0.35f) / 0.6f, 0.0f, 1.0f);
}

float weatherRain(double serverSeconds, uint32_t seed, int weather) {
    if (weather < 2) return 0.0f; // changeable and mostly sunny: dry (the rules or the debug panel may still let it rain)
    const float clouds = weatherClouds(serverSeconds, seed, weather);
    return weather == 3 ? smoothstep(0.78f, 0.95f, clouds) : 0.4f * smoothstep(0.9f, 1.0f, clouds);
}

float weatherClouds(double serverSeconds, uint32_t seed, int weather) {
    // Smooth noise over time: a new random value every 15 min, crossfaded smoothly in between
    constexpr double kPeriod = 15.0 * 60.0;
    const double t = serverSeconds / kPeriod;
    const double cell = std::floor(t);
    const float f = (float)(t - cell), u = f * f * (3.0f - 2.0f * f);
    const float a = hashToUnit((int32_t)cell, 0, seed + 777), b = hashToUnit((int32_t)cell + 1, 0, seed + 777);
    const float w = a + (b - a) * u;
    // Distribution: often scattered, sometimes clear, sometimes dense (changeable). Mostly sunny: clear to scattered;
    // mostly overcast: scattered to overcast; stormy: like overcast, plus strong wind (weatherWind)
    switch (weather) {
    case 1:  return std::clamp(w * 0.55f - 0.05f, 0.0f, 1.0f);
    case 2:  return std::clamp(0.45f + w * 0.6f, 0.0f, 1.0f);
    case 3:  return std::clamp(0.35f + w * 0.7f, 0.0f, 1.0f);
    default: return std::clamp(w * 1.15f - 0.1f, 0.0f, 1.0f);
    }
}
