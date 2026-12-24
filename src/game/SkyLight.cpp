#include "game/SkyLight.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace {

Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

// Sky colors (horizon = also fog, zenith) at three times
struct SkyColors {
    Vec3 horizon, zenith;
};
const SkyColors kDaySky{linearColorFromHex(0xB4BAAE), linearColorFromHex(0x4C74AE)};
const SkyColors kDuskSky{linearColorFromHex(0xD8935E), linearColorFromHex(0x3E4F7C)};
const SkyColors kNightSky{linearColorFromHex(0x18233A), linearColorFromHex(0x070B18)};

// Ambient light (from above / from the ground) during day and night; at night cool and weak but not black – the world
// should stay readable (art design: atmospheric, not a guessing game)
const Vec3 kDayAmbientSky{0.24f, 0.28f, 0.36f}, kDayAmbientGround{0.10f, 0.09f, 0.06f};
const Vec3 kNightAmbientSky{0.06f, 0.08f, 0.15f}, kNightAmbientGround{0.018f, 0.022f, 0.032f};
const Vec3 kDuskAmbientTint{1.15f, 0.9f, 0.8f}; // ambient light slightly warmer in the evening

const Vec3 kNoonSun{0.94f, 0.82f, 0.64f};
const Vec3 kLowSun{1.0f, 0.5f, 0.24f};
const Vec3 kMoonLight{0.24f, 0.29f, 0.45f}; // full moon, without phase

// Path: angle 0 = rise in the east, π/2 = noon
Vec3 orbit(float angle) {
    const Vec3 east{1.0f, 0.0f, 0.0f};
    const Vec3 noon = normalize(Vec3{0.0f, 0.82f, -0.57f});
    return normalize(east * std::cos(angle) + noon * std::sin(angle));
}

} // namespace

Environment environmentAt(const WorldClock& clock) {
    Environment env;
    const Vec3 sun = orbit(clock.sunAngle());
    const Vec3 moon = sun * -1.0f;
    const float sunHeight = sun.y, moonHeight = moon.y; // sine of the height above the horizon

    // How much day it is (dusk reaches a bit below the horizon), how much sunset glow
    const float day = smoothstep(-0.15f, 0.2f, sunHeight);
    const float dusk = smoothstep(-0.16f, 0.0f, sunHeight) * (1.0f - smoothstep(0.04f, 0.32f, sunHeight));

    const SkyColors base{mix(kNightSky.horizon, kDaySky.horizon, day), mix(kNightSky.zenith, kDaySky.zenith, day)};
    env.horizonColor = mix(base.horizon, kDuskSky.horizon, dusk * 0.85f);
    // Ground fog in the valley: dense in the morning (cold air collects down low at night, like the fog banks in
    // Ambience), medium in the evening and at night, only a trace during the day
    const float h = clock.sunHours();
    const float morning = smoothstep(4.0f, 5.5f, h) * (1.0f - smoothstep(8.0f, 10.5f, h));
    const float evening = std::max(smoothstep(18.5f, 21.0f, h), 1.0f - smoothstep(4.0f, 5.5f, h)) * 0.5f;
    env.groundFog = std::max({0.12f, morning, evening});
    env.zenithColor = mix(base.zenith, kDuskSky.zenith, dusk * 0.6f);

    const float moonLit = moonIllumination(clock.moonPhase);
    // Moonlight brightens the night a little too
    const float nightGlow = 0.6f + 0.4f * moonLit * smoothstep(-0.05f, 0.2f, moonHeight);
    Vec3 ambientSky = mix(kNightAmbientSky * nightGlow, kDayAmbientSky, day);
    Vec3 ambientGround = mix(kNightAmbientGround * nightGlow, kDayAmbientGround, day);
    const Vec3 tint = mix(Vec3{1, 1, 1}, kDuskAmbientTint, dusk);
    env.ambientSky = {ambientSky.x * tint.x, ambientSky.y * tint.y, ambientSky.z * tint.z};
    env.ambientGround = {ambientGround.x * tint.x, ambientGround.y * tint.y, ambientGround.z * tint.z};

    if (sunHeight > -0.02f) { // the sun is the main light: goes out at the horizon, flat and reddish
        env.sunDirection = sun;
        env.lightColor = mix(kLowSun, kNoonSun, smoothstep(0.0f, 0.45f, sunHeight)) * smoothstep(-0.02f, 0.12f, sunHeight);
    } else { // moon: cool, weak, depending on the phase
        env.sunDirection = moon;
        env.lightColor = kMoonLight * (moonLit * smoothstep(-0.02f, 0.15f, moonHeight));
    }

    env.sunDisc = sun;
    env.sunVisible = smoothstep(-0.03f, 0.02f, sunHeight);
    env.moonDirection = moon;
    env.moonPhase = clock.moonPhase;
    env.moonVisible = smoothstep(-0.03f, 0.02f, moonHeight);
    env.night = 1.0f - smoothstep(-0.2f, 0.02f, sunHeight);
    return env;
}

void applyRainAndMist(Environment& env, float rain, float mist) {
    env.rain = std::clamp(rain, 0.0f, 1.0f);
    env.mist = std::clamp(mist, 0.0f, 1.0f);
    auto grey = [](const Vec3& c) {
        const float luma = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
        return Vec3{luma, luma, luma};
    };
    // Rain: a darker, flatter day - less sun, a sky of wet grey (a little blue-green kept: the palette's shadows)
    const float r = smoothstep(0.0f, 1.0f, env.rain);
    env.lightColor = env.lightColor * (1.0f - 0.45f * r);
    env.ambientSky = env.ambientSky * (1.0f - 0.2f * r);
    const Vec3 wet = grey(env.horizonColor);
    env.horizonColor = mix(env.horizonColor, Vec3{wet.x * 0.92f, wet.y * 0.98f, wet.z}, 0.6f * r) * (1.0f - 0.15f * r);
    env.zenithColor = mix(env.zenithColor, env.horizonColor * 0.8f, 0.5f * r);
    // Mist: the sky becomes the haze it is seen through; the sun reaches the ground weaker
    const float m = smoothstep(0.0f, 1.0f, env.mist);
    env.zenithColor = mix(env.zenithColor, env.horizonColor, 0.75f * m);
    env.lightColor = env.lightColor * (1.0f - 0.35f * m);
    env.ambientSky = env.ambientSky * (1.0f + 0.15f * m); // scattered light from all sides
}

void applyClouds(Environment& env, float cover, const Wind& wind) {
    env.cloudCover = cover;
    // Clouds move with the wind (kWindCloudSpeed in its slowly turning direction)
    env.cloudOffsetX = -wind.cloudX; // the cloud pattern thus moves in the wind direction
    env.cloudOffsetZ = -wind.cloudZ;
    env.windDirection = wind.direction;
    env.windStrength = wind.strength;
    env.windGustX = wind.gustX;
    env.windGustZ = wind.gustZ;
    env.groundFog *= 1.0f - 0.8f * smoothstep(0.35f, 0.75f, wind.strength); // strong wind blows it away

    // Overcast: sun muted, sky and ambient light grayer and flatter
    const float overcast = smoothstep(0.45f, 1.0f, cover);
    auto grey = [&](const Vec3& c, float amount) {
        const float luma = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
        return mix(c, Vec3{luma, luma, luma} * 1.05f, amount);
    };
    env.lightColor = env.lightColor * (1.0f - 0.55f * overcast);
    env.horizonColor = grey(env.horizonColor, 0.55f * overcast);
    env.zenithColor = grey(env.zenithColor, 0.6f * overcast) * (1.0f - 0.2f * overcast);
    env.ambientSky = grey(env.ambientSky, 0.4f * overcast) * (1.0f + 0.15f * overcast);
}

void applyAtmosphere(Environment& env, const SceneAtmosphere& sky, double seconds) {
    env.cloudOffsetX = (float)(-seconds * sky.driftX);
    env.cloudOffsetZ = (float)(-seconds * sky.driftZ);
    env.cirrus = 0;
    env.horizonColor = sky.horizon;
    env.zenithColor = sky.zenith;
    env.cloudScattering = sky.scattering;
}
