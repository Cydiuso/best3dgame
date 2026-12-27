#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"

// How open the places of a ground in depth are to the light around them (ReliefRenderer, graphics option "Occlusion"): dark
// where stones meet, under roots and at the foot of what stands on the rock. Half as wide and high as the picture, from the
// depths of what the eye sees. x: 0 closed .. 1 open, y: how far in front of the plane the place lies (m)
layout(set = 1, binding = 0) uniform sampler2D uSeen; // depth as relief.vert writes it, 0 = nothing there

layout(constant_id = 2) const int kTaps = 10; // (GraphicsPipelineDesc::shaderVariant)

layout(location = 0) out vec2 outShade;

// Where the surface seen at a pixel lies in the turned scene (m)
vec3 placeAt(vec2 at, float depth) {
    float away = (relief.place.w - relief.extent.w) / relief.place.w / max(depth, 1e-5);
    vec2 pixel = at / vec2(textureSize(uSeen, 0)) * relief.eye.zw;
    vec2 middle = relief.place.xy + vec2(relief.eye.x, -relief.eye.y) * relief.place.z; // of the point the eye looks at
    vec2 off = (pixel - middle) / relief.place.z * away;
    return vec3(relief.eye.x + off.x, relief.eye.y - off.y, relief.place.w * (1.0 - away));
}
vec3 seenAt(ivec2 at) {
    at = clamp(at, ivec2(0), textureSize(uSeen, 0) - 1);
    float depth = texelFetch(uSeen, at, 0).x;
    return depth <= 0.0 ? vec3(0.0, 0.0, -1e4) : placeAt(vec2(at) + 0.5, depth);
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(uSeen, at, 0).x;
    outShade = vec2(1.0, -1e4);
    if (depth <= 0.0) return;
    vec3 p = placeAt(gl_FragCoord.xy, depth);
    outShade.y = p.z;
    // The face it lies on: towards the nearer neighbour on both sides, so an edge does not bend it
    vec3 l = p - seenAt(at - ivec2(1, 0)), r = seenAt(at + ivec2(1, 0)) - p, u = p - seenAt(at - ivec2(0, 1)), d = seenAt(at + ivec2(0, 1)) - p;
    vec3 n = cross(abs(l.z) < abs(r.z) ? l : r, abs(u.z) < abs(d.z) ? u : d);
    n *= -1.0 / max(length(n), 1e-9); // (down the screen is -y: turned towards the eye)
    if (n.z < 0.0) n = -n;

    float reach = relief.shape.y, pixels = reach * relief.place.z * float(textureSize(uSeen, 0).x) / relief.eye.z * relief.place.w / (relief.place.w - p.z);
    // (turned from pixel to pixel in blocks of 4 x 4, which the picture takes the mean of)
    ivec2 block = at & 3;
    float turn = float((block.x * 5 + block.y * 7 + (block.x ^ block.y) * 3) & 15) / 16.0;
    float closed = 0.0;
    for (int i = 0; i < kTaps; ++i) {
        float share = (float(i) + 0.35 + 0.6 * turn) / float(kTaps), a = 6.2831853 * (turn + float(i) * 0.38196601);
        vec3 v = seenAt(at + ivec2(round(vec2(cos(a), sin(a)) * max(share * share * pixels, 1.0 + float(i) * 0.5)))) - p;
        float far = dot(v, v);
        // (what stands far in front, a ball before a wall, closes nothing)
        closed += max(dot(v, n) - 0.03, 0.0) / (far + 0.02) * sqrt(far + 0.02) * max(1.0 - far / (reach * reach), 0.0);
    }
    float open = 1.0 - min(closed / float(kTaps) * 2.6, 1.0);
    outShade.x = open * (0.55 + 0.45 * open);
}
