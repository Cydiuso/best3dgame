#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Outline of a distant tree (treefar.vert): pointed and jagged (tiers of branches), with a round crown, bare, with a
// rosette of fronds, or a crown down to the ground. Only a few
// pixels large – simple, calm shapes, the side towards the sun lighter.
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vOutline;
layout(location = 2) in vec3 vLight;
layout(location = 3) flat in vec3 vAlbedo;
layout(location = 4) in float vFog;
layout(location = 5) in float vFade;
layout(location = 6) in float vSunSide;
layout(location = 7) in vec3 vTransmit;
layout(location = 8) in vec3 vFogColor;
layout(location = 9) flat in vec3 vBark;
layout(location = 10) flat in float vTrunk;

layout(location = 0) out vec4 outColor;

// FarOutline in src/renderer/TreeData.h (0 = round crown on a trunk)
const int kPointed = 1, kBare = 2, kFrondCrown = 3, kBush = 4;

float distanceToLine(vec2 p, vec2 a, vec2 b) {
    vec2 ab = b - a;
    return length(p - a - ab * clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0));
}

void main() {
    // Fade in with a fixed dither pattern (like the detail levels of the real trees): no transparency needed
    if (hash12(gl_FragCoord.xy) > vFade) discard;

    float x = vUV.x, y = vUV.y;
    bool trunk = abs(x) < 0.07 && y < 0.3;
    bool crown;
    if (vOutline == kBare) {
        // Trunk up to the top, a branch on each side that leaves it and turns upwards
        crown = false;
        float w = max(vTrunk, 0.05);
        float left = min(distanceToLine(vec2(-x, y), vec2(0.0, 0.42), vec2(0.7, 0.55)),
                         distanceToLine(vec2(-x, y), vec2(0.7, 0.55), vec2(0.8, 0.86)));
        float right = min(distanceToLine(vec2(x, y), vec2(0.0, 0.3), vec2(0.55, 0.42)),
                          distanceToLine(vec2(x, y), vec2(0.55, 0.42), vec2(0.7, 0.72)));
        trunk = abs(x) < w * (1.0 - 0.3 * y) || min(left, right) < w * 0.5;
    } else if (vOutline == kFrondCrown) {
        // Fronds that radiate from the end of the trunk
        trunk = abs(x) < max(vTrunk, 0.05) && y < 0.8;
        vec2 q = vec2(x, (y - 0.78) / 0.24);
        crown = length(q) < 0.38 + 0.5 * abs(sin(atan(q.y, q.x) * 3.5 + 0.8));
    } else if (vOutline == kBush) {
        trunk = false;
        vec2 q = vec2(x, (y - 0.42) / 0.55);
        crown = length(q) < 0.93 + 0.07 * sin(atan(q.y, q.x) * 7.0);
    } else if (vOutline == kPointed) {
        // Pointed: cone from 15 % height, edge slightly jagged (branch tiers)
        float w = (1.0 - y) * 0.95 * (0.86 + 0.14 * abs(sin(y * 31.0)));
        crown = y > 0.12 && abs(x) < w;
    } else {
        // Round crown over a short trunk, edge a bit cloudy
        vec2 q = vec2(x, (y - 0.62) / 0.4);
        float bump = 0.08 * sin(atan(q.y, q.x) * 5.0);
        crown = length(q) < 0.95 + bump;
    }
    if (!crown && !trunk) discard;

    vec3 albedo = crown ? vAlbedo : vBark;
    // Side towards the sun lighter, darker at the bottom (self-shadow of the crown)
    float shade = (0.75 + 0.25 * x * sign(vSunSide) * min(abs(vSunSide) * 2.0, 1.0)) * mix(0.75, 1.1, y);
    if (vOutline == kFrondCrown && crown) shade *= 0.72; // one sees its shaded lower side too
    vec3 col = albedo * vLight * shade + (crown ? vTransmit : vec3(0.0));
    outColor = vec4(grade(mix(col, vFogColor, vFog)), 1.0);
}
