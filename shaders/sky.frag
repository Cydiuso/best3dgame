#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec3 vFarPoint;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 dir = normalize(vFarPoint - scene.cameraPosTime.xyz);
    vec3 col = skyColor(dir);
    // Sonnenscheibe
    float s = dot(dir, scene.sunDir.xyz);
    col += kSunColor * smoothstep(0.9994, 0.9997, s) * 4.0;
    outColor = vec4(grade(col), 1.0);
}
