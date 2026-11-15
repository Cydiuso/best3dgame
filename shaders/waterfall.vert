#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Vorhang eines Wasserfalls (Terrain::buildWaterfallMesh): Weltkoordinaten entlang der Wurfparabel. Hier nur ein leichtes
// Flattern nach vorn und hinten (der Vorhang ist kein starres Blech), unten stärker.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor; // r = gefallene Strecke (m), g = quer -1..1, b = Fallhöhe (m; zweite Schicht negativ)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

void main() {
    float t = scene.cameraPosTime.w;
    float drop = inColor.r;
    float flutter = sin(t * 4.3 + drop * 1.9 + inColor.g * 2.7) * 0.5 + sin(t * 7.1 - drop * 2.3) * 0.5;
    vec3 p = inPosition + inNormal * (flutter * (0.02 + 0.012 * drop));
    vWorld = p;
    vNormal = inNormal;
    vColor = inColor;
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
