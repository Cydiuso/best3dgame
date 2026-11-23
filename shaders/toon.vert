#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Figures in anime style (src/models/SproutModel.cpp, toon.frag). Like world.vert, only the outline hull (material
// kToonOutline in the red channel) is pushed outwards along the normal – the more, the farther away the camera is, so
// the line stays about equally wide in the picture (~1.5 pixels at 1080 rows).
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

const int kToonOutline = 4; // as in toon.frag

void main() {
    vec3 p = inPosition;
    if (int(floor(inColor.r * 0.5)) == kToonOutline) {
        float distance = length(scene.cameraPosTime.xyz - p); // m
        p += normalize(inNormal) * clamp(distance * 0.0013, 0.0008, 0.02);
    }
    vWorld = p;
    vNormal = inNormal;
    vColor = inColor;
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
