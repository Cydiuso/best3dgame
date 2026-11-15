#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

// Bis hierhin wird Gras gezeichnet; grass.vert lässt die Büschel davor auf 0 schrumpfen (kFadeEnd)
constexpr float kGrassDrawDistance = 55.0f;

// Ein Grasbüschel = 3 gekreuzte Sprites. Muss zu den Eingängen von grass.vert passen.
struct GrassInstance {
    Vec3    position;  // Fußpunkt auf dem Boden
    uint8_t rotation;  // 0..255 -> 0..2π
    uint8_t scale;     // 0..255 -> Größe 0,6..1,4
    uint8_t occlusion; // 0..255 -> Verdeckung 0..1 (1 = frei)
    uint8_t tint;      // Bits 0-5: Helligkeitsvariation (0..63), Bits 6-7: GrassKind
};

// Art eines Büschels (grass.vert, grass.frag: Höhe, Breite, Halme, Farbe)
enum class GrassKind : uint8_t {
    Short = 0,  // kurzes Bodengras: niedrig, bildet die Grundfläche
    Medium = 1, // mittlere Büschel
    Tall = 2,   // hohe Horste, graugrün, in Gruppen
    Flower = 3, // Halme mit kleinen Blüten, in Flecken
};
static_assert(sizeof(GrassInstance) == 16, "GrassInstance muss dicht gepackt sein");

// Zusammenhängender Block von Büscheln in einem Rechteck; Einheit fürs Culling
struct GrassChunk {
    float    minX, minZ, maxX, maxZ;
    uint32_t firstInstance;
    uint32_t instanceCount;
};

struct GrassData {
    std::vector<GrassInstance> instances; // nach Chunks sortiert
    std::vector<GrassChunk>    chunks;
};
