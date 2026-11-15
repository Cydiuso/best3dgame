#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Figuren im Anime-Stil (src/models/SproutModel.cpp, toon.frag). Wie world.vert, nur die Umriss-Hülle (Material
// kToonOutline im Rotkanal) wird entlang der Normalen nach außen geschoben – um so mehr, je weiter die Kamera weg ist,
// damit die Linie im Bild etwa gleich breit bleibt (~1,5 Pixel bei 1080 Zeilen).
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

const int kToonOutline = 4; // wie toon.frag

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
