#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Curtain of a waterfall (Terrain::buildWaterfallMesh): world coordinates along the throw parabola. Here only a slight
// flutter forwards and backwards (the curtain is not rigid sheet metal), stronger at the bottom.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor; // r = fallen distance (m), g = across -1..1, b = fall height (m; second layer negative)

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
