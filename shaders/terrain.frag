#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "terrain.glsl"
#include "terrainmaterials.glsl"

// Terrain (terrain.vert). The shader knows seven places by where they lie (terrainmaterials.glsl): in the valley flat
// open ground, ground under plants, bare soil and the shore; on the mountains plants up to the tree line, open ground
// above it, loose slopes, steep rock and high ground. What lies there is the landscape's: its pictures are the layers of
// the textures, its colors stand in GROUND (common.glsl). The standard is a temperate valley: meadow, earth, leaf
// litter, rock, scree, snow, mud.
//
// Two levels:
// - Large-scale (computed here): which place lies where and its base color – patches of the open ground, tree line, rock
// tones, drainage streaks, hollows and ridges. This carries the image from afar.
// - Near (textures, src/renderer/passes/TerrainTextures.h): pebbles, blades, leaves, rock slabs. They only deliver the
// deviation from their mean, the base color stays the large-scale one. In the distance the mipmaps average the detail
// away – no flicker.
// Transitions between materials by the height in the tile: grass grows between the stones instead of blending softly.
// The normal comes per pixel from the normal grids (terrain.glsl) plus that of the textures.
// centroid: with MSAA the pixel center at edges might lie outside the triangle – cut at a grazing angle (far shore, in
// the mirror) the extrapolated position would jump far out there and the lighting would give huge values (colored light
// dots)
layout(location = 0) centroid in vec3 vWorld;
layout(location = 1) centroid in vec4 vColor; // r = occlusion under trees (1 = free), g = shore, b/a = grass mask open/light

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 7) uniform sampler2DArray uGroundAlbedo; // rgb = color, a = height
layout(set = 2, binding = 8) uniform sampler2DArray uGroundNormal; // rg = normal (tile x, y) * 0.5 + 0.5

#define GROUND light.ground // colors and values of the landscape (common.glsl GroundLook)

// How clearly a pattern with wavelength lambda (m) may still show at px m per pixel: 1 = well resolved, 0 = only a few
// pixels large (would flicker)
float visibleAt(float lambda, float px) { return 1.0 - smoothstep(lambda * 0.1, lambda * 0.3, px); }

// Value noise projected from three sides and mixed by the normal ("triplanar"): on steep walls a pattern from above
// would be stretched into vertical stripes. w = weights of the sides (sum 1). Sides with hardly any weight are skipped
// (on flat ground only the view from above remains)
float triNoise(vec3 pos, vec3 w, float scale, float offset) {
    float sum = 0.0;
    if (w.x > 0.01) sum += w.x * latticeNoise(pos.zy * scale + offset);
    if (w.y > 0.01) sum += w.y * latticeNoise(pos.xz * scale + offset);
    if (w.z > 0.01) sum += w.z * latticeNoise(pos.xy * scale + offset);
    return sum / max(w.x * step(0.01, w.x) + w.y * step(0.01, w.y) + w.z * step(0.01, w.z), 1e-4);
}

// ---------------------------------------------------------------------------------------------------------------
// Large-scale rock structure
// ---------------------------------------------------------------------------------------------------------------
// Without this mountains look smoothly modeled from afar: layers and drainage streaks only color, the lighting uses the
// smooth normal of the 8 m grid, and the rock texture (5 m tile) already blurs into its mean after a few dozen meters.
// Hence the same rock texture read additionally at a large scale ("macro texture"): tiles of 37 m and 11 m, projected
// from the sides (weaker from above), with their normal – angular slabs, cracks and ledges that still cast light and
// shadow at a kilometer. Two sizes with an odd ratio and offset, so nothing repeats visibly. Returns xyz = tilt of the
// normal (world), w = brightness factor (around 1).
vec4 macroRock(vec3 pos, vec3 dpx, vec3 dpy, vec3 tw) {
    const float kSize[2] = float[2](37.0, 11.0);     // m per tile
    const float kStrength[2] = float[2](0.9, 0.5);  // tilt
    vec3 mean = textureLod(uGroundAlbedo, vec3(0.5, 0.5, float(kSteepGround)), 20.0).rgb;
    float meanLum = max(dot(mean, vec3(0.333)), 0.003);
    vec3 tilt = vec3(0.0);
    float lum = 0.0, lumWeight = 0.0;
    for (int k = 0; k < 2; ++k) {
        float s = 1.0 / kSize[k];
        vec2 shift = vec2(0.31, 0.67) * float(k + 1);
        for (int axis = 0; axis < 3; ++axis) {
            float w = axis == 0 ? tw.x : axis == 1 ? tw.y * 0.5 : tw.z;
            if (w < 0.1) continue;
            vec2 uv = axis == 0 ? pos.zy : axis == 1 ? pos.xz : pos.xy;
            vec2 dx = axis == 0 ? dpx.zy : axis == 1 ? dpx.xz : dpx.xy;
            vec2 dy = axis == 0 ? dpy.zy : axis == 1 ? dpy.xz : dpy.xy;
            vec3 coord = vec3(uv * s + shift, float(kSteepGround));
            vec2 t = textureGrad(uGroundNormal, coord, dx * s, dy * s).rg * 2.0 - 1.0;
            float l = dot(textureGrad(uGroundAlbedo, coord, dx * s, dy * s).rgb, vec3(0.333));
            tilt += w * kStrength[k] * (axis == 1 ? vec3(t.x, 0.0, t.y) : axis == 0 ? vec3(0.0, t.y, t.x) : vec3(t.x, t.y, 0.0));
            lum += w * l;
            lumWeight += w;
        }
    }
    float bright = lumWeight > 0.0 ? lum / lumWeight / meanLum : 1.0;
    return vec4(tilt, mix(1.0, clamp(bright, 0.5, 1.6), 0.7));
}

// ---------------------------------------------------------------------------------------------------------------
// Ground textures
// ---------------------------------------------------------------------------------------------------------------
struct Ground {
    vec3  detail; // color of the texture / its mean (1 = average)
    float height; // 0..1 in the tile
    vec3  tilt;   // tilt of the normal in world coordinates
};

// One projection: uv in m, derivatives for filtering beforehand (the accesses stand in branches).
// Against visible repetition there are two readings of the tile: normal and scaled by 0.73 and shifted (the two grids
// never lie on top of each other; rotated would be even better, but costs ~0.5 ms with anisotropic filtering).
// Large-scale noise (pick, 0..1) divides the area into patches with one or the other; only in the narrow transition
// both are read and mixed by the height in the tile (the border follows pebbles and blades instead of smearing).
// This way it costs almost nothing extra.
void addProjection(inout Ground g, int layer, vec2 uv, vec2 dx, vec2 dy, float weight, int axis, float pick) {
    float s = 1.0 / GROUND.place[layer].x;
    // only from above: on steep walls it cost ~0.5 ms (the coloring of the rocks breaks up the grid there anyway)
    float sel = axis == 1 ? smoothstep(0.42, 0.58, pick) : 0.0;
    vec4 a = vec4(0.0);
    vec2 t = vec2(0.0);
    if (sel < 0.999) {
        vec3 coord = vec3(uv * s, float(layer));
        a = textureGrad(uGroundAlbedo, coord, dx * s, dy * s);
        t = textureGrad(uGroundNormal, coord, dx * s, dy * s).rg * 2.0 - 1.0;
    }
    if (sel > 0.001) {
        float s2 = s * 0.73;
        vec3 coord2 = vec3(uv * s2 + vec2(0.37, 0.71), float(layer));
        vec4 a2 = textureGrad(uGroundAlbedo, coord2, dx * s2, dy * s2);
        vec2 t2 = textureGrad(uGroundNormal, coord2, dx * s2, dy * s2).rg * 2.0 - 1.0;
        float second = sel >= 0.999 ? 1.0 : smoothstep(-0.1, 0.1, a2.a - a.a + 2.0 * sel - 1.0);
        a = mix(a, a2, second);
        t = mix(t, t2, second);
    }
    g.detail += weight * a.rgb;
    g.height += weight * a.a;
    g.tilt += weight * (axis == 1 ? vec3(t.x, 0.0, t.y) : axis == 0 ? vec3(0.0, t.y, t.x) : vec3(t.x, t.y, 0.0));
}

// A place from above (flat ground) or from three sides (steep rock, loose slopes, high ground, bare soil on walls)
Ground sampleGround(int layer, bool sides, vec3 pos, vec3 dpx, vec3 dpy, vec3 tw, float pick) {
    Ground g = Ground(vec3(0.0), 0.0, vec3(0.0));
    if (!sides) {
        addProjection(g, layer, pos.xz, dpx.xz, dpy.xz, 1.0, 1, pick);
    } else {
        float sum = 0.0;
        if (tw.y > 0.01) { addProjection(g, layer, pos.xz, dpx.xz, dpy.xz, tw.y, 1, pick); sum += tw.y; }
        if (tw.x > 0.01) { addProjection(g, layer, pos.zy, dpx.zy, dpy.zy, tw.x, 0, pick); sum += tw.x; }
        if (tw.z > 0.01) { addProjection(g, layer, pos.xy, dpx.xy, dpy.xy, tw.z, 2, pick); sum += tw.z; }
        g.detail /= sum;
        g.height /= sum;
        g.tilt /= sum;
    }
    // Mean of the tile = smallest mipmap
    vec3 mean = textureLod(uGroundAlbedo, vec3(0.5, 0.5, float(layer)), 20.0).rgb;
    g.detail /= max(mean, vec3(0.003));
    return g;
}

// Shares and base colors of the materials; over() lays a material with share amount over everything so far
float weights[kPlaceCount];
vec3 baseColor[kPlaceCount];
void over(int layer, float amount, vec3 color) {
    amount = clamp(amount, 0.0, 1.0);
    if (amount <= 0.0) return;
    for (int i = 0; i < kPlaceCount; ++i) weights[i] *= 1.0 - amount;
    // If the material already lies below, its base color mixes with the new one
    float before = weights[layer];
    baseColor[layer] = (baseColor[layer] * before + color * amount) / (before + amount);
    weights[layer] = before + amount;
}

// Contact shadows of the grass tufts (src/renderer/lighting/GrassContact.h): 0 = free .. 1 = dense under blades.
// Only near (the grass stands at full density there), faded out towards the edge of the map
layout(set = 0, binding = 3) uniform sampler2D uGrassContact;
float grassContact(vec3 p, float dist) {
    vec4 area = light.grassContact;
    if (area.w < 0.5 || dist > 15.0) return 0.0;
    vec2 uv = (p.xz - area.xy) * area.z;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return 0.0;
    return min(textureLod(uGrassContact, uv, 0.0).r, 1.0) * (1.0 - smoothstep(11.0, 15.0, dist));
}

// Variant of the shader (GraphicsPipelineDesc::shaderVariant), bit 0 = valley patch: the terrain node lies completely
// below 30 m (TerrainRenderer::kValleyTop), the branch for the mountains drops out when creating the pipeline. Decided
// per pixel, phone GPUs always computed it too (branches are often "flat" there: both sides, then select).
// (Bit 1 is read by terrain.vert: coarser grid in the lean path for phone GPUs)
layout(constant_id = 2) const int kTerrainVariant = 0;
const int kTerrainZone = kTerrainVariant & 1;

// ---------------------------------------------------------------------------------------------------------------
// Shader detail "simple" (kSimpleShading: phones, weak GPUs)
// ---------------------------------------------------------------------------------------------------------------
// The same ground zones and colors as main, but compact. Why a separate path instead of shortcuts in main: there share
// and base color per material stand in arrays that are changed in loops (over, sampleGround for every material). On
// phone GPUs the compiler spills that into slow memory – on an Adreno 750 the terrain thus cost ~35 ms per frame,
// although the noise itself only needs ~1 ms. Here the shares stand in two vectors, the base colors are mixed into one
// right away, at most two ground textures are read (once each, from above or from the sides). Without: fine noise
// layers, flowers, large-scale rock structure (macroRock), gloss, wet shore.
vec4 simplePartsA; // shares of the first four places (order as in terrainmaterials.glsl)
vec3 simplePartsB; // ... and of the other three
vec3 simpleBase; // mixed base color

// Like over(): lays a material with share amount over everything so far
void simpleOver(int layer, float amount, vec3 color) {
    amount = clamp(amount, 0.0, 1.0);
    simplePartsA *= 1.0 - amount;
    simplePartsB *= 1.0 - amount;
    if (layer < 4) simplePartsA[layer] += amount;
    else simplePartsB[layer - 4] += amount;
    simpleBase = mix(simpleBase, color, amount);
}
float simpleWeight(int layer) { return layer < 4 ? simplePartsA[layer] : simplePartsB[layer - 4]; }

// How much of its picture the flat ground shows in the color (x) and in the normal (y). A picture shown in full (that of
// a landscape) fades with the distance: over hundreds of meters its tiles would stand there as a grid
vec2 flatShare() {
    float far = smoothstep(20.0, 110.0, length(vWorld - scene.cameraPosTime.xyz));
    return vec2(GROUND.flatMoist.w, GROUND.flatMiddle.w) * mix(1.0, GROUND.flatHighDry.w, far);
}

// Like sampleGround, only one reading of the tile per side
Ground simpleGround(int layer, vec3 pos, vec3 dpx, vec3 dpy, vec3 tw) {
    float s = 1.0 / GROUND.place[layer].x;
    // In the valley patch (kTerrainZone 1) always only from above: there is no rock and scree there, and on phone GPUs
    // the three readings would otherwise all be computed for every material (branch flat); only on very steep earth
    // embankments the tile is then stretched a bit
    bool sides = kTerrainZone != 1 &&
                 (layer == kSteepGround || layer == kLooseGround || layer == kHighGround || layer == kBareGround);
    vec3 w = sides ? tw * step(vec3(0.01), tw) : vec3(0.0, 1.0, 0.0);
    w /= w.x + w.y + w.z;
    Ground g = Ground(vec3(0.0), 0.0, vec3(0.0));
    if (w.y > 0.0) {
        vec3 c = vec3(pos.xz * s, float(layer));
        vec4 a = textureGrad(uGroundAlbedo, c, dpx.xz * s, dpy.xz * s);
        vec2 t = textureGrad(uGroundNormal, c, dpx.xz * s, dpy.xz * s).rg * 2.0 - 1.0;
        g.detail += w.y * a.rgb;
        g.height += w.y * a.a;
        g.tilt += w.y * vec3(t.x, 0.0, t.y);
    }
    if (w.x > 0.0) {
        vec3 c = vec3(pos.zy * s, float(layer));
        vec4 a = textureGrad(uGroundAlbedo, c, dpx.zy * s, dpy.zy * s);
        vec2 t = textureGrad(uGroundNormal, c, dpx.zy * s, dpy.zy * s).rg * 2.0 - 1.0;
        g.detail += w.x * a.rgb;
        g.height += w.x * a.a;
        g.tilt += w.x * vec3(0.0, t.y, t.x);
    }
    if (w.z > 0.0) {
        vec3 c = vec3(pos.xy * s, float(layer));
        vec4 a = textureGrad(uGroundAlbedo, c, dpx.xy * s, dpy.xy * s);
        vec2 t = textureGrad(uGroundNormal, c, dpx.xy * s, dpy.xy * s).rg * 2.0 - 1.0;
        g.detail += w.z * a.rgb;
        g.height += w.z * a.a;
        g.tilt += w.z * vec3(t.x, t.y, 0.0);
    }
    vec3 mean = textureLod(uGroundAlbedo, vec3(0.5, 0.5, float(layer)), 20.0).rgb; // mean = smallest mipmap
    g.detail /= max(mean, vec3(0.003));
    if (layer == kFlatGround) { // damped as in main
        vec2 share = flatShare();
        g.detail = mix(vec3(1.0), g.detail, share.x);
        g.tilt *= share.y;
    }
    return g;
}

vec3 simpleTerrain() {
    vec2 p = vWorld.xz;
    float height = vWorld.y; // m above the valley
    float dist = length(vWorld - scene.cameraPosTime.xyz);
    vec3 dpx = dFdx(vWorld), dpy = dFdy(vWorld);
    float px = max(length(dpx), length(dpy)); // m per pixel
    vec3 n = normalize(terrainNormal(p));
    float slope = 1.0 - n.y;
    vec3 tw = pow(abs(n), vec3(4.0));
    tw /= tw.x + tw.y + tw.z;

    // --- Valley floor (as in main: grass mask, moisture, broken-up border to the ground under plants) ---
    float open = vColor.b, lit = vColor.a;
    float moisture = latticeNoise(p * 0.12 + 41.0); // 0 dry .. 1 moist
    float breakup = (latticeNoise(p * 0.25 + 13.0) - 0.5) * 0.35 - 0.15 * (moisture - 0.5);
    float cover = open * (0.08 + 0.92 * lit);
    float canopy = (1.0 - smoothstep(0.1, 0.85, lit + breakup)) * (1.0 - smoothstep(0.35, 0.65, cover + 0.2 * breakup));
    float bare = 1.0 - smoothstep(0.0, 0.12, open + breakup * 0.6);
    float tint = latticeNoise(p * 0.15 + 21.0);
    vec3 blade = grassAlbedo(p);
    vec3 flatColor = mix(mix(GROUND.flatPale.rgb, GROUND.flatMiddle.rgb, smoothstep(0.2, 0.6, tint)),
                         GROUND.flatLight.rgb, smoothstep(0.55, 0.9, tint));
    flatColor = mix(flatColor, GROUND.flatMoist.rgb, smoothstep(0.45, 0.85, moisture) * 0.7);
    flatColor = mix(mix(flatColor, blade, 0.25), GROUND.flatSparse.rgb, 0.15 + 0.3 * (1.0 - cover));
    simplePartsA = vec4(1.0, 0.0, 0.0, 0.0);
    simplePartsB = vec3(0.0);
    simpleBase = flatColor;
    // Ground under plants: litter and humus, lighter and more like the open ground towards the edge
    float litter = latticeNoise(p * 0.2 + 3.0);
    vec3 plantsColor = mix(GROUND.plantsDeep.rgb, GROUND.plantsLitter.rgb, smoothstep(0.3, 0.7, litter))
                     * mix(1.1, 0.7, moisture);
    plantsColor = mix(mix(flatColor, GROUND.plantsEdge.rgb, 0.55), plantsColor, smoothstep(0.55, 1.0, canopy));
    simpleOver(kPlantGround, canopy, plantsColor);
    simpleOver(kBareGround, bare * (1.0 - canopy) * GROUND.bareDry.w, mix(GROUND.bareDry.rgb, GROUND.bareMoist.rgb, moisture));
    simpleOver(kBareGround, smoothstep(0.30, 0.55, slope), GROUND.bareSlope.rgb); // steep slopes
    simpleOver(kShoreGround, vColor.g, GROUND.shore.rgb);

    // --- Mountains (as in main, with less noise) ---
    if (kTerrainZone != 1 && height > 30.0) {
        float large = latticeNoise(p * 0.02);
        float ground = latticeNoise(p * 0.004) - 0.5;
        float cavity = terrainCavity(p);
        float hollow = smoothstep(0.03, 0.45, cavity), crest = smoothstep(0.03, 0.35, -cavity);
        float shadeHollow = (1.0 - 0.3 * hollow) * (1.0 + 0.1 * crest);
        float treeLine = 650.0 + 180.0 * ground + 80.0 * hollow;
        float woods = smoothstep(0.48, 0.58, latticeNoise(p * 0.0025 + 40.0) + 0.12 * hollow - 0.1 * crest)
                    * smoothstep(60.0, 140.0, height)
                    * (1.0 - smoothstep(treeLine - 60.0, treeLine, height)) * (1.0 - smoothstep(0.35, 0.5, slope));
        simpleOver(kPlantGround, woods * GROUND.farPlants.w, GROUND.farPlants.rgb);
        vec3 alpine = mix(blade * GROUND.flatHigh.rgb, GROUND.flatHighDry.rgb,
                          smoothstep(0.45, 0.75, large) * 0.6 * (1.0 - hollow));
        simpleOver(kFlatGround, smoothstep(treeLine - 40.0, treeLine + 100.0, height), alpine * shadeHollow);
        float kind = latticeNoise(p * 0.004 + 7.0) * 0.6 + large * 0.4;
        vec3 rock = mix(GROUND.steepCool.rgb, GROUND.steepWarm.rgb, smoothstep(0.35, 0.7, kind));
        float sideW = tw.x + tw.z; // drainage streaks on steep walls (only the coarse ones)
        float streak = sideW > 0.05 ? (tw.x * latticeNoise(vec2(vWorld.z * 0.065, height * 0.0065))
                                       + tw.z * latticeNoise(vec2(vWorld.x * 0.065, height * 0.0065 + 5.0))) / sideW : 0.5;
        rock *= clamp(0.75 + 0.5 * (mix(0.5, streak, visibleAt(15.0, px)) - 0.5) * sideW, 0.35, 1.4) * shadeHollow;
        float rocky = max(smoothstep(0.30, 0.50, slope + 0.15 * crest - 0.12 * hollow) * smoothstep(30.0, 150.0, height),
                          smoothstep(treeLine + 150.0, treeLine + 400.0, height + 80.0 * (large - 0.5) - 120.0 * hollow));
        float scree = max(smoothstep(0.18, 0.30, slope), hollow * smoothstep(0.12, 0.25, slope)) * (1.0 - rocky)
                    * smoothstep(treeLine - 150.0, treeLine + 50.0, height);
        simpleOver(kLooseGround, scree * 0.85, GROUND.loose.rgb * (0.85 + 0.3 * large) * shadeHollow);
        simpleOver(kSteepGround, rocky, rock);
        float highLine = GROUND.high.w + 220.0 * ground + 60.0 * (large - 0.5) - 180.0 * hollow + 60.0 * crest;
        float highest = smoothstep(highLine, highLine + 80.0, height)
                   * (1.0 - smoothstep(0.40 + 0.15 * hollow, 0.65 + 0.15 * hollow, slope));
        simpleOver(kHighGround, highest, GROUND.high.rgb * (0.93 + 0.1 * large) * (1.0 - 0.15 * hollow));
    }

    // --- Ground textures: the two materials with the largest share, mixed by their shares ---
    int first = kFlatGround, second = kFlatGround;
    float w1 = -1.0, w2 = -1.0;
    for (int i = 0; i < kPlaceCount; ++i) {
        float w = simpleWeight(i);
        if (w > w1) {
            w2 = w1;
            second = first;
            w1 = w;
            first = i;
        } else if (w > w2) {
            w2 = w;
            second = i;
        }
    }
    Ground g = simpleGround(first, vWorld, dpx, dpy, tw);
    vec3 detail = g.detail, tilt = g.tilt;
    if (w2 > 0.05) {
        Ground g2 = simpleGround(second, vWorld, dpx, dpy, tw);
        float b = w2 / (w1 + w2);
        detail = mix(detail, g2.detail, b);
        tilt = mix(tilt, g2.tilt, b);
    }
    vec3 albedo = simpleBase * detail;

    // Grass sward instead of the thinned tufts (as in main, only the largest tufts)
    float sward = cover * (1.0 - smoothstep(0.17, 0.24, slope)) * (1.0 - smoothstep(380.0, 420.0, height));
    float thinned = 1.0 - grassKeep(dist);
    if (sward * thinned > 0.01) {
        float tufts = mix(0.5, latticeNoise(p * 0.3 + 41.0), visibleAt(3.5, px)) * 0.3 + 0.35;
        vec3 swardColor = mix(blade, vec3(dot(blade, vec3(0.3, 0.59, 0.11))), 0.25)
                        * mix(vec3(1.0, 0.97, 0.85), vec3(0.8, 0.92, 0.8), moisture) * mix(0.55, 1.3, tufts);
        albedo = mix(albedo, swardColor, sward * thinned * 0.85);
        tilt *= 1.0 - 0.5 * sward * thinned;
    }
    float vary = tint - 0.5; // large-scale variation of brightness and warmth
    albedo *= mix(vec3(1.0 + 0.1 * vary), vec3(1.0 + 0.16 * vary, 1.0 + 0.1 * vary, 1.0 - 0.06 * vary), GROUND.flatHigh.w);
    vec3 shadeNormal = normalize(n + tilt);

    // Light as in main (contact with the grass darkens sky light and some sun)
    float sunVisible = sunVisibility(vWorld, n, 0.05);
    float indirect = 1.0 - 0.3 * sward;
    sunVisible *= 1.0 - 0.15 * sward;
    float contact = grassContact(vWorld, dist);
    indirect *= 1.0 - 0.55 * contact;
    sunVisible *= 1.0 - 0.45 * contact;
    vec3 col = lighting(albedo, shadeNormal, vColor.r, sunVisible, indirect);
    col = addLocalLight(col, albedo * pointLighting(vWorld, shadeNormal, 0.0, 0.0) * mix(1.0, indirect, 0.5));
    return finalColor(col, vWorld);
}

void main() {
    if (kSimpleShading) { // specialization constant: the rest of main then drops out when creating the pipeline
        outColor = vec4(simpleTerrain(), 1.0);
        return;
    }
    vec2 p = vWorld.xz;
    float height = vWorld.y; // m above the valley
    float dist = length(vWorld - scene.cameraPosTime.xyz);
    vec3 dpx = dFdx(vWorld), dpy = dFdy(vWorld);
    float px = max(length(dpx), length(dpy)); // m per pixel (more on slanted surfaces)
    float near = 1.0 - smoothstep(8.0, 35.0, dist);
    vec3 n = normalize(terrainNormal(p));
    float slope = 1.0 - n.y;
    vec3 tw = pow(abs(n), vec3(4.0));
    tw /= tw.x + tw.y + tw.z;

    for (int i = 0; i < kPlaceCount; ++i) {
        weights[i] = 0.0;
        baseColor[i] = vec3(0.0);
    }

    // --- Valley floor ---------------------------------------------------------------------------------------------
    // Grass mask (world/Grass.cpp grassMask): the same by which the grass grows. b = open (dense, patchy, bare
    // patches), a = light under the crowns with a frayed edge. Ground under plants there, bare soil at the few
    // bare spots in the open; flat ground in between. Edges broken up by noise (~4 m and ~1 m) and pushed by moisture and trunks,
    // the tiles then mix by their height (blades grow into the joints).
    float open = vColor.b, lit = vColor.a;
    // Large-scale ground zones (2-10 m, slightly warped so the patches are not round): moist/dry and mossy. They
    // control color, material and gloss – so the same ground never looks the same anywhere
    vec2 warped = p + vec2(latticeNoise(p * 0.06 + 3.0), latticeNoise(p * 0.06 + 8.0)) * 6.0;
    float moisture = latticeNoise(warped * 0.12 + 41.0) * 0.65 + latticeNoise(warped * 0.35 + 5.0) * 0.35; // 0 dry .. 1 moist
    float mossy = smoothstep(0.5, 0.75, latticeNoise(warped * 0.22 + 77.0) * 0.7 + moisture * 0.3);
    // Nearness to trunks (trunk foot grid, 1 = free): humus and roots there instead of green
    float trunkNear = dist < 80.0 ? 1.0 - trunkFootOcclusion(p) : 0.0;
    // Break up the border: noise in two sizes (~4 m tongues, ~1 m fringes), the ground under plants reaches farther out
    // where moist and at trunks
    float breakup = (latticeNoise(warped * 0.25 + 13.0) - 0.5) * 0.35 + (latticeNoise(p * 1.1 + 2.0) - 0.5) * 0.15
                  - 0.15 * (moisture - 0.5) - 0.5 * trunkNear;
    float cover = open * (0.08 + 0.92 * lit);
    // Under plants only where little grass grows (the same mask as the grass): dense grass never stands on bare leaves
    // – the edge may fray but not wander under the blades
    float canopy = (1.0 - smoothstep(0.1, 0.85, lit + breakup)) * (1.0 - smoothstep(0.35, 0.65, cover + 0.2 * breakup));
    float bare = 1.0 - smoothstep(0.0, 0.12, open + breakup * 0.6);
    // Flat open ground: no uniform color but patches of four shades (standard: overgrown ground in moss green, olive,
    // yellow-green, gray-green), interspersed with bare soil; dry zones lighter, moist ones darker and richer
    float tint = latticeNoise(warped * 0.15 + 21.0);
    vec3 flatColor = mix(mix(GROUND.flatPale.rgb, GROUND.flatMiddle.rgb, smoothstep(0.2, 0.6, tint)),
                         GROUND.flatLight.rgb, smoothstep(0.55, 0.9, tint));
    flatColor = mix(flatColor, GROUND.flatMoist.rgb, smoothstep(0.45, 0.85, moisture) * 0.7);
    flatColor = mix(flatColor, grassAlbedo(p), 0.25); // matching the blades above
    weights[kFlatGround] = 1.0;
    // the sparser the grass, the earthier
    baseColor[kFlatGround] = mix(flatColor, GROUND.flatSparse.rgb, 0.15 + 0.3 * (1.0 - cover));
    // Patches with the picture of the ground under plants in the colors of the open one (standard: plant remains and
    // short moss instead of a carpet of blades)
    over(kPlantGround, mossy * GROUND.flatLight.w * (1.0 - canopy), mix(GROUND.flatMoist.rgb, GROUND.flatMiddle.rgb, 0.4) * 1.4);
    // Dry, sparse spots: bare soil shining through
    float dryPatch = smoothstep(0.62, 0.85, latticeNoise(warped * 0.3 + 61.0)) * (1.0 - moisture) * (1.0 - canopy);
    over(kBareGround, dryPatch * GROUND.flatPale.w, GROUND.bareSpot.rgb);

    // Under plants: litter (standard: warm brown) and humus (almost black) in patches of ~5 m, darker when moist, humus
    // and root earth at the trunks; cushions of the open ground in between
    float litter = latticeNoise(warped * 0.2 + 3.0);
    vec3 plantsColor = mix(GROUND.plantsDeep.rgb, GROUND.plantsLitter.rgb, smoothstep(0.3, 0.7, litter));
    plantsColor = mix(plantsColor, GROUND.plantsDry.rgb, smoothstep(0.7, 0.9, latticeNoise(warped * 0.45 + 9.0)) * 0.6); // dry leaves
    plantsColor *= mix(1.1, 0.7, moisture);                    // darker when moist
    plantsColor = mix(plantsColor, GROUND.plantsTrunk.rgb, trunkNear * 0.6); // humus at the trunk
    // Lighter and greener towards the edge (litter with remains of grass and moss): only the core under dense crowns is
    // dark, so the ground under plants fades out instead of breaking off as a dark patch
    float core = smoothstep(0.55, 1.0, canopy);
    plantsColor = mix(mix(baseColor[kFlatGround], GROUND.plantsEdge.rgb, 0.55), plantsColor, core);
    over(kPlantGround, canopy, plantsColor);
    // Bare cores in the open: earth, only half covering (grass grows into it), dry to dark-moist
    over(kBareGround, bare * (1.0 - canopy) * GROUND.bareDry.w, mix(GROUND.bareDry.rgb, GROUND.bareMoist.rgb, moisture));
    // Cushions of the open ground under plants (standard: moss; ~3 m, only where it is moist; not directly at the trunk)
    float moss = smoothstep(0.55, 0.8, latticeNoise(p * 0.33 + 77.0)) * smoothstep(0.4, 0.7, moisture) * (1.0 - trunkNear);
    over(kFlatGround, canopy * moss * 0.8, GROUND.flatMoist.rgb * 0.8);
    // Steep slopes: bare soil
    over(kBareGround, smoothstep(0.30, 0.55, slope), GROUND.bareSlope.rgb * (0.85 + 0.3 * latticeNoise(p * 0.05 + 3.0)));
    // Shore of the pond, lakes and rivers
    over(kShoreGround, vColor.g, GROUND.shore.rgb);

    // --- Mountains: plants on the lower slopes, above them open ground, loose slopes, steep rock, high ground at the top
    // Only from 30 m above the valley (below that none of it has an effect): saves almost all noise on the valley floor
    if (kTerrainZone != 1 && height > 30.0) {
        float large = triNoise(vWorld, tw, 0.02, 0.0); // ~50 m: color patches
        float ground = latticeFbm(p * 0.004) - 0.5;
        // Hollows and ridges from the shape (precomputed, terrain.glsl): structure the slope at every distance
        float cavity = terrainCavity(p);
        float hollow = smoothstep(0.03, 0.45, cavity), crest = smoothstep(0.03, 0.35, -cavity);
        float shadeHollow = (1.0 - 0.3 * hollow) * (1.0 + 0.1 * crest); // hollows darker, ridges catch light

        // Plants (standard: dark, bluish green) in large patches up to the tree line, preferably in hollows: from afar a
        // surface of dark crowns
        float treeLine = 650.0 + 180.0 * ground + 80.0 * hollow;
        float woods = smoothstep(0.48, 0.58, latticeFbm(p * 0.0025 + 40.0) + 0.12 * hollow - 0.1 * crest)
                    * smoothstep(60.0, 140.0, height)
                    * (1.0 - smoothstep(treeLine - 60.0, treeLine, height)) * (1.0 - smoothstep(0.35, 0.5, slope));
        float crowns = mix(1.0, 0.6 + 0.8 * latticeNoise(p * 0.3), visibleAt(3.5, px)); // single crowns dabbed
        over(kPlantGround, woods * GROUND.farPlants.w, GROUND.farPlants.rgb * (0.85 + 0.3 * latticeNoise(p * 0.03)) * crowns);

        // Open ground above the tree line: patches from lush to dry, lusher in hollows
        vec3 alpine = grassAlbedo(p) * GROUND.flatHigh.rgb;
        alpine = mix(alpine, GROUND.flatHighDry.rgb, smoothstep(0.45, 0.75, large) * 0.6 * (1.0 - hollow));
        over(kFlatGround, smoothstep(treeLine - 40.0, treeLine + 100.0, height), alpine * shadeHollow);

        // Rock: several rock tones in large patches (standard: gray-bluish, ochre, dark), on top vertical drainage streaks on
        // steep walls and layer bands
        float kind = latticeNoise(p * 0.004 + 7.0) * 0.6 + large * 0.4;
        vec3 rockBase = mix(GROUND.steepCool.rgb, GROUND.steepWarm.rgb, smoothstep(0.35, 0.7, kind));
        rockBase = mix(rockBase, GROUND.steepDark.rgb, smoothstep(0.55, 0.8, latticeNoise(p * 0.009 + 21.0)) * 0.7);
        // Drainage streaks: noise from the side, stretched 10x vertically (~15 m wide, ~150 m long; fine ~4 m)
        float sideW = tw.x + tw.z;
        float streak = sideW > 0.05 ? (tw.x * latticeNoise(vec2(vWorld.z * 0.065, height * 0.0065))
                                       + tw.z * latticeNoise(vec2(vWorld.x * 0.065, height * 0.0065 + 5.0))) / sideW : 0.5;
        float streakFine = sideW > 0.05 ? (tw.x * latticeNoise(vec2(vWorld.z * 0.25, height * 0.025 + 9.0))
                                           + tw.z * latticeNoise(vec2(vWorld.x * 0.25, height * 0.025 + 3.0))) / sideW : 0.5;
        float streaks = mix(0.5, streak, visibleAt(15.0, px)) * 0.7 + mix(0.5, streakFine, visibleAt(4.0, px)) * 0.3;
        float warp = 30.0 * large + dot(p, vec2(0.03, -0.02));
        float bandsCoarse = latticeNoise(vec2((height + warp) * 0.055, 7.0)) * visibleAt(18.0, px);
        float strata = latticeNoise(vec2((height + warp) * 0.17, 3.0)) * visibleAt(6.0, px);
        float tone = 0.75 + 0.5 * (streaks - 0.5) * sideW + 0.35 * (bandsCoarse - 0.25) + 0.25 * (strata - 0.5);
        vec3 rock = rockBase * clamp(tone, 0.35, 1.4) * shadeHollow;
        rock = mix(rock, rock * GROUND.steepGrowth.rgb, smoothstep(0.6, 0.85, large) * 0.5 * (1.0 - crest)); // lichen

        // Rock on steep parts and ridges, open ground and loose slopes hold in hollows
        float rocky = max(smoothstep(0.30, 0.50, slope + 0.15 * crest - 0.12 * hollow) * smoothstep(30.0, 150.0, height),
                          smoothstep(treeLine + 150.0, treeLine + 400.0, height + 80.0 * (large - 0.5) - 120.0 * hollow));

        // Loose slopes at the foot of the rocks and in gullies
        float scree = max(smoothstep(0.18, 0.30, slope), hollow * smoothstep(0.12, 0.25, slope)) * (1.0 - rocky)
                    * smoothstep(treeLine - 150.0, treeLine + 50.0, height);
        over(kLooseGround, scree * 0.85, GROUND.loose.rgb * (0.85 + 0.3 * large) * shadeHollow);
        over(kSteepGround, rocky, rock);
        // High ground (standard: snow) on flatter spots far up, lower down in hollows and gullies, blown away on ridges
        float highLine = GROUND.high.w + 220.0 * ground + 60.0 * (large - 0.5) - 180.0 * hollow + 60.0 * crest;
        float highest = smoothstep(highLine, highLine + 80.0, height)
                   * (1.0 - smoothstep(0.40 + 0.15 * hollow, 0.65 + 0.15 * hollow, slope));
        over(kHighGround, highest, GROUND.high.rgb * (0.93 + 0.1 * large) * (1.0 - 0.15 * hollow));
    }

    // --- Read the textures and mix by height ----------------------------------------------------------------
    // Every material with a notable share is read; in the transition whatever lies higher in its tile wins (pebbles
    // stick out of the grass, grass grows into the joints)
    // Which reading of the tiles (addProjection): patches of ~20 m, the edge a bit restless. Larger than a pixel group
    // of the GPU even in the distance – otherwise neighboring pixels compute both branches
    float pick = latticeNoise(p * 0.05) * 0.85 + latticeNoise(p * 0.4 + 9.0) * 0.15;
    Ground ground[kPlaceCount];
    float score[kPlaceCount];
    float best = -1.0;
    for (int i = 0; i < kPlaceCount; ++i) {
        score[i] = -1.0;
        if (weights[i] < 0.004) continue;
        bool sides = i == kSteepGround || i == kLooseGround || i == kHighGround || i == kBareGround;
        ground[i] = sampleGround(i, sides, vWorld, dpx, dpy, tw, pick);
        score[i] = weights[i] + 0.5 * ground[i].height;
        best = max(best, score[i]);
    }
    // In the distance the tiles have blurred into their mean, the height says nothing anymore there: then mix softly by
    // the shares (otherwise hard edges as if cut out)
    float far = smoothstep(0.015, 0.06, px);
    // Width of the transition: narrow on the mountain (grass between stones), wider in the valley – open ground and
    // that under plants blend softly there instead of switching hard at the tiles
    float window = height < 30.0 ? 0.5 : 0.2;
    float sharpTotal = 0.0;
    for (int i = 0; i < kPlaceCount; ++i)
        if (score[i] >= 0.0) sharpTotal += max(score[i] - (best - window), 0.0);
    vec3 albedo = vec3(0.0), tilt = vec3(0.0);
    vec2 share = flatShare();
    for (int i = 0; i < kPlaceCount; ++i) {
        if (score[i] < 0.0) continue;
        float b = mix(max(score[i] - (best - window), 0.0) / max(sharpTotal, 1e-4), weights[i], far);
        // The standard picture of the flat ground (blades, very fine-grained) only damped: fully it looked like carpet;
        // shape and color come from the ground zones and the real blades above
        vec3 detail = i == kFlatGround ? mix(vec3(1.0), ground[i].detail, share.x) : ground[i].detail;
        albedo += b * baseColor[i] * detail;
        tilt += b * ground[i].tilt * (i == kFlatGround ? share.y : 1.0);
    }

    // Scattered flowers (yellow and white) in the grass of the valley (a landscape may have none)
    vec2 cell = floor(p * 1.5);
    vec2 inCell = fract(p * 1.5);
    vec2 flowerPos = vec2(hash12(cell + 3.0), hash12(cell + 5.0)) * 0.6 + 0.2;
    float flower = step(0.965, hash12(cell)) * (1.0 - smoothstep(0.05, 0.09, length(inCell - flowerPos))) * near
                 * weights[kFlatGround] * step(height, 30.0) * GROUND.flatSparse.w;
    vec3 flowerColor = hash12(cell + 11.0) > 0.5 ? vec3(0.85, 0.65, 0.05) : vec3(0.80, 0.80, 0.75);
    albedo = mix(albedo, flowerColor, flower);

    // Rock structure that carries from afar too (macroRock): light and color of the rocks
    if (weights[kSteepGround] > 0.02) {
        vec4 macro = macroRock(vWorld, dpx, dpy, tw);
        float r = weights[kSteepGround];
        tilt += macro.xyz * r;
        albedo *= mix(1.0, macro.w, r);
    }
    vec3 shadeNormal = normalize(n + tilt);

    // Grass sward instead of the thinned tufts (src/renderer/GrassData.h): where grass grows, the ground becomes the
    // color and structure of the grass to the same degree that the tufts become fewer with the distance – blade color
    // (grassAlbedo as in grass.vert), dark gaps and lighter tuft heads (~1 m and ~0.3 m, only while they are several
    // pixels large).
    // Near, the real grass stands above it, from ~75 m the ground carries the meadow alone – without a line in between.
    // sward = share of grass at this spot (the same mask as the grass; no grass on steep slopes and high on the
    // mountain)
    float sward = cover * (1.0 - smoothstep(0.17, 0.24, slope)) * (1.0 - smoothstep(380.0, 420.0, height));
    float thinned = 1.0 - grassKeep(dist);
    if (sward * thinned > 0.01) {
        float tufts = mix(0.5, latticeNoise(p * 0.3 + 41.0), visibleAt(3.5, px)) * 0.3
                    + mix(0.5, latticeNoise(p * 1.1 + 17.0), visibleAt(1.0, px)) * 0.45
                    + mix(0.5, latticeNoise(p * 3.3 + 29.0), visibleAt(0.3, px)) * 0.25;
        // Blades look more matte than their base color through their own shading: somewhat desaturated
        vec3 swardColor = grassAlbedo(p);
        swardColor = mix(swardColor, vec3(dot(swardColor, vec3(0.3, 0.59, 0.11))), 0.25)
                   * mix(vec3(1.0, 0.97, 0.85), vec3(0.8, 0.92, 0.8), moisture) * mix(0.55, 1.3, tufts);
        albedo = mix(albedo, swardColor, sward * thinned * 0.85);
        tilt *= 1.0 - 0.5 * sward * thinned; // blades hide the relief of the ground tile
        shadeNormal = normalize(n + tilt);
    }

    // Color variation: slight, large-scale variation of brightness and warmth (~10 m), so the same ground does not look
    // the same everywhere – painted, not tiled
    float vary = latticeNoise(p * 0.11 + 5.0) - 0.5;
    albedo *= mix(vec3(1.0 + 0.1 * vary), vec3(1.0 + 0.16 * vary, 1.0 + 0.1 * vary, 1.0 - 0.06 * vary), GROUND.flatHigh.w);

    // Gloss per place (share of reflected light; the standard: grass matte, litter and earth hardly, rock a bit, mud
    // moist, snow slightly shimmering). Distributed in patches (~8 m): sometimes a moister, sometimes a dry spot.
    float gloss = 0.0;
    for (int i = 0; i < kPlaceCount; ++i) gloss += weights[i] * GROUND.place[i].y;
    gloss *= mix(0.3, 1.7, latticeNoise(p * 0.13 + 21.0));
    // Moist ground in the valley (ground zones above) shines matte: dark earth and humus more than grass
    if (height < 30.0)
        gloss += smoothstep(0.55, 0.85, moisture) * 0.06 * (weights[kPlantGround] + weights[kBareGround] + 0.3 * weights[kFlatGround]);

    // Without ray tracing the precomputed occlusion under the crowns also darkens the sun, with ray tracing the real
    // shadow takes over. The shadow test takes the smooth normal (otherwise stripes through the relief).
    // Wet shore strip: the ground just above the water line is moist – darker, richer and glossy. Frayed at the top; in
    // wind it reaches higher (the waves slosh farther up). Under water everything is wet.
    float wet = 0.0;
    // Only where the grid reports shore (vColor.g, close to the real shore line): otherwise a lower slope around a pond
    // on a knoll would count as wet
    float nearShore = smoothstep(0.0, 0.08, vColor.g);
    if (light.pond.w > 0.0 && nearShore > 0.0 && distance(p, light.pond.xz) < light.pond.w + 3.0) {
        float above = height - light.pond.y;
        float reach = 0.05 + 0.08 * light.wind.z + 0.05 * latticeNoise(p * 1.7); // m above the water
        wet = (1.0 - smoothstep(reach * 0.5, reach, above)) * nearShore;
        albedo *= mix(vec3(1.0), vec3(0.6, 0.57, 0.52), wet); // wet: darker, rather warmer
        // Above it a narrow fringe of moist earth (up to ~0.2 m above the wet edge – the terrain around the pond is
        // flat, more would hit the whole meadow right away): a bit darker and matte glossy
        // (below 0.3 m: the leveled surroundings lie 0.35 m above the water and stay dry)
        float damp = (1.0 - smoothstep(reach, min(reach + 0.2, 0.3), above)) * (1.0 - wet) * nearShore;
        albedo *= mix(1.0, 0.85, damp);
        gloss = max(gloss, 0.08 * damp);
    }

    float sunVisible = sunVisibility(vWorld, n, 0.05);
    // Contact with grass and trunks:
    // - Grass: the blades take sky light and some sun from the ground (thin blades that no shadow shows). Near this is
    // the ground between the tufts, far the grass sward that shades itself – hence the same at every distance
    // (otherwise the meadow would suddenly get lighter where the grass thins out).
    // - Trunk foot: less sky light (trunkFootOcclusion), only near
    // Both only darken the indirect light or the sun a little – the ground under plants should not get darker.
    float indirect = 1.0 - 0.3 * sward;
    sunVisible *= 1.0 - 0.15 * sward;
    // - Near additionally under every tuft (GrassContact): the blades stand dense there, the ground in between gets
    // hardly any sky – so the grass stands on the ground instead of floating above it
    float contact = grassContact(vWorld, dist);
    indirect *= 1.0 - 0.55 * contact;
    sunVisible *= 1.0 - 0.45 * contact; // grass casts no shadows in shadow maps and RT scene
    if (dist < 60.0 && height < 30.0) indirect *= mix(trunkFootOcclusion(p), 1.0, smoothstep(40.0, 60.0, dist));
    vec3 col = lighting(albedo, shadeNormal, vColor.r, sunVisible, indirect);
    col = addLocalLight(col, albedo * pointLighting(vWorld, shadeNormal, 0.0, 0.0) * mix(1.0, indirect, 0.5)); // torches
    if (gloss > 0.002) {
        // Weak gloss (rough surface): the glossier, the sharper. Not too wide – flat against the light a milky shimmer
        // would otherwise lie over the whole surface
        vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
        vec3 h = normalize(scene.sunDir.xyz + v);
        float shininess = mix(20.0, 60.0, clamp(gloss * 6.0, 0.0, 1.0));
        float spec = pow(max(dot(shadeNormal, h), 0.0), shininess) * (shininess + 8.0) / 25.0;
        col += kSunColor * spec * gloss * sunVisible * step(0.0, dot(n, scene.sunDir.xyz));
    }
    if (wet > 0.0) {
        // Gloss: sunlight and a hint of sky, reflected by the moist (almost smooth) surface
        vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
        vec3 wetNormal = normalize(mix(shadeNormal, n, 0.6));
        vec3 r = reflect(-v, wetNormal);
        float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(wetNormal, v), 0.0), 5.0);
        vec3 shine = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 80.0) * 1.2
                   * sunVisible + skyColor(r) * fresnel * 0.12;
        col += shine * wet * wet;
    }
    outColor = vec4(finalColor(col, vWorld), 1.0);
}
