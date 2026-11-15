#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "waterwaves.glsl"

// Teich (Terrain::buildWaterMesh): feines Gitter in Weltkoordinaten, hier mit den Windwellen gehoben und gesenkt.
// Nur die längeren Wellenzüge (ab 0,8 m; das Gitter hat 0,2 m) – die kurzen zeigt water.frag allein über die Normale.
// Am Ufer (flaches Wasser) laufen die Wellen flacher aus.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor; // r = Wassertiefe (m, unter dem Ufer negativ), gb = Ort relativ zur Teichmitte (m)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

void main() {
    WaterWaves w = waterWaves(inPosition.xz, inColor.gb, scene.cameraPosTime.w, 0.75, 0.0);
    float shore = mix(0.3, 1.0, smoothstep(0.0, 0.6, inColor.r));
    vec3 lift = vec3(w.shift.x, w.height, w.shift.y) * shore;
    vec3 p = inPosition + lift;
    vWorld = p;
    vNormal = inNormal;
    vColor = vec3(inColor.r + lift.y, inColor.gb); // Tiefe samt Welle: die Wasserlinie wandert mit
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
