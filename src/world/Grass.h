#pragma once

#include <cstdint>
#include <vector>

#include "renderer/GrassData.h"

class OcclusionMap;
class Terrain;

constexpr float kGrassChunkSize = 8.0f; // m, Kantenlänge eines Stücks (Einheit fürs Nachladen und Culling)

// Wie dicht Gras an (x, z) wächst, 0 = kahl .. 1 = dicht. occlusion = Verdeckung unter Kronen (1 = frei).
// Gemeinsame Maske für Gras und Boden: das Gelände bekommt sie je Gitterpunkt mit (Terrain::buildRenderData) und zeigt
// dort, wo kaum Gras wächst, Erde und Waldboden – so passen kahle Stellen im Gras und im Boden genau zusammen.
// Zwei Teile: open = Flecken dicht/lückig/kahl (Rauschen), light = genug Licht unter den Kronen (1 = frei);
// grassCover = open * (0,08 + 0,92 * light)
struct GrassMask {
    float open;
    float light;
};
GrassMask grassMask(float x, float z, float occlusion, uint32_t seed);
float     grassCover(float x, float z, float occlusion, uint32_t seed);

// Grasbüschel eines Stücks (Ecke bei cx * kGrassChunkSize, cz * kGrassChunkSize). Hängt nur von den Koordinaten und
// dem Seed ab – so lässt sich jedes Stück unabhängig erzeugen, wenn die Kamera in die Nähe kommt (game/GrassField).
// Lichtere und dichtere Stellen; kein Gras im Wasser, auf dem Uferschlamm, an steilen Hängen und hoch am Berg.
void generateGrassChunk(const Terrain& terrain, const OcclusionMap& occlusion, int cx, int cz, uint32_t seed,
                        std::vector<GrassInstance>& out);
