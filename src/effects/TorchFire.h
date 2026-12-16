#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"
#include "renderer/LightData.h"
#include "renderer/ParticleData.h"

// Light held in the hand: the fire of a torch (a few licking flames, rising sparks and the flickering light) or the beam
// of a lamp (a flashlight).
// Visuals only, computed only from position, gaze, server time and a random value per torch – the same for all
// players, without network. Who carries a light is in the equipment (kSlotTool), and every client knows that.
struct TorchFlame {
    Vec3  position; // center of the flame or the lens of the lamp (world coordinates, from the figure model)
    float seed;     // 0..1, fixed per torch (e.g. from the player number): torches do not flicker in sync
    Vec3  beam{};   // a lamp: where it shines (unit vector, the gaze of its holder); zero = a flame
};

// Appends the light of a lamp: a faint glow at the lens and a pool of light where the beam lands, reach m ahead
// (the caller finds it: ground, wall) - point lights, there is no spot light. Cool white, smaller and brighter near
void addLampLight(const TorchFlame& lamp, float reach, std::vector<PointLight>& lights);
constexpr float kLampRange = 22.0f; // m, the beam reaches no farther

// Appends particles and light of a torch. time = server time (s), lean = wind (direction x strength, horizontal): tilts
// the flames.
void addTorchFire(const TorchFlame& torch, double time, const Vec3& lean, std::vector<ParticleInstance>& particles,
                  std::vector<PointLight>& lights);

// Brightness of the torch light (around 1), the same for light and flames
float torchFlicker(double time, float seed);

// Random value of a torch from the player number: the same on all clients
inline float torchSeed(uint8_t playerId) { return (float)((playerId * 37u + 11u) % 101u) / 101.0f; }
