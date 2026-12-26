#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"

// A ground of pixels in depth (ReliefRenderer; vertices: renderer/overlay/ReliefData.h ReliefVertex). With SHADOW_CASTER
// into the depth image of the sun
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec4 inNormal; // w: how far the wind moves it
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec4 inExtra;  // kind (0..255 as 0..1), light of the sky, height along a blade, random

#ifndef SHADOW_CASTER
layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec4 vColor;
layout(location = 3) out vec3 vExtra;     // light of the sky, height along a blade, random
layout(location = 4) flat out int vKind;
#endif

void main() {
    vec3 p = inPosition;
    if (inNormal.w > 0.0) { // gusts run over the ground with the wind, between them it only trembles
        float t = relief.skyColor.w, wind = relief.groundColor.w;
        float gust = sin(p.x * 0.45 - t * 2.1 * sign(wind + 1e-4) + p.z * 0.3) * 0.5 + 0.5;
        float tremble = sin(t * 3.7 + p.x * 3.1 + inExtra.w * 6.28) * 0.35 + sin(t * 5.3 + p.y * 2.3 + inExtra.w * 17.0) * 0.2;
        p.x += inNormal.w * (wind * (0.06 + 0.12 * gust) + 0.035 * tremble);
        p.y -= inNormal.w * abs(wind) * 0.03 * gust;
    }
#ifdef SHADOW_CASTER
    gl_Position = relief.shadow * vec4(p, 1.0);
#else
    vWorld = p;
    vNormal = inNormal.xyz;
    vColor = inColor;
    vExtra = inExtra.yzw;
    vKind = int(inExtra.x * 255.0 + 0.5);
    // The plane z = 0 keeps its place on the screen; what lies behind draws together around the point the eye looks at
    float away = (relief.place.w - p.z) / relief.place.w;
    vec2 pixel = relief.place.xy + vec2(relief.eye.x, -relief.eye.y) * relief.place.z; // of the point the eye looks at
    vec2 ndc = pixel / relief.eye.zw * 2.0 - 1.0;
    vec2 off = vec2(p.x - relief.eye.x, relief.eye.y - p.y) * relief.place.z / relief.eye.zw * 2.0;
    // (depth reversed like all pictures: 1 = nearest)
    gl_Position = vec4(ndc * away + off, (relief.place.w - relief.extent.w) / relief.place.w, away);
#endif
}
