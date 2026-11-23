#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "tree.glsl"
#include "leafpattern.glsl"

// Leaves of the trees: cards onto which single leaves, needle twigs or needle clusters are drawn here.
// Color: r, g = position on the card (-1..1), b = 2 * (8 + leaf kind) + occlusion (see src/renderer/TreeData.h)
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;
layout(location = 4) in float vSun; // with ray tracing: sun (computed per vertex of the card, see tree.vert)

layout(location = 0) out vec4 outColor;

// With MSAA alpha controls the covered samples (soft leaf edges), otherwise a hard threshold
layout(constant_id = 0) const bool kAlphaToCoverage = false;
// 1: after the depth prepass (treedepth.frag, TreeRenderer): the depth test "equal" only lets the visible leaf through,
// nothing is discarded here anymore (without discard the GPU can test early)
layout(constant_id = 2) const int kAfterPrepass = 0;

void main() {
    // derivatives before any branch
    vec2 uv = vColor.rg;
    float pixelUv = max(max(length(dFdx(uv)), length(dFdy(uv))), 1e-5);

    if (kAfterPrepass == 0 && !lodKeep(vInstance)) discard;

    int kind = int(floor(vColor.b * 0.5)) - 8;
    float exposure = clamp(vColor.b - 2.0 * float(kind + 8), 0.0, 1.0);

    Leaf leaf = leafPattern(kind, uv, pixelUv);
    vec3 albedo = kind == kSpruce ? vec3(0.034, 0.088, 0.046)
                : kind == kPine   ? vec3(0.055, 0.115, 0.035)
                : kind == kBirch  ? vec3(0.095, 0.20, 0.035)
                                  : vec3(0.055, 0.15, 0.026);
    if (kAfterPrepass == 0 && leaf.coverage < (kAlphaToCoverage ? 0.02 : 0.5)) discard;

    // Trees differ a little: some more yellowish, some darker
    float tint = vInstance.x;
    albedo *= mix(vec3(0.8, 0.85, 0.9), vec3(1.25, 1.12, 0.7), tint);

    vec3 n = normalize(vNormal + vec3(leaf.tilt.x, 0.0, leaf.tilt.y) * 0.8);
    vec3 l = scene.sunDir.xyz;
    vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
    float diffuse = clamp(dot(n, l) * 0.6 + 0.4, 0.0, 1.0);
    vec3 ambient = ambientLight(n);
    // Sunlight: with ray tracing real shadows (larger minimum distance, because the wind moves the leaf relative to the
    // shadow geometry), otherwise an estimate via the position in the crown
    float sun = kSunShadows ? vSun * mix(0.6, 1.0, exposure) : exposure * exposure * vSun; // vSun always 1 without RT
    vec3 col = albedo * (ambient * mix(0.45, 1.0, exposure) + kSunColor * 1.3 * diffuse * sun);
    // Light through the leaf (transmission, stylized): leaves are thin, a leaf lit from behind glows yellow-green. Two
    // shares:
    // - through: the back side faces the sun (independent of the view) – crowns are not solid bodies, the shadow side
    // also gets some light through the leaves in front
    // - forward: you look against the sun – then the whole crown glows at the edge and in gaps (forward scattering)
    // Needles are thicker and packed denser than leaves: they let less through. In the inside of the crown (exposure
    // small) less arrives, and behind shaded parts of the crown only a remainder
    // Transmitted light is lighter and more yellow than the reflected one (chlorophyll filters red and blue more
    // strongly than green), hence its own color instead of the base color; trees with a yellowish tint more yellowish
    // here too
    vec3 transColor = (kind == kSpruce || kind == kPine) ? vec3(0.07, 0.13, 0.03) : vec3(0.17, 0.30, 0.04);
    transColor *= mix(vec3(0.85, 0.9, 0.9), vec3(1.2, 1.1, 0.7), tint);
    float through = max(dot(-n, l), 0.0);
    float forward = pow(max(dot(-v, l), 0.0), 2.0);
    float transmitted = (through * 0.35 + forward) * mix(0.3, 1.0, exposure) * mix(0.35, 1.0, sun);
    col += transColor * kSunColor * transmitted;
    // slight gloss
    col += kSunColor * pow(max(dot(n, normalize(l + v)), 0.0), 24.0) * 0.05 * sun;
    // Torches: leaves are thin, lit from below they glow on the top side too
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.6, 0.5));
    col *= leaf.shade;

    outColor = vec4(finalColor(col, vWorld), kAlphaToCoverage ? leaf.coverage : 1.0);
}
