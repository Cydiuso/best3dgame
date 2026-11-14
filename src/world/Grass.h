#pragma once

#include <cstdint>
#include <vector>

#include "renderer/GrassData.h"

class OcclusionMap;
class Terrain;

constexpr float kGrassChunkSize = 8.0f; // m, Kantenlänge eines Stücks (Einheit fürs Nachladen und Culling)

// Grasbüschel eines Stücks (Ecke bei cx * kGrassChunkSize, cz * kGrassChunkSize). Hängt nur von den Koordinaten und
// dem Seed ab – so lässt sich jedes Stück unabhängig erzeugen, wenn die Kamera in die Nähe kommt (game/GrassField).
// Lichtere und dichtere Stellen; kein Gras im Wasser, auf dem Uferschlamm, an steilen Hängen und hoch am Berg.
void generateGrassChunk(const Terrain& terrain, const OcclusionMap& occlusion, int cx, int cz, uint32_t seed,
                        std::vector<GrassInstance>& out);
