#pragma once

#include "renderer/Renderer.h"
#include "world/DayCycle.h"
#include "world/Wind.h"

// Sky and light at the time of day: position of sun and moon, color of the light, sky and fog colors.
//
// The sun runs on an inclined arc from the east (+x) over noon (~55° high, direction -z) to the west; the moon stands
// exactly opposite it. The main light source (light and shadows) is the sun while it is above the horizon, otherwise
// the moon – at the border both are almost dark, so the switch does not jump.
// Colors: noon like the former fixed summer afternoon; morning/evening warm, night dark blue. Moonlight cool and weak,
// depending on the phase (new moon: only starlight left).
Environment environmentAt(const WorldClock& clock);

// Enter clouds and wind: cover (cloudCover in DayCycle.h), how far the wind has carried the clouds and the wind for
// trees and grass (Wind.h, from the server time, so the same for everyone). An overcast sky mutes the sun and makes sky
// and light grayer.
void applyClouds(Environment& env, float cover, const Wind& wind);

// Enter rain and mist (rainAmount, mistAmount in DayCycle.h; after applyClouds): rain dims the light and greys the sky,
// mist veils sky and land in the color of the haze (common.glsl fogAmount). Rain needs clouds: under rain the cover is at
// least dense (call with the cover before applyClouds: cloudsUnderRain)
void applyRainAndMist(Environment& env, float rain, float mist);
inline float cloudsUnderRain(float cover, float rain) { return std::max(cover, 0.9f * std::min(rain * 4.0f, 1.0f)); }

// Apply a scene's palette and synchronized cloud motion after the ordinary weather.
void applyAtmosphere(Environment& env, const struct SceneAtmosphere& sky, double seconds);
