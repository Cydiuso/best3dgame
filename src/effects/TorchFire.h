#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"
#include "renderer/LightData.h"
#include "renderer/ParticleData.h"

// Fire of a torch: a few licking flames, rising sparks and the flickering light (point light).
// Visuals only, computed only from position, server time and a random value per torch – the same for all players,
// without network. Who carries a torch is in the equipment (kSlotTool), and every client knows that.
struct TorchFlame {
    Vec3  position; // center of the flame (world coordinates, from the figure model)
    float seed;     // 0..1, fixed per torch (e.g. from the player number): torches do not flicker in sync
};

// Appends particles and light of a torch. time = server time (s), lean = wind (direction x strength, horizontal): tilts
// the flames.
void addTorchFire(const TorchFlame& torch, double time, const Vec3& lean, std::vector<ParticleInstance>& particles,
                  std::vector<PointLight>& lights);

// Brightness of the torch light (around 1), the same for light and flames
float torchFlicker(double time, float seed);

// Random value of a torch from the player number: the same on all clients
inline float torchSeed(uint8_t playerId) { return (float)((playerId * 37u + 11u) % 101u) / 101.0f; }
