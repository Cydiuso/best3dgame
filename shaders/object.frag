#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // Grundfarbe (linear)

layout(location = 0) out vec4 outColor;

void main() {
    vec3 n = normalize(vNormal);
    float variation = valueNoise(vWorld.xz * 2.0 + vWorld.y * 1.7);
    vec3 albedo = vColor * (0.8 + 0.4 * variation);
    outColor = vec4(applyFog(lighting(albedo, n, 1.0), vWorld), 1.0);
}
