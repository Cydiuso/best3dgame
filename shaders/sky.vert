#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) out vec3 vFarPoint; // point on the far clip plane in world coordinates

void main() {
    // One triangle that covers the whole screen
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec2 ndc = uv * 2.0 - 1.0;
    vec4 p = inverse(scene.viewProj) * vec4(ndc, 0.0, 1.0); // depth 0 = far plane (reversed-Z)
    vFarPoint = p.xyz / p.w;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
