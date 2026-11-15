#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

#include <algorithm>

// Gras dünnt mit der Entfernung aus, statt an einer Linie zu enden: jeder Büschel hat einen festen Rang 0..1 (das
// Drehungs-Byte, die Büschel eines Stücks liegen danach sortiert), und in der Entfernung d zur Kamera bleiben nur die
// mit Rang < grassKeep(d). Die übrigen bleiben voll groß (grass.vert). Ferne Stücke zeichnen so nur den vorderen Teil
// ihrer Büschel – das spart echte Vertex-Arbeit. Den Rest übernimmt der Boden: terrain.frag färbt die Wiese im selben
// Maß wie Gras ein (gleiche Kurve grassKeep in common.glsl).
constexpr float kGrassThinStart = 15.0f; // m: bis hier volle Dichte
constexpr float kGrassThinEnd = 75.0f;   // m: hier ist kein Büschel mehr übrig
constexpr float kGrassDrawDistance = kGrassThinEnd + 1.0f;
// Ein Büschel verschwindet nicht schlagartig, sondern schrumpft, während grassKeep um so viel unter seinen Rang fällt
// (Rang = Byte / 255 * (1 - kGrassRankFade): bei voller Dichte steht auch der letzte ganz)
constexpr float kGrassRankFade = 0.08f;

// Anteil der Büschel, der in der Entfernung d (m) noch steht. Wie grassKeep in shaders/common.glsl. Die Shader nehmen
// die Entfernung im Raum, GrassRenderer die waagrechte (nie größer: es wird höchstens zu viel gezeichnet, nie zu wenig).
inline float grassKeep(float d) {
    const float t = std::clamp((d - kGrassThinStart) / (kGrassThinEnd - kGrassThinStart), 0.0f, 1.0f);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

// Eine Stelle, an der Gras zur Seite gedrückt wird (effects/GrassTrail: Figuren und ihre Spur). strength 1 = ganz
// niedergedrückt .. 0 = steht wieder. Höchstens kMaxGrassBenders je Frame (FrameLight.grassBenders in common.glsl).
struct GrassBender {
    Vec3  position; // m, Fußpunkt
    float strength;
};
constexpr int kMaxGrassBenders = 64;

// Ein Grasbüschel = 3 gekreuzte Sprites. Muss zu den Eingängen von grass.vert passen.
struct GrassInstance {
    Vec3    position;  // Fußpunkt auf dem Boden
    uint8_t rotation;  // 0..255: Rang beim Ausdünnen (grassKeep), daraus mit dem Ort auch die Drehung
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
