#version 450
#extension GL_GOOGLE_include_directive : require

// Gelände-Schattenkarte (src/renderer/lighting/TerrainShadow.h): je Pixel der Karte die Höhe, ab der dort die Sonne
// (bzw. der Mond) über die Berge kommt, und wie weit der verdeckende Berg entfernt ist (für den weichen Rand).
// Ein Punkt in Höhe y ist beschienen, wenn für jede waagrechte Strecke t Richtung Sonne gilt:
//   y + t * Steigung > Gelände(t)      also     y > max über t (Gelände(t) - t * Steigung) = Schattenhöhe
// Abgetastet wird in wachsenden Schritten (nah fein, fern grob) bis dorthin, wo der Strahl über jedem Gipfel liegt.
// Kurze Strecken (< kStart) zählen nicht: dort sorgen Shadow Maps bzw. Raytracing und die Normale des Geländes für
// den Eigenschatten – sonst läge jeder Punkt am Boden schon halb im Schatten seiner eigenen Fläche.

layout(push_constant) uniform Params {
    vec4 area; // xy = Ecke der Karte (m, kleinstes x/z), z = Kantenlänge eines Pixels (m), w = höchster Gipfel (m)
    vec4 sun;  // xyz = Richtung zur Lichtquelle (normiert)
} params;

#include "terrain.glsl"

layout(location = 0) out vec4 outColor; // r = Schattenhöhe (m), g = Entfernung des verdeckenden Bergs (m)

const int   kSteps = 96;
const float kStart = 12.0;    // m
const float kMaxDistance = 16000.0; // m, über die ganze Karte des Geländes hinweg

void main() {
    vec2 p = params.area.xy + gl_FragCoord.xy * params.area.z; // Mitte des Pixels
    vec3 l = params.sun.xyz;
    float horizontal = length(l.xz);
    if (l.y <= 0.0) { // Lichtquelle unter dem Horizont: alles im Schatten (sie leuchtet dann ohnehin kaum)
        outColor = vec4(6e4, 0.0, 0.0, 0.0);
        return;
    }
    if (horizontal < 1e-4) { // senkrecht von oben: kein Berg wirft Schatten
        outColor = vec4(-6e4, 0.0, 0.0, 0.0);
        return;
    }
    vec2 dir = l.xz / horizontal;
    float slope = l.y / horizontal; // Höhengewinn des Strahls je m waagrecht
    float ground = terrainHeight(p);
    // Weiter als bis dorthin, wo der Strahl vom Boden aus über dem höchsten Gipfel liegt, kann nichts mehr verdecken
    float reach = clamp((params.area.w - ground) / slope, kStart * 2.0, kMaxDistance);
    float shadowHeight = -6e4, occluder = 0.0;
    float growth = pow(reach / kStart, 1.0 / float(kSteps - 1));
    float t = kStart;
    for (int i = 0; i < kSteps; ++i) {
        float h = terrainHeight(p + dir * t) - t * slope;
        if (h > shadowHeight) {
            shadowHeight = h;
            occluder = t;
        }
        t *= growth;
    }
    outColor = vec4(shadowHeight, occluder, 0.0, 0.0);
}
