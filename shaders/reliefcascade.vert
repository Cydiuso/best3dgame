#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"
#include "reliefcascade.glsl"

// Falling water in a ground in depth, without vertices of its own: a sheet of kAcross x kDown patches, or the puffs of foam
// and mist at its foot, one per instance (ReliefRenderer::drawCascades says how many)
layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec4 vPlace; // sheet: across -1..1, m below the lip, s on the way, m above the landing; spray: corner -1..1, age 0..1, a random number
layout(location = 2) out vec3 vLamps; // light of the lamps
layout(location = 3) out float vShown;

const int kAcross = 10, kDown = 36; // (must match ReliefRenderer.cpp)
const vec2 kCorners[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));

void sheet(out vec3 p) {
    int cell = gl_VertexIndex / 6;
    vec2 at = (vec2(cell % kAcross, cell / kAcross) + kCorners[gl_VertexIndex % 6]) / vec2(kAcross, kDown);
    float across = at.x * 2.0 - 1.0;
    // (closer rows at the lip, where it bends)
    float y = mix(FALL_BEGINS, FALL_BOTTOM, at.y * mix(at.y, 1.0, 0.45)), drop = FALL_TOP - y;
    float on = travelled(drop) - travelled(0.0);
    // It comes out narrower than it falls, and is never quite still at the sides
    float half1 = 0.5 * FALL_WIDTH * (0.80 + 0.20 * smoothstep(0.0, 2.5, drop)) * (1.0 + 0.05 * sin(on * 2.1 - FALL_TIME * 1.3 + FALL_SEED));
    float free = min(drop * drop * 0.006, 1.4);
    p.x = FALL_X + across * half1 + relief.groundColor.w * free;
    p.y = y;
    p.z = FALL_Z - FALL_LIP * exp(-max(drop, 0.0) * 1.9 / max(FALL_LIP, 0.05)) - 0.22 * across * across * half1;
    vPlace = vec4(across, drop, on, y - FALL_BOTTOM);
    vShown = 1.0;
}

// Foam that boils up where the water lands and slides off to the sides, and behind it soft clouds of mist that rise and drift away
void spray(out vec3 p) {
    vec2 corner = kCorners[gl_VertexIndex % 6] * 2.0 - 1.0;
    bool mist = FALL_MIST > 0.5;
    vec4 own = chances(float(gl_InstanceIndex) + (mist ? 50.0 : 0.0), FALL_SEED);
    float pace = mist ? 0.16 + 0.10 * own.w : 0.55 + 0.35 * own.w;
    float round1 = FALL_TIME * pace + own.x, age = fract(round1);
    vec4 now = chances(float(gl_InstanceIndex) * 7.0 + floor(round1) + 3.0, FALL_SEED + (mist ? 9.0 : 0.0));
    float aside = now.x * 2.0 - 1.0, big = clamp(FALL_WIDTH * 0.42, 0.45, 2.2);
    vec2 size;
    if (mist) {
        size = vec2(big * (0.75 + 1.15 * age) * (0.8 + 0.5 * now.y));
        p.x = FALL_X + aside * 0.42 * FALL_WIDTH + aside * age * 0.9 * big + relief.groundColor.w * age * (1.0 + 2.2 * age) * big;
        p.y = FALL_TOP + 0.35 * big + (1.0 + 0.9 * now.z) * big * (1.0 - exp(-1.6 * age));
        p.z = FALL_Z + 0.15 + 0.35 * now.w;
        vShown = smoothstep(0.0, 0.22, age) * (1.0 - smoothstep(0.35, 1.0, age));
    } else {
        size = vec2(0.66, 0.46) * big * (0.55 + 0.75 * sqrt(age)) * (0.75 + 0.5 * now.y);
        p.x = FALL_X + aside * (0.40 + 0.34 * age) * FALL_WIDTH;
        p.y = FALL_TOP + 0.10 + size.y * 0.60 + 0.26 * big * sin(3.14159 * min(age * 1.25, 1.0)) * (1.0 - 0.6 * abs(aside)) * (0.5 + now.z);
        p.z = FALL_Z + 0.10 + 0.30 * now.w;
        vShown = smoothstep(0.0, 0.18, age) * (1.0 - smoothstep(0.45, 1.0, age));
    }
    p.xy += corner * size;
    vPlace = vec4(corner, age, own.z * 31.0 + floor(round1) * 1.7);
}

void main() {
    vec3 p;
    if (FALL_SPRAY > 0.5) spray(p);
    else sheet(p);
    vWorld = p;
    vLamps = vec3(0.0);
    for (int i = 0; i < int(relief.extent.z); ++i) {
        vec2 h = lampHalf(i);
        float t = dot(h, h) > 0.0 ? clamp(dot(p.xy - relief.lampPlace[i].xy, h) / dot(h, h), -1.0, 1.0) : 0.0;
        float reach = length(vec3(relief.lampPlace[i].xy + h * t, 0.9) - p) / max(relief.lampPlace[i].z, 0.01);
        if (reach < 1.0) vLamps += relief.lampColor[i].rgb * (relief.lampPlace[i].w * (1.0 - reach) * (1.0 - reach) * 1.3);
    }
    if (relief.turnZ.w > 0.0) { // as in relief.vert
        vec3 pivot = vec3(relief.turnX.w, relief.turnY.w, 0.0), d = p - pivot;
        p = pivot + vec3(dot(relief.turnX.xyz, d), dot(relief.turnY.xyz, d), dot(relief.turnZ.xyz, d));
    }
    float away = (relief.place.w - p.z) / relief.place.w;
    vec2 pixel = relief.place.xy + vec2(relief.eye.x, -relief.eye.y) * relief.place.z;
    vec2 ndc = pixel / relief.eye.zw * 2.0 - 1.0;
    vec2 off = vec2(p.x - relief.eye.x, relief.eye.y - p.y) * relief.place.z / relief.eye.zw * 2.0;
    gl_Position = vec4(ndc * away + off, (relief.place.w - relief.extent.w) / relief.place.w, away);
}
