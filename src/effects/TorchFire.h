#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"
#include "renderer/LightData.h"
#include "renderer/ParticleData.h"

// Feuer einer Fackel: ein paar züngelnde Flammen, aufsteigende Funken und das flackernde Licht (Punktlicht).
// Rein optisch und nur aus Lage, Serverzeit und einem Zufallswert je Fackel gerechnet – bei allen Spielern gleich,
// ohne Netzwerk. Wer eine Fackel trägt, steht in der Ausrüstung (kSlotTool), und die kennt jeder Client.
struct TorchFlame {
    Vec3  position; // Mitte der Flamme (Weltkoordinaten, aus dem Figurenmodell)
    float seed;     // 0..1, je Fackel fest (z. B. aus der Spielernummer): Fackeln flackern nicht im Gleichtakt
};

// Hängt Teilchen und Licht einer Fackel an. time = Serverzeit (s), lean = Wind (Richtung x Stärke, waagerecht):
// neigt die Flammen.
void addTorchFire(const TorchFlame& torch, double time, const Vec3& lean, std::vector<ParticleInstance>& particles,
                  std::vector<PointLight>& lights);

// Helligkeit des Fackellichts (um 1), für Licht und Flammen gleich
float torchFlicker(double time, float seed);

// Zufallswert einer Fackel aus der Spielernummer: auf allen Clients gleich
inline float torchSeed(uint8_t playerId) { return (float)((playerId * 37u + 11u) % 101u) / 101.0f; }
