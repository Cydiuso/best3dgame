#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#define LEAF_SOLID_FAR
#include "leafpattern.glsl"

// Trees into the depth image of the sun (shadow maps, src/renderer/lighting/ShadowMaps.h): writes only depth. Leaves
// only cast shadows where the leaf pattern has a leaf – the same rule as with ray tracing (shadow.glsl).
// The pattern is drawn at the fineness of a pixel of the shadow map (like the leaves in the picture in the distance):
// needles and leaves smaller than a pixel become closed twigs or clusters. Otherwise the map would sometimes hit single
// needles and sometimes not, and their shadow would flicker as soon as the sun moves on a bit.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;

const float kLeafCode = 16.0; // as in tree.vert

void main() {
    if (!lodKeep(vInstance)) discard;
    if (vColor.b < kLeafCode) return; // bark: full
    int kind = int(floor(vColor.b * 0.5)) - 8;
    // Card coordinates per pixel of the shadow map; a bit more generous because the shadow is filtered over ~4 pixels
    // anyway (shadow.glsl)
    vec2 duv = fwidth(vColor.rg);
    float pixelUv = max(max(duv.x, duv.y) * 1.5, 0.004);
    if (leafPattern(kind, vColor.rg, pixelUv).coverage < 0.5) discard;
}
