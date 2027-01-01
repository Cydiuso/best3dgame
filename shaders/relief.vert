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
layout(location = 5) out vec4 vRest;      // where it lies in its body: the pattern of the rock sticks to a piece of it; w: how dark it is there indoors
#endif

// Where the pressure of explosions moves what the wind can move (p in the scene, before the eye is turned): the front runs
// outwards, whatever it meets bends away from it at once, swings back past its place and comes to rest within two seconds
vec3 shaken(vec3 p) {
    vec2 push = vec2(0);
    for (int i = 0; i < 16 && relief.shockPlace[i].w > 0.0; ++i) {
        vec4 at = relief.shockPlace[i];
        vec2 d = p.xy - at.xy;
        float far = length(d), since = relief.shockTime[i].x - far / relief.shockTime[i].y;
        if (far >= at.z || since <= 0.0) continue;
        float near = 1.0 - far / at.z, pace = 7.5 * (0.85 + 0.3 * inExtra.w); // (each at a pace of its own: no field in step)
        float bent = (1.0 - exp(-28.0 * since)) * exp(-2.1 * since) * cos(pace * since);
        push += d / max(far, 0.3) * (at.w * sqrt(near) * smoothstep(0.0, 0.15, near) * bent);
    }
    push /= max(1.0, 0.6 * length(push)); // (several at once: it bends, it is not drawn out)
    // A blade is laid over and gets no longer; leaves on a tree have further to go
    bool blade = int(inExtra.x * 255.0 + 0.5) == 1; // (ReliefVertex::Plant)
    float far = blade ? 0.65 * pow(inNormal.w, 0.6) : 1.45 * inNormal.w; // (the hanging strands, stiff in the wind, give way too)
    vec3 to = vec3(push * far * vec2(1.0, 0.6), 0.35 * abs(push.x) * far * (inExtra.w - 0.3));
    if (blade) to.y -= 0.45 * length(push) * far;
    return p + to;
}

void main() {
    vec3 p = inPosition;
    int  kind = int(inExtra.x * 255.0 + 0.5);
    bool stone = kind == 0 || kind >= 16; // (ReliefVertex::Rock, Skin)
    if (inNormal.w > 0.0 && !stone) { // gusts run over the ground with the wind, between them it only trembles
        float t = relief.skyColor.w, wind = relief.groundColor.w;
        float gust = sin(p.x * 0.45 - t * 2.1 * sign(wind + 1e-4) + p.z * 0.3) * 0.5 + 0.5;
        float tremble = sin(t * 3.7 + p.x * 3.1 + inExtra.w * 6.28) * 0.35 + sin(t * 5.3 + p.y * 2.3 + inExtra.w * 17.0) * 0.2;
        p.x += inNormal.w * (wind * (0.06 + 0.12 * gust) + 0.035 * tremble);
        p.y -= inNormal.w * abs(wind) * 0.03 * gust;
    }
    vec3 n = inNormal.xyz;
#ifndef SHADOW_CASTER
    vRest = vec4(p, stone ? inNormal.w : 0.0);
#endif
    if (piece.more.y > 0.0) {
        // (the normal by the cross products of the axes: also right for what is pressed flat or mirrored)
        vec3 ax = vec3(piece.rowX.x, piece.rowY.x, piece.rowZ.x), ay = vec3(piece.rowX.y, piece.rowY.y, piece.rowZ.y);
        vec3 az = vec3(piece.rowX.z, piece.rowY.z, piece.rowZ.z);
        vec3 across = cross(ay, az);
        n = (across * n.x + cross(az, ax) * n.y + cross(ax, ay) * n.z) * sign(dot(ax, across));
        n = n / max(length(n), 1e-9);
        p = vec3(dot(piece.rowX, vec4(p, 1.0)), dot(piece.rowY, vec4(p, 1.0)), dot(piece.rowZ, vec4(p, 1.0)));
    }
    if (inNormal.w > 0.0 && !stone && relief.shockPlace[0].w > 0.0) p = shaken(p);
#ifdef SHADOW_CASTER
    gl_Position = relief.shadow * vec4(p, 1.0);
#else
    vWorld = p;
    vNormal = n;
    vColor = inColor;
    vExtra = inExtra.yzw;
    vKind = kind;
    if (relief.turnZ.w > 0.0) { // the eye goes around a point of the plane
        vec3 pivot = vec3(relief.turnX.w, relief.turnY.w, 0.0), d = p - pivot;
        p = pivot + vec3(dot(relief.turnX.xyz, d), dot(relief.turnY.xyz, d), dot(relief.turnZ.xyz, d));
    }
    // The plane z = 0 keeps its place on the screen; what lies behind draws together around the point the eye looks at
    float away = (relief.place.w - p.z) / relief.place.w;
    vec2 pixel = relief.place.xy + vec2(relief.eye.x, -relief.eye.y) * relief.place.z; // of the point the eye looks at
    vec2 ndc = pixel / relief.eye.zw * 2.0 - 1.0;
    vec2 off = vec2(p.x - relief.eye.x, relief.eye.y - p.y) * relief.place.z / relief.eye.zw * 2.0;
    // (depth reversed like all pictures: 1 = nearest)
    gl_Position = vec4(ndc * away + off, (relief.place.w - relief.extent.w) / relief.place.w, away);
#endif
}
