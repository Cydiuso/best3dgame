// Leaf pattern of the leaf cards (for leaves.frag, treeshadow.frag and the shadow ray in shadow.glsl).
// Needs common.glsl and tree.glsl.
//
// The pattern itself (single leaves, needle twigs, needle clusters) is procedural, but only computed once at startup:
// leafbake.frag (-> LEAF_BAKE) bakes it per leaf shape into a layer of the leaf atlas
// (src/renderer/passes/PatternAtlas.h, set 0 binding 4). In the picture and in the shadow maps leafPattern() only reads
// this texture – computing the pattern per pixel (three leaf layers with two random values each, and that for each of
// the many overlapping cards) cost almost half of the frame time on integrated GPUs.
// So the leaf edges stay sharp even from close by, the atlas holds no finished edge but a ramp of kLeafRampUv width
// around the edge (like a distance field); leafPattern() turns it into the pixel-wide edge.
#ifndef LEAFPATTERN_GLSL
#define LEAFPATTERN_GLSL

// Must match PatternAtlas::kLeafSize: texels in card coordinates (the card runs from -1 to 1)
const float kLeafTexelUv = 2.0 / 1024.0;
// Width of the edge ramp in the atlas (6 texels): small enough that no leaf shape passes into its far pattern (leafFar)
// while baking, wide enough for smooth edges at strong magnification
const float kLeafRampUv = 6.0 * kLeafTexelUv;

// LeafShape in src/world/Plants.h
const int kBroad = 0; // large leaves
const int kSmall = 1; // small leaves
const int kTwigs = 2; // flat twigs with needles or leaflets on both sides
const int kTufts = 3; // long needles radiating from a middle
const int kFronds = 4; // a long feather leaf: leaflets on both sides of a rib (a strip along the frond instead of a card)
bool isFeather(int kind) { return kind == kTwigs || kind == kFronds; } // (these have an outline of the whole, no tilt)

const float kFrondRows = 17.0, kFrondSlant = 3.8; // leaflets along the frond, by how many of them one runs forwards

struct Leaf {
    float coverage; // 0..1 share of the pixel
    float shade;    // brightness of this leaf
    vec2  tilt;     // tilt of this leaf (changes the lighting)
};

// Number -> coverage, with an edge width of one pixel
float edgeCoverage(float dist, float pixel) { return clamp(dist / pixel + 0.5, 0.0, 1.0); }

// For the distance, when leaves or needles are smaller than a pixel: every pixel is covered entirely or not at all with
// probability density. A medium alpha would not work – alpha-to-coverage always gives the same samples to the same
// alpha, cards lying behind each other would then never add up.
// The grid sticks to the card and only jumps in powers of two, so it stays calm when moving.
// In the shadow image (LEAF_SOLID_FAR) the density itself instead of randomness: with the threshold 0.5 the distant
// leaves become a closed surface. A random grid would flicker there as soon as the sun moves and the card slides over
// the pixels of the shadow map.
float scatter(float density, vec2 uv, float pixelUv) {
#ifdef LEAF_SOLID_FAR
    return density;
#endif
    float cell = exp2(ceil(log2(pixelUv * 1.5)));
    return step(hash12(uv / cell + 512.0), density);
}

#ifdef LEAF_BAKE
// ---- The patterns from close by (only when baking the atlas) ----
// Broadleaf leaves: grid of cells with one randomly rotated leaf each, three layers offset against each other.
// cells = cells over the card, aspect = width/length of the leaf
Leaf broadLeaves(vec2 uv, float cells, float aspect, float pixelUv) {
    Leaf best = Leaf(0.0, 1.0, vec2(0.0));
    float pixel = pixelUv * cells * 0.5; // pixel size in cells
    for (int layer = 0; layer < 3; ++layer) {
        vec2 offset = layer == 1 ? vec2(0.5) : layer == 2 ? vec2(0.25, 0.75) : vec2(0.0);
        vec2 q = uv * (cells * 0.5) + offset + 64.0;
        vec2 id = floor(q);
        vec4 r = hash4(ivec2(id), uint(layer) + 1u);
        vec4 r2 = hash4(ivec2(id), uint(layer) + 11u);
        vec2 center = (id + 0.5 - 64.0 - offset) / (cells * 0.5);
        // fewer leaves towards the card edge: the card has no visible outline
        if (r.w > smoothstep(1.05, 0.45, length(center)) * 0.95) continue;

        vec2 d = fract(q) - 0.5 - (r.xy - 0.5) * 0.16;
        float ang = r.z * 6.2831853;
        float ca = cos(ang), sa = sin(ang);
        d = vec2(ca * d.x + sa * d.y, -sa * d.x + ca * d.y);
        float halfLen = mix(0.32, 0.42, r2.x);
        float t = clamp(d.x / halfLen, -1.0, 1.0);
        float w = halfLen * aspect * sqrt(max(1.0 - t * t, 0.0)) * (1.0 - 0.3 * t); // tapering
        float dist = min(w - abs(d.y), halfLen - abs(d.x));
        float cov = edgeCoverage(dist, pixel);
        if (cov > best.coverage) {
            float rib = 1.0 - 0.12 * (1.0 - smoothstep(0.0, 0.035, abs(d.y))); // midrib
            best = Leaf(cov, mix(0.72, 1.18, r2.y) * rib, r2.zw - 0.5);
        }
    }
    return best;
}

// Flat twig: x runs from the branch (-1) to the tip (1), needles slanting forwards (herringbone pattern)
// outline = outline of the whole twig (for the far pattern, leafFar)
Leaf flatTwig(vec2 uv, float pixelUv, out float outline) {
    float along = uv.x * 0.5 + 0.5;
    float halfWidth = 0.95 * smoothstep(0.0, 0.25, along) * (1.0 - 0.55 * smoothstep(0.55, 1.0, along));
    halfWidth *= 0.8 + 0.25 * valueNoise(vec2(along * 14.0, uv.y > 0.0 ? 3.0 : 9.0));
    outline = edgeCoverage(halfWidth - abs(uv.y), pixelUv);

    const float rows = 22.0, slant = 6.0;
    float s = along * rows - abs(uv.y) * slant;
    float stripe = abs(fract(s) - 0.5);
    float gradient = length(vec2(rows * 0.5, slant));
    float needle = edgeCoverage((0.36 - stripe) / gradient, pixelUv);
    float twig = edgeCoverage(0.035 - abs(uv.y), pixelUv);
    float shade = mix(0.8, 1.15, hash12(vec2(floor(s), uv.y > 0.0 ? 1.0 : 2.0)));
    return Leaf(outline * max(needle, twig), shade, vec2(0.0));
}

// Tuft: long needles radiate from the center
Leaf needleTuft(vec2 uv, float pixelUv) {
    float r = length(uv);
    float a = atan(uv.y, uv.x) / 6.2831853 + 0.5;
    float cov = edgeCoverage(0.25 - r, pixelUv);
    float shade = 0.85;
    for (int layer = 0; layer < 2; ++layer) {
        float count = layer == 0 ? 40.0 : 31.0;
        float x = a * count + float(layer) * 0.37;
        float id = floor(x);
        vec4 h = hash4(ivec2(int(mod(id, count)), layer), 21u);
        float len = mix(0.55, 1.0, h.x);
        float across = abs(fract(x) - 0.5) * (6.2831853 / count) * r; // distance to the needle center
        float c = edgeCoverage(0.03 - across, pixelUv) * edgeCoverage(len - r, pixelUv);
        if (c > cov) {
            cov = c;
            shade = mix(0.8, 1.2, h.y);
        }
    }
    return Leaf(cov, shade, vec2(0.0));
}

// Frond: x runs from the stem (-1) to the tip (1): a bare stalk, then leaflets that slant forwards on both sides of the
// rib, the longest in the first half, each a little different and slender towards its end
float frondReach(float root) { // length of the leaflet that grows at this place of the rib (0..1)
    return smoothstep(0.07, 0.3, root) * mix(1.0, 0.1, smoothstep(0.35, 1.0, root));
}
Leaf frond(vec2 uv, float pixelUv, out float outline) {
    float along = uv.x * 0.5 + 0.5, side = abs(uv.y);
    float s = along * kFrondRows - side * kFrondSlant;
    float id = floor(s);
    vec4 r = hash4(ivec2(int(id) + 64, uv.y > 0.0 ? 1 : 2), 31u);
    outline = edgeCoverage(frondReach(max(s / kFrondRows, 0.0)) * 0.95 - side, pixelUv);

    float reach = frondReach(max((id + 0.5) / kFrondRows, 0.0)) * mix(0.8, 1.0, r.x);
    float q = side / max(reach, 0.02);
    float halfWidth = 0.42 * (1.0 - 0.8 * q * q); // in rows
    float across = abs(fract(s) - 0.5 + (r.y - 0.5) * 0.16);
    float gradient = length(vec2(kFrondRows * 0.5, kFrondSlant));
    float leaflet = edgeCoverage(min((halfWidth - across) / gradient, reach - side), pixelUv);
    float rib = edgeCoverage(mix(0.075, 0.02, along) - side, pixelUv);
    float shade = mix(0.74, 1.14, r.z) * (1.0 - 0.15 * smoothstep(0.1, 0.0, across)); // a fold along every leaflet
    return Leaf(max(leaflet, rib), rib > leaflet ? 1.2 : shade, vec2(0.0));
}

// Pattern of a leaf kind from close by, with edges of width pixelUv
Leaf leafNear(int kind, vec2 uv, float pixelUv, out float outline) {
    outline = 0.0;
    if (kind == kFronds) return frond(uv, pixelUv, outline);
    if (kind == kTwigs) return flatTwig(uv, pixelUv, outline);
    if (kind == kTufts) return needleTuft(uv, pixelUv);
    if (kind == kSmall) return broadLeaves(uv, 9.0, 0.6, pixelUv);
    return broadLeaves(uv, 7.0, 0.55, pixelUv);
}
#else
// ---- In the game: the baked pattern from the atlas ----
// One layer per leaf kind: r = coverage as a ramp around the edge (0.5 = edge), g = brightness / 2, ba = tilt of the
// leaf + 0.5 – for twigs and fronds b holds the outline of the whole instead (tilt 0 there)
layout(set = 0, binding = 4) uniform sampler2DArray uLeafAtlas;

Leaf leafNear(int kind, vec2 uv, float pixelUv, out float outline) {
    // Mipmap by the pixel size (without derivatives: so it also works for the shadow ray and in the vertex shader)
    vec4 t = textureLod(uLeafAtlas, vec3(uv * 0.5 + 0.5, float(kind)), log2(max(pixelUv / kLeafTexelUv, 1.0)));
    // Ramp -> edge one pixel wide. If a pixel is wider than the ramp, the coverage (averaged by the mipmaps) stays as
    // it is
    float coverage = clamp((t.r - 0.5) * max(kLeafRampUv / pixelUv, 1.0) + 0.5, 0.0, 1.0);
    outline = t.b;
    return Leaf(coverage, t.g * 2.0, isFeather(kind) ? vec2(0.0) : t.ba - 0.5);
}
#endif

// From afar leaves and needles are smaller than a pixel: then medium density instead of flicker (scatter).
// outline: outline of the twig (leafNear)
Leaf leafFar(Leaf leaf, int kind, vec2 uv, float pixelUv, float outline) {
    float far, density;
    if (kind == kTwigs) {
        far = smoothstep(0.25, 0.6, length(vec2(11.0, 6.0)) * pixelUv); // needle rows per pixel (flatTwig)
        density = outline * 0.85;
    } else if (kind == kFronds) {
        far = smoothstep(0.25, 0.6, length(vec2(kFrondRows * 0.5, kFrondSlant)) * pixelUv); // leaflets per pixel
        density = outline * 0.8;
    } else if (kind == kTufts) {
        far = smoothstep(0.03, 0.08, pixelUv);
        density = 0.8 * smoothstep(1.0, 0.3, length(uv));
    } else {
        far = smoothstep(0.3, 0.7, pixelUv * (kind == kSmall ? 4.5 : 3.5)); // pixel size in cells (broadLeaves)
        density = 0.8 * smoothstep(1.05, 0.5, length(uv));
    }
    leaf.coverage = mix(leaf.coverage, scatter(density, uv, pixelUv), far);
    leaf.shade = mix(leaf.shade, 0.95, far);
    return leaf;
}

// Pattern for a leaf kind; pixelUv = size of a pixel in card coordinates
Leaf leafPattern(int kind, vec2 uv, float pixelUv) {
    float outline;
    Leaf leaf = leafNear(kind, uv, pixelUv, outline);
    return leafFar(leaf, kind, uv, pixelUv, outline);
}

#endif
