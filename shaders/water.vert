#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "waterwaves.glsl"

// Teich, Seen und Flüsse (Terrain::buildWaterMesh): Gitter in Weltkoordinaten, hier mit den Windwellen gehoben und
// gesenkt.
// Nur die längeren Wellenzüge (ab 0,8 m; das Gitter hat 0,2 m) – die kurzen zeigt water.frag allein über die Normale.
// Am Ufer (flaches Wasser) laufen die Wellen flacher aus.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal; // xz = Strömung (m/s, Flüsse), y = 1 sichtbar (bis 2: Unruhe), 0 verwerfen (Flussmündung)
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec4 inRiver; // Flüsse: Strecke entlang (m), quer zur Mitte (m), Tempo (m/s), Weißwasser 0..1 // r = Wassertiefe (m, unter dem Ufer negativ), gb = Ort relativ zur Teichmitte (m)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal; // xz = Strömung (m/s), y = Höhe des Spiegels ohne Wellen (m)
layout(location = 2) out vec3 vColor;
layout(location = 3) out float vKeep; // < 0,5: Pixel verwerfen (dort liegt die Seefläche); 1..2: Unruhe
layout(location = 4) out vec4 vRiver; // wie inRiver

void main() {
    WaterWaves w = waterWaves(inPosition.xz, inColor.gb, scene.cameraPosTime.w, 0.75, 0.0);
    float shore = mix(0.3, 1.0, smoothstep(0.0, 0.6, inColor.r));
    vec3 lift = vec3(w.shift.x, w.height, w.shift.y) * shore;
    vec3 p = inPosition + lift;
    vWorld = p;
    vNormal = vec3(inNormal.x, inPosition.y, inNormal.z);
    vKeep = inNormal.y;
    vRiver = inRiver;
    vColor = vec3(inColor.r + lift.y, inColor.gb); // Tiefe samt Welle: die Wasserlinie wandert mit
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
