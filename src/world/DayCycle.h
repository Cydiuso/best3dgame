#pragma once

#include <algorithm>

#include <cstdint>

#include <string>

#include "world/WorldSettings.h"

// Day and night. The server runs the clock (locally the game) and sends it with every snapshot; so everyone sees the
// same sky. One cycle: day (the sun rises, is highest at noon, sets), then night – lengths according to the world
// settings (default 15 min day, 5 min night; the clock carries them along, setWorld).
// With every night the moon phase advances by a tenth. For trying things out the time can be stopped.
constexpr float kMoonStepPerNight = 0.1f;

struct WorldClock {
    float time = 60.0f;      // s since sunrise, 0..cycleSeconds() (start: morning)
    float moonPhase = 0.5f;  // 0 = new moon, 0.25 = waxing half moon, 0.5 = full moon, 0.75 = waning
    bool  stopped = false;   // debug: time stopped (sun and moon stand still)
    float clouds = -1.0f;    // debug: fixed cloud cover 0..1; < 0 = the weather changes by itself (weatherClouds)
    float cirrus = -1.0f;    // debug: fixed amount of cirrus 0..1; < 0 = changes by itself (weatherCirrus)
    float wind = -1.0f;      // debug: fixed wind strength 0..1; < 0 = changes with the weather (weatherWind in Wind.h)
    // Rain 0 (dry) .. 1 (downpour) and mist 0 (clear) .. 1 (you see a hundred metres) fixed by the rules, the server
    // API or the debug panel; < 0 = with the weather (weatherRain; mist comes only when set - the valley has its ground
    // fog of the morning anyway)
    float rain = -1.0f, mist = -1.0f;
    // How far the wind has carried the clouds (m, horizontally). Run by the server (advanceClouds in Wind.h): the speed
    // depends on the wind strength, and not every client knows a fixed one from the start
    double cloudX = 0, cloudZ = 0;
    // From the world settings (setWorld): weather type, levels for day and night length, sunrise and sunset by the
    // clock (minutes since midnight)
    uint8_t  weather = 0;
    uint16_t dayMinutes = 15, nightMinutes = 5;
    uint16_t sunrise = 6 * 60, sunset = 20 * 60;

    void setWorld(const WorldSettings& s) {
        weather = s.weather;
        dayMinutes = s.dayMinutes;
        nightMinutes = s.nightMinutes;
        sunrise = s.sunrise;
        sunset = s.sunset;
    }
    float daySeconds() const { return (float)dayMinutes * 60.0f; }     // sunrise to sunset
    float nightSeconds() const { return (float)nightMinutes * 60.0f; } // sunset to sunrise
    float cycleSeconds() const { return daySeconds() + nightSeconds(); }

    // Runs on by dt seconds (unless stopped); if night falls during this, the moon phase advances
    void advance(float dt);

    bool  isNight() const { return time >= daySeconds(); }
    // Angle of the sun on its path (radians): 0 = rise in the east, π/2 = noon, π = sunset; the night (π..2π) runs
    // faster than the day because it is shorter
    float sunAngle() const;
    // Time of day for humans: the day runs from the sunrise to the sunset of the landscape
    float hours() const { return hoursOfDay((float)sunrise / 60.0f, (float)sunset / 60.0f); }
    // The same on a day with its sunrise at 6 and its sunset at 20: for all that follows the sun and not the clock (the
    // light and the colors of the sky, ground fog, the animals and sounds of the night)
    float sunHours() const { return hoursOfDay(6.0f, 20.0f); }
    float hoursOfDay(float rise, float set) const; // (rise, set: hours of sunrise and sunset)
};

// Clock at a time of day in hours (0..24, e.g. 22.5 = 22:30), e.g. for --time; day/night length, sunrise and sunset
// from base
WorldClock  clockAtHours(float hours, float moonPhase, const WorldClock& base = {});
std::string clockText(const WorldClock& clock);  // "14:30"
std::string moonPhaseName(float phase);           // "Vollmond", "zunehmend", ...
float       moonIllumination(float phase);         // lit share of the disc, 0 (new moon) .. 1 (full moon)

// Weather: cloud cover 0 (clear) .. 1 (overcast) at server time in s (the same for all players, without network).
// Changes in phases of about a quarter of an hour between clear, scattered and dense clouds. weather =
// WorldSettings::weather shifts that: mostly sunny = rarely more than scattered, mostly overcast/stormy = often dense.
float       weatherClouds(double serverSeconds, uint32_t seed, int weather = 0);
// Cloud cover that currently applies: the fixed one from the debug panel or the weather
inline float cloudCover(const WorldClock& clock, double serverSeconds, uint32_t seed) {
    return clock.clouds >= 0.0f ? clock.clouds : weatherClouds(serverSeconds, seed, clock.weather);
}
// Rain 0 .. 1 at server time: only where the weather brings it - stormy (WorldSettings::weather 3) when the clouds are
// dense, mostly overcast (2) a drizzle under the densest ones, never in the other two
float       weatherRain(double serverSeconds, uint32_t seed, int weather = 0);
inline float rainAmount(const WorldClock& clock, double serverSeconds, uint32_t seed) {
    return clock.rain >= 0.0f ? clock.rain : weatherRain(serverSeconds, seed, clock.weather);
}
inline float mistAmount(const WorldClock& clock) { return std::max(clock.mist, 0.0f); }
// Cirrus clouds (high, thin) 0 (none) .. 1 (many), independent of the cloud cover: change in phases of about 20 min,
// about a third of the time the sky is clear up there
float       weatherCirrus(double serverSeconds, uint32_t seed, int weather = 0);
inline float cirrusAmount(const WorldClock& clock, double serverSeconds, uint32_t seed) {
    return clock.cirrus >= 0.0f ? clock.cirrus : weatherCirrus(serverSeconds, seed, clock.weather);
}
