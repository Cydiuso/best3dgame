// Sun shadows: with RAY_SHADOWS one ray per pixel to the sun, queried via ray query against the scene from
// src/renderer/lighting/ShadowScene.h (terrain, trees, player figures); with MAP_SHADOWS from shadow maps. Otherwise
// full sun.
// Include after common.glsl.
#ifndef SHADOW_GLSL
#define SHADOW_GLSL

#ifdef RAY_SHADOWS
#include "tree.glsl"
#include "leafpattern.glsl"

layout(set = 1, binding = 0) uniform accelerationStructureEXT uShadowScene;
// Vertices (Vertex from src/renderer/MeshData.h, 9 floats) and indices of the tree models: if the ray hits a leaf card,
// the leaf pattern at the hit point decides whether there is a leaf or a gap
layout(set = 1, binding = 1, std430) readonly buffer TreeVertices { float treeVertices[]; };
layout(set = 1, binding = 2, std430) readonly buffer TreeIndices { uint treeIndices[]; };

vec3 treeVertexColor(uint index) {
    uint i = index * 9u + 6u;
    return vec3(treeVertices[i], treeVertices[i + 1u], treeVertices[i + 2u]);
}

// 1 = sun visible, 0 = in shadow. tMin skips the own surface (inaccuracies, wind).
float sunVisibilityRaw(vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    vec3 origin = p + n * (dot(n, l) >= 0.0 ? 0.03 : -0.03);

    rayQueryEXT q;
    rayQueryInitializeEXT(q, uShadowScene, gl_RayFlagsTerminateOnFirstHitEXT, 0xFF, origin, tMin, l, 2000.0);
    while (rayQueryProceedEXT(q)) {
        // Candidates only exist for leaves (everything else is built as opaque)
        uint tri = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false)) +
                   uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false));
        vec2 b = rayQueryGetIntersectionBarycentricsEXT(q, false);
        vec3 c0 = treeVertexColor(treeIndices[tri * 3u]);
        vec3 c1 = treeVertexColor(treeIndices[tri * 3u + 1u]);
        vec3 c2 = treeVertexColor(treeIndices[tri * 3u + 2u]);
        vec2 uv = c0.xy * (1.0 - b.x - b.y) + c1.xy * b.x + c2.xy * b.y;
        int kind = int(floor(c0.z * 0.5)) - 8;
        if (leafPattern(kind, uv, 0.004).coverage >= 0.5) rayQueryConfirmIntersectionEXT(q);
    }
    return rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT ? 1.0 : 0.0;
}
#elif defined(MAP_SHADOWS)
// Sun shadows via shadow maps (src/renderer/lighting/ShadowMaps.h): four depth images from the sun's point of view
// ("cascades"), fine near, coarse far; the last one (far view) contains trees only as simple shapes.
// Must match ShadowMaps::Uniforms.
const int kCascadeCount = 4;
const int kFineCascades = 3; // cascades with real trees; only the far view afterwards
layout(set = 1, binding = 0) uniform sampler2DArrayShadow uShadowMap;
layout(set = 1, binding = 1) uniform ShadowCascades {
    mat4 cascade[kCascadeCount]; // world -> depth image (xy: -1..1, z: 0 = towards the sun .. 1)
    vec4 texel;   // edge length of a pixel per cascade in m
    vec4 uvScale; // used share of the layer per cascade (the cascade lies in the corner at 0,0)
    vec4 info;    // x = 1 / size of the layer in pixels
} uCascades;

// Position of q in cascade c: xy = image coordinate in the layer, z = depth, w = distance to the edge of the cascade
// (0..0.5).
// w < 0: q does not lie in this cascade (a border of marginTexel pixels kept free for the soft edge).
vec4 cascadeCoords(int c, vec3 q, float marginTexel) {
    vec4 s = uCascades.cascade[c] * vec4(q, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5; // 0..1 within the cascade
    float scale = uCascades.uvScale[c];
    float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    bool inside = edge >= marginTexel * uCascades.info.x / scale && s.z >= 0.0 && s.z <= 1.0;
    return vec4(uv * scale, s.z, inside ? edge : -1.0); // uv into the corner of the layer
}

// Sun at p according to cascade c (x: 1 = visible), y = distance to the edge of the cascade (< 0: p does not lie in
// it).
// 3x3 comparisons at pixel spacing, each bilinearly filtered (2x2): edge evenly soft over ~4 pixels.
// Wider than needed for sharpness, but this way the value hardly changes when the sun moves and the pixel grid rotates
// along (otherwise restless edges). As with ray tracing the test only starts tMin away from the point towards the sun;
// plus a small offset along the normal against stripes on slanted surfaces ("shadow acne").
vec2 cascadeLit(int c, vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    float texel = uCascades.texel[c];
    vec3 q = p + l * tMin + n * (dot(n, l) >= 0.0 ? 1.5 : -1.5) * texel;
    vec4 s = cascadeCoords(c, q, 2.0);
    if (s.w < 0.0) return vec2(1.0, -1.0);
    float d = uCascades.info.x;
    float lit = 0.0;
    if (kSimpleShading) { // simple: 2x2 comparisons (each bilinear) at half pixel spacing – edge a bit narrower
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                lit += texture(uShadowMap, vec4(s.xy + (vec2(x, y) - 0.5) * d, float(c), s.z));
        return vec2(lit * 0.25, s.w);
    }
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            lit += texture(uShadowMap, vec4(s.xy + vec2(x, y) * d, float(c), s.z));
    return vec2(lit * (1.0 / 9.0), s.w);
}

// Let the far-view cascade fade softly into full sun at the edge instead of breaking off hard
float fadeLastCascade(vec2 lit) { return mix(lit.x, 1.0, smoothstep(0.08, 0.0, lit.y)); }

// At the edge of the last fine cascade (real trees) blend into the far view (simple shapes): the shadows change their
// shape there – softly over a stretch instead of at a line
const float kFineBlend = 0.06; // share of the cascade (distance to the edge)

// 1 = sun visible, 0 = in shadow (soft edge from several comparisons)
float sunVisibilityRaw(vec3 p, vec3 n, float tMin) {
    for (int c = 0; c < kCascadeCount; ++c) {
        vec2 lit = cascadeLit(c, p, n, tMin);
        if (lit.y < 0.0) continue; // not in this cascade: the next, coarser one
        if (c == kCascadeCount - 1) return fadeLastCascade(lit);
        if (c == kFineCascades - 1 && lit.y < kFineBlend) {
            vec2 far = cascadeLit(kCascadeCount - 1, p, n, tMin);
            float farLit = far.y < 0.0 ? 1.0 : fadeLastCascade(far);
            return mix(farLit, lit.x, smoothstep(0.0, kFineBlend, lit.y));
        }
        return lit.x;
    }
    return 1.0;
}

// Soft shadow for leaves: mean over a disc of radius kLeafShadowRadius instead of the sharp edge.
// Why: leaves are queried per vertex, and in a crown the shadows of the neighboring leaves lie dense like noise. If the
// sun moves (time of day), a vertex otherwise flips between light and dark, and with it the whole leaf card – the
// leaves flicker. Averaged, the value only changes slowly; the crown still looks darker inside.
// Prefers the middle cascade (~6-10 cm per pixel): the disc is only a few pixels large there, 9 lookups are enough.
const float kLeafShadowRadius = 0.4; // m
float sunVisibilitySoftRaw(vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    // First choose the cascade (computation only), then query once: phone GPUs compute a loop "query until one fits"
    // flat – all four cascades for every leaf vertex. Go through the wish list from back to front, the preferred
    // fitting one remains
    const int order[kCascadeCount] = int[kCascadeCount](1, 0, 2, 3);
    int c = -1;
    vec4 s = vec4(0.0);
    float radiusTexel = 1.0;
    for (int i = kCascadeCount - 1; i >= 0; --i) {
        int k = order[i];
        float texel = uCascades.texel[k];
        float r = max(kLeafShadowRadius / texel, 1.0);
        vec3 q = p + l * tMin + n * (dot(n, l) >= 0.0 ? 1.5 : -1.5) * texel;
        vec4 t = cascadeCoords(k, q, r + 1.0);
        if (t.w >= 0.0) {
            c = k;
            s = t;
            radiusTexel = r;
        }
    }
    if (c < 0) return 1.0;
    // Center and 8 points on a ring; every lookup is itself bilinearly filtered
    float r = radiusTexel * uCascades.info.x;
    float lit = texture(uShadowMap, vec4(s.xy, float(c), s.z));
    const int ring = kSimpleShading ? 4 : 8; // simple: 4 points on the ring (90° steps)
    for (int k = 0; k < ring; ++k) {
        float a = float(k) * (6.2831853 / float(ring)) + 0.39; // rotated a little against alignment with the grid
        lit += texture(uShadowMap, vec4(s.xy + vec2(cos(a), sin(a)) * r, float(c), s.z));
    }
    lit /= float(ring + 1);
    if (c == kCascadeCount - 1) lit = mix(lit, 1.0, smoothstep(0.08, 0.0, s.w));
    return lit;
}
#else
float sunVisibilityRaw(vec3 p, vec3 n, float tMin) { return 1.0; }
#endif

#ifndef MAP_SHADOWS
// Without shadow maps there is no pixel grid that could flicker: the same query as otherwise
float sunVisibilitySoftRaw(vec3 p, vec3 n, float tMin) { return sunVisibilityRaw(p, n, tMin); }
#endif

// Shared interface: is the sun (or moon) visible at p? Shadows of trees/figures/terrain nearby, of the mountains
// (terrain shadow map) and of the clouds
float sunVisibility(vec3 p, vec3 n, float tMin) { return sunVisibilityRaw(p, n, tMin) * cloudShade(p) * terrainShade(p); }
float sunVisibilitySoft(vec3 p, vec3 n, float tMin) {
    return sunVisibilitySoftRaw(p, n, tMin) * cloudShade(p) * terrainShade(p);
}

#endif
