#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#include "leafpattern.glsl"

// Bäume ins Tiefenbild der Sonne (Shadow Maps, src/renderer/lighting/ShadowMaps.h): schreibt nur Tiefe. Laub wirft nur dort
// Schatten, wo das Blattmuster ein Blatt hat – dieselbe Regel wie beim Raytracing (shadow.glsl).
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;

const float kLeafCode = 16.0; // wie in tree.vert

void main() {
    if (!lodKeep(vInstance)) discard;
    if (vColor.b < kLeafCode) return; // Rinde: voll
    int kind = int(floor(vColor.b * 0.5)) - 8;
    if (leafPattern(kind, vColor.rg, 0.004).coverage < 0.5) discard;
}
