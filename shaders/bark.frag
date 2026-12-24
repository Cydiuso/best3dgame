#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "tree.glsl"
#include "shadow.glsl"

// Bark of the trees. Color: r = circumference periods K + share of the circumference, g = length along the branch (m),
// b = 2 * bark pattern + occlusion (see src/renderer/TreeData.h). Plus the cut faces of felled trees.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;
layout(location = 4) in float vSun; // from tree.vert, always 1 for bark
layout(location = 5) flat in vec4 vLookA; // color of the bark (cut face: of the wood), a = height where vLookC begins
layout(location = 6) flat in vec4 vLookB; // color in its furrows, a = 1: moss on one side of the foot
layout(location = 7) flat in vec4 vLookC; // color of the bark farther up, a = 1: spines on the ribs

layout(location = 0) out vec4 outColor;

// 1: after the depth prepass (treedepth.frag): discard nothing anymore, see leaves.frag
layout(constant_id = 2) const int kAfterPrepass = 0;

// BarkPattern in src/world/Plants.h
const int kFurrows = 0;
const int kBands = 1;
const int kPlates = 2;
const int kScales = 3;
const int kRibs = 4;    // fleshy stem with lengthwise ribs, one per period around it
const int kBarkCut = 5; // cut face: r = distance from the center (0..1), g = radius (m)

// End grain with growth rings, heartwood and sapwood, a strip of bark outside
vec3 cutWood(float rel, float radius, vec3 world) {
    float wobble = valueNoise(world.xz * 9.0) * 0.6 + valueNoise(world.xz * 31.0) * 0.25;
    float rings = rel * radius / 0.009 + wobble;               // one ring ≈ 9 mm
    float ring = smoothstep(0.55, 0.95, fract(rings));          // dark latewood at the end of every ring
    vec3 early = vLookA.rgb, late = early * vec3(0.645, 0.595, 0.5);
    vec3 wood = mix(early, late, ring * 0.7);
    wood = mix(wood * vec3(0.85, 0.75, 0.65), wood, smoothstep(0.05, 0.6, rel)); // darker heartwood
    wood = mix(wood, wood * 1.15, smoothstep(0.65, 0.85, rel));                   // light sapwood
    wood *= 0.9 + 0.2 * valueNoise(world.xz * 60.0);                              // saw marks
    return mix(wood, mix(vLookB.rgb, vec3(0.14, 0.105, 0.075), 0.37), smoothstep(0.88, 0.93, rel)); // bark
}

// Value noise, periodic in x (so the bark is seamless around the branch)
float periodicNoise(vec2 p, float period) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float x0 = mod(i.x, period), x1 = mod(i.x + 1.0, period);
    float a = hash12(vec2(x0, i.y)), b = hash12(vec2(x1, i.y));
    float c = hash12(vec2(x0, i.y + 1.0)), d = hash12(vec2(x1, i.y + 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// Clusters of spines on the ridges of the ribs: small light stars. f = place across the rib (0..1), pixel in m
float spines(float rib, float f, float v, float pixel) {
    float row = v * 0.75 + hash12(vec2(rib, 3.0)); // one every ~16 cm, shifted from rib to rib
    float shift = (hash12(vec2(floor(row), rib)) - 0.5) * 0.35;
    vec2 d = vec2((f - 0.5) * 0.12, (fract(row) - 0.5 + shift) * 0.16); // m
    float r = length(d), turn = hash12(vec2(rib, floor(row))) * 6.28;
    float ray = abs(sin(atan(d.y, d.x) * 3.0 + turn)) * r / 3.0; // m to the nearest of six spines
    float star = smoothstep(0.0012 + pixel, 0.0012, ray) * smoothstep(0.045, 0.03, r);
    return max(star, smoothstep(0.008 + pixel, 0.006, r)) * smoothstep(0.03, 0.006, pixel); // the cushion they sit on
}

void main() {
    // How the place around the stem changes over the surface (ribs, below); derivatives before any branch
    vec3 px = dFdx(vWorld), py = dFdy(vWorld);
    vec2 du = vec2(dFdx(vColor.r), dFdy(vColor.r));
    if (kAfterPrepass == 0 && !lodKeep(vInstance)) discard;

    int kind = int(floor(vColor.b * 0.5));
    float exposure = clamp(vColor.b - 2.0 * float(kind), 0.0, 1.0);
    // Vertices without a normal (tips of thin twigs): normalize would give NaN – a black square in the HDR image that
    // bloom smears into a bright spot
    vec3 n = dot(vNormal, vNormal) > 1e-12 ? normalize(vNormal) : vec3(0.0, 1.0, 0.0);
    if (kind == kBarkCut) {
        vec3 wood = cutWood(clamp(vColor.r, 0.0, 1.0), vColor.g, vWorld);
        float sunCut = kSunShadows ? sunVisibility(vWorld, n, 0.05) : 1.0;
        outColor = vec4(finalColor(lighting(wood, n, 1.0, sunCut), vWorld), 1.0);
        return;
    }
    // Thin twigs have no whole furrow around the circumference (0): at least one period, otherwise periodicNoise
    // computes mod(x, 0) = NaN – black spots in the HDR image that bloom smears into bright blobs
    float K = max(floor(vColor.r), 1.0);
    float u = fract(vColor.r) * K; // in furrows (one furrow ≈ 12 cm)
    float v = vColor.g / 0.12;     // likewise along the branch

    vec3 albedo;
    float relief; // 0 = furrow, 1 = outer bark
    // Farther up the bark may have another color: it changes over the next 60 % of that height
    vec3 bark = vLookA.rgb;
    float topFrom = vLookA.a * 51.0 / 0.12; // kBarkTopScale, in furrows like v
    if (topFrom > 0.0) bark = mix(bark, vLookC.rgb, smoothstep(topFrom, topFrom * 1.6, v));
    if (kind == kBands) {
        // smooth with dark crosswise lines (lenticels) and dark, cracked bark at the foot
        float marks = periodicNoise(vec2(u * 2.0, v * 9.0), 2.0 * K);
        float patches = periodicNoise(vec2(u, v * 0.35), K);
        float dark = smoothstep(0.74, 0.8, marks) * 0.85;
        float foot = smoothstep(14.0, 4.0, v + patches * 6.0);
        albedo = mix(bark, vLookB.rgb, max(dark, foot * smoothstep(0.35, 0.55, periodicNoise(vec2(u, v * 1.5), K))));
        relief = 1.0 - dark * 0.5;
    } else if (kind == kRibs) {
        float f = fract(u), wide = max(abs(du.x), abs(du.y)) * K; // ribs per pixel
        float ridge = mix(sin(3.14159265 * f), 0.64, smoothstep(0.3, 0.8, wide)); // 1 on the ridge, 0 in the groove
        relief = smoothstep(0.0, 0.7, ridge);
        albedo = mix(vLookB.rgb, bark, relief) * mix(0.92, 1.22, smoothstep(0.75, 1.0, ridge));
        albedo *= 0.88 + 0.24 * periodicNoise(vec2(u * 2.0, v * 0.7), 2.0 * K); // brush strokes
        // The surface falls off to both sides of a ridge: tilt the normal along the gradient of u (m of height per rib)
        vec3 g = cross(px, py);
        vec3 grad = (cross(py, g) * du.x + cross(g, px) * du.y) * K / max(dot(g, g), 1e-16);
        float height = 0.034 * cos(3.14159265 * f) * 3.14159265 * (1.0 - smoothstep(0.3, 0.8, wide));
        vec3 bent = n - clamp(grad * height, -1.5, 1.5);
        n = dot(bent, bent) > 1e-6 ? normalize(bent) : n;
        if (vLookC.a > 0.5) {
            float pixel = max(length(px), length(py));
            albedo = mix(albedo, vec3(0.66, 0.57, 0.38), spines(floor(u), f, v, pixel) * 0.9);
        }
    } else {
        // Furrows along the trunk: narrow grooves where the noise crosses the middle (dense across, stretched along),
        // plus fine structure on the bark. The shorter they are along the trunk, the more it looks like plates and scales
        float stretch = kind == kPlates ? 0.9 : kind == kScales ? 1.6 : 0.3;
        float furrow = abs(periodicNoise(vec2(u * 4.0, v * stretch * 1.5), 4.0 * K) * 2.0 - 1.0);
        float breaks = abs(periodicNoise(vec2(u * 3.0, v * stretch * 4.5), 3.0 * K) * 2.0 - 1.0); // crosswise cracks
        float fine = periodicNoise(vec2(u * 8.0, v * stretch * 6.0), 8.0 * K);
        relief = smoothstep(0.05, 0.3, furrow) * smoothstep(0.0, 0.12, breaks) * (0.7 + 0.3 * fine);
        albedo = mix(vLookB.rgb, bark, relief);
        // some moss and lichen on the north side at the bottom
        float moss = smoothstep(0.2, -0.6, vNormal.z) * smoothstep(25.0, 2.0, v);
        albedo = mix(albedo, vec3(0.05, 0.075, 0.025), moss * 0.35 * relief * vLookB.a);
    }
    albedo *= 0.85 + 0.3 * periodicNoise(vec2(u, v * 0.08), K); // large-scale brightness differences

    float ao = exposure * mix(0.5, 1.0, relief);
    // Shadow ray only nearby; farther away branches and trunks are only a few pixels large, the estimate via the
    // position in the crown is enough there
    float sun = vSun;
    if (kSunShadows)
        sun = distance(vWorld, scene.cameraPosTime.xyz) < 40.0 ? sunVisibility(vWorld, n, 0.1)
                                                               : exposure * exposure * vSun * terrainShade(vWorld);
    // Trunk foot: the trunk begins 0.4 m below the ground (TreeModels.cpp), v counts furrows from there. Up to ~0.6 m
    // above the ground less sky light falls in (matches the darkening of the ground around the trunk,
    // trunkFootOcclusion)
    float foot = mix(0.45, 1.0, smoothstep(0.4 / 0.12, 1.0 / 0.12, v));
    vec3 col = lighting(albedo, n, ao, sun, foot);
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.0, 0.0) * mix(0.5, 1.0, relief)); // furrows darker
    outColor = vec4(finalColor(col, vWorld), 1.0);
}
