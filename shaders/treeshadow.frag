#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#define LEAF_SOLID_FAR
#include "leafpattern.glsl"

// Bäume ins Tiefenbild der Sonne (Shadow Maps, src/renderer/lighting/ShadowMaps.h): schreibt nur Tiefe. Laub wirft nur dort
// Schatten, wo das Blattmuster ein Blatt hat – dieselbe Regel wie beim Raytracing (shadow.glsl).
// Das Muster wird in der Feinheit eines Pixels der Schattenkarte gezeichnet (wie das Laub im Bild in der Ferne):
// Nadeln und Blätter, die kleiner als ein Pixel sind, werden zu geschlossenen Zweigen bzw. Büscheln. Sonst träfe die
// Karte einzelne Nadeln mal und mal nicht, und deren Schatten flackerte, sobald die Sonne ein Stück weiterwandert.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;

const float kLeafCode = 16.0; // wie in tree.vert

void main() {
    if (!lodKeep(vInstance)) discard;
    if (vColor.b < kLeafCode) return; // Rinde: voll
    int kind = int(floor(vColor.b * 0.5)) - 8;
    // Kartenkoordinaten je Pixel der Schattenkarte; etwas großzügiger, weil der Schatten ohnehin über ~4 Pixel
    // gefiltert wird (shadow.glsl)
    vec2 duv = fwidth(vColor.rg);
    float pixelUv = max(max(duv.x, duv.y) * 1.5, 0.004);
    if (leafPattern(kind, vColor.rg, pixelUv).coverage < 0.5) discard;
}
