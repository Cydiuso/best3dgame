#pragma once

#include <cstdint>

#include "math/Math.h"

class World;

// Was unter den Füßen liegt – für Schrittgeräusche (GameAudio). Dieselben Regeln wie die Bodenfarben in
// shaders/terrain.frag, nur grob: Talgrund nach der Grasmaske (dichtes Gras = Wiese, unter Kronen Laub, sonst Erde),
// am Wasser Schlamm, darin Wasser, in den Bergen Fels, Geröll und Schnee. Steht man über dem Gelände (Stamm, Stumpf,
// Bauteil), ist es Holz.
enum class Surface : uint8_t { Grass, Leaves, Dirt, Gravel, Rock, Snow, Mud, Water, Wood };

Surface surfaceAt(const World& world, const Vec3& feet);
