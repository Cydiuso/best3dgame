#version 450

// The picture of a map in 2D (FlatRenderer.cpp, FlatLayer): pixel pictures as sharp squares, plain rectangles and the
// haze of the depth, lit per picture pixel by the light of the hour, the lamps of the map and what holds light back
// (the shadows and the way of the lamp light come from the light image: flatlight.frag)
layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

// Sprite atlas: the images of the project (RGBA, sRGB-encoded) and their normal maps
layout(set = 0, binding = 0) uniform sampler2D sprites;
// The light image of the layer (flatlight.frag: what was looked for along rays, per picture pixel of the view)
layout(set = 0, binding = 2) uniform sampler2D lightMap;
// The ground of pixels of the layer (FlatLayer::ground: a texel per picture pixel, sRGB-encoded; alpha 0 = air)
layout(set = 0, binding = 3) uniform sampler2D ground;
// The waves of the sea (SeaWaves.h): three tiles, each RGBA = height (m), slopes along x and z, squeeze of the crests
layout(set = 0, binding = 4) uniform sampler2DArray seaWaves;

#define FLAT_LAYER_BINDING 1
#include "flat.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;
layout(location = 2) in vec2 vLocal;
layout(location = 3) flat in vec4 vFx;
layout(location = 4) flat in vec2 vKind; // FlatLayer::Kind, FlatLayer::Flag added up
layout(location = 5) flat in float vAngle;

layout(location = 0) out vec4 outColor;

const int kRect = 0, kPicture = 1, kHazeBehind = 2, kHazeFront = 3, kGround = 4, kWater = 5, kClouds = 6, kFragment = 7,
          kFire = 8; // FlatLayer::Kind
const int kLit = 1, kMirrored = 2, kNormals = 4, kShaded = 8, kHideWall = 16, kBlendTiles = 32;               // FlatLayer::Flag

// --- The haze of the depth of a map in 2D (FlatLayer::haze) ---
// Units: m on the plane of the map; a picture has 8 pixels per m (FlatView::kPixelsPerMeter). The haze begins
// layer.depth.x above y = 0 (inside a pit, below its rim) and is as thick and dark as it gets layer.depth.y (the
// scene's FlatAir: by default 2.5 and -7 m). Nowhere a hard edge: behind the level it turns the backdrop seen through
// a pit smoothly into the colour of the void (layer.voidColor, FlatView::level's rect below y = 0) by y = 0, and in
// front everything darkens smoothly with depth

// Adjacent cells must evaluate a shared corner identically. Reassociating
// (i + 1) * k as i * k + k can wrap the final fract from ~1 to 0 at (18, 35).
float hash12(ivec2 cell) {
    precise vec3 q = fract(vec3(cell.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    precise float value = (q.x + q.y) * q.z;
    return fract(value);
}

float valueNoise(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + ivec2(1, 0)), f.x),
               mix(hash12(i + ivec2(0, 1)), hash12(i + ivec2(1, 1)), f.x), f.y);
}

// Gradient noise, about 0..1: without the square lattice that shows in valueNoise where it is stretched over water
float softNoise(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = fract(p), w = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec4 turn = 6.28319 * vec4(hash12(i), hash12(i + ivec2(1, 0)), hash12(i + ivec2(0, 1)), hash12(i + ivec2(1, 1)));
    vec4 along = cos(turn) * vec4(f.x, f.x - 1.0, f.x, f.x - 1.0) + sin(turn) * vec4(f.y, f.y, f.y - 1.0, f.y - 1.0);
    return 0.5 + 0.75 * mix(mix(along.x, along.y, w.x), mix(along.z, along.w, w.x), w.y);
}

// Ordered dither 4 x 4 (0..1): the steps of the haze break up into a pattern of picture pixels, as in the pixel art
float bayer4(vec2 pixel) {
    ivec2 p = ivec2(mod(pixel, 4.0));
    const float m[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (m[p.y * 4 + p.x] + 0.5) / 16.0;
}

// --- The light ---

// In linear light per picture pixel (8 per m): the light of the sky (ambient and sun, by the time of day) that fades
// out with the depth below the ground, and the lamps (torches) with their fall-off; n: the normal of the surface (x
// right, y up, z towards the viewer). Returned in steps, dithered - light in pixel art falls in bands
// shadows: whether it takes shadows; shaded: also those of what stands behind the play plane
vec3 lightAt(vec3 n, bool shadows, bool shaded) {
    float ppm = layer.origin.z, pp = ppm / kPicturePixels; // screen pixels per m and per picture pixel
    vec2 origin = layer.origin.xy;
    vec2 cell = floor((gl_FragCoord.xy - origin) / pp);
    float open = skyOpen((origin.y - (origin.y + (cell.y + 0.5) * pp)) / ppm);
    // Its picture pixel in the light image: lamps (left field) and the way their light comes (right field)
    ivec2 at = clamp(ivec2(cell) - layer.lightMap.xy, ivec2(0), layer.lightMap.zw - 1);
    vec4 lamps = texelFetch(lightMap, at, 0), way = texelFetch(lightMap, at + ivec2(layer.lightMap.z, 0), 0);
    // (the right field: xy the way of the lamp light - its z follows -, z how much of the sky reaches here)
    vec3 toLamps = vec3(way.xy, sqrt(max(1.0 - dot(way.xy, way.xy), 0.0)));
    open *= way.z;
    // The sun: where it hardly shines - the weak moon, deep below the ground - its shadows fade out smoothly (no edge
    // where they end). A shadow keeps a little of it (light comes round from the sides as well)
    vec3 sunLight = layer.sun.rgb * max(dot(n, layer.sunDirection.xyz), 0.0);
    float shadowing = smoothstep(0.08, 0.3, dot(sunLight, vec3(1.0)) * open);
    if (shadows) sunLight *= mix(1.0, mix(0.1, 1.0, shaded ? way.a : lamps.a), shadowing);
    vec3 light = (layer.ambient.rgb + sunLight) * open + lamps.rgb * max(dot(n, toLamps), 0.0);
    // (the steps are even for the eye - on the square root -, so the dark is not coarser than the bright)
    const float kSteps = 20.0;
    vec3 eye = floor(sqrt(max(light, vec3(0.0))) * kSteps + bayer4(cell)) / kSteps;
    return eye * eye;
}

// The colour (sRGB) and coverage of the haze at this pixel; front 0: the mist behind the level, 1: in front of it
vec4 haze(float front, bool lit) {
    vec2 plane = vec2(vFx.x + vLocal.x / vFx.z, vFx.y - vLocal.y / vFx.z);
    vec2 pixel = floor(plane * kPicturePixels); // whole picture pixels: the haze is pixel art like the rest
    vec2 p = (pixel + 0.5) / kPicturePixels;
    float t = floor(vFx.w * 10.0) / 10.0;       // it moves in steps (10 per s), not smoothly
    float hazeTop = layer.depth.x, hazeBottom = layer.depth.y;
    float deep = clamp((hazeTop - p.y) / (hazeTop - hazeBottom), 0.0, 1.0); // 0 where it begins, 1 at the bottom
    if (deep <= 0.0) return vec4(0.0);
    // Banks of mist: wide and flat, drifting sideways and slowly rising; three octaves
    vec2 q = vec2(p.x * 0.22 + t * 0.12, p.y * 0.55 - t * 0.05);
    float n = valueNoise(q) * 0.55 + valueNoise(q * 2.1 + vec2(t * 0.1, 3.7)) * 0.3 + valueNoise(q * 4.3) * 0.15;
    float banks = smoothstep(0.25, 0.75, n);
    float thick = deep * (2.0 - deep);           // it thickens fast below the rim, slowly near the bottom
    float mist = clamp(thick * (0.35 + 0.9 * banks) * layer.depth.z, 0.0, 1.0);
    // blue-grey, violet-dark below (times the tint of the scene)
    vec3 mistColor = mix(vec3(0.42, 0.48, 0.62), vec3(0.16, 0.15, 0.27), deep) * layer.hazeTint.rgb;
    vec3 voidColor = layer.voidColor.rgb;
    float a;
    vec3 color;
    if (front < 0.5) { // behind the level: mist over the backdrop fading into the void, opaque at y = 0
        float down = clamp((hazeTop - p.y) / hazeTop, 0.0, 1.0);
        float fill = down * down * (3.0 - 2.0 * down);
        float veil = mist * 0.7;
        a = veil + fill * (1.0 - veil);
        color = a > 0.0 ? (mistColor * veil + voidColor * fill * (1.0 - veil)) / a : voidColor;
    } else if (lit) { // in front, lit: a thinner mist only (the light fades out with the depth itself)
        a = mist * 0.5 * (1.0 - 0.4 * deep);
        color = mistColor;
    } else {           // in front, not lit: the darkness of the depth with a thinner mist over it
        // (blending is in linear light, where a share of black looks brighter than it is: 1 - (1 - d)^2.2)
        float dark = 1.0 - pow(1.0 - 0.97 * thick, 2.2);
        float veil = mist * 0.45 * (1.0 - 0.6 * deep);
        a = veil + dark * (1.0 - veil);
        color = a > 0.0 ? (mistColor * veil + vec3(0.02, 0.02, 0.04) * dark * (1.0 - veil)) / a : mistColor;
    }
    // In steps, dithered between (enough of them that no step shows as an edge or a band of dots)
    const float kSteps = 24.0;
    a = clamp(floor(a * kSteps + bayer4(pixel)) / kSteps, 0.0, 1.0);
    return vec4(color, a);
}

// A colour (sRGB) as the target wants it: lit by the light of the layer (in linear light), or as it is; n: the normal
// of the surface there (flat: 0, 0, 1)
// shadows: whether it takes shadows (not the haze: it is air); behind: also those of what stands behind the play plane
vec3 shaded(vec3 srgb, vec3 n, bool lit, bool shadows, bool behind) {
    if (!lit) return pc.srgbTarget > 0.5 ? pow(srgb, vec3(2.2)) : srgb;
    vec3 linear = pow(srgb, vec3(2.2)) * lightAt(n, shadows, behind);
    return pc.srgbTarget > 0.5 ? linear : pow(linear, vec3(1.0 / 2.2)); // (an sRGB target converts when writing)
}

// Two wind-driven decks. Rotate successive noise fields so the banks
// change shape over time without following the axes of the sampling grid.
float cloudMass(vec2 p, float t, int octaves) {
    const mat2 turn = mat2(1.72, 1.16, -1.16, 1.72);
    vec2 shift = t * vec2(0.018, 0.012);
    float mass = 0.52 * valueNoise(p);
    p = turn * p;
    mass += 0.27 * valueNoise(p + shift);
    if (octaves == 2) return mass / 0.79;
    p = turn * p;
    mass += 0.14 * valueNoise(p - shift.yx * 1.5);
    if (octaves == 3) return mass / 0.93;
    return mass + 0.07 * valueNoise(turn * p + shift * 2.3);
}

vec4 clouds() {
    float t = vFx.z, day = layer.sky.z;
    float y = vUv.y / vFx.y;
    float cover = layer.sky.w;
    vec2 p = vec2(vUv.x - vFx.x, vUv.y);
    float distant = cloudMass((p + vec2(vFx.x * 0.52, 89)) / vec2(260, 54), t * 0.73, 3);
    vec2 scale = vec2(310, 127);
    vec2 bank = p / scale + vec2(18.5, 6.7);
    float mass = cloudMass(bank, t, 4);
    float haze = smoothstep(0.45, 0.69, distant + (cover - 0.5) * 0.55) * 0.42;
    float dense = smoothstep(0.485, 0.63, mass + (cover - 0.5) * 0.62);
    float alpha = (dense * 0.81 + haze * (1.0 - dense)) * (1.0 - smoothstep(0.31, 0.68, y));
    if (alpha <= 0.0 || cover <= 0.0) discard;
    vec2 toLight = layer.sky.xy - vUv;
    float evening = 1.0 - abs(2.0 * day - 1.0);
    // The thin up-light edge picks up the colour of the passing disc.
    // Evaluate the neighbouring density in sky units. Screen derivatives
    // can be undefined on clipped triangles and vary with resolution.
    vec2 key = toLight * inversesqrt(2500.0 + dot(toLight, toLight));
    float slope = cloudMass(bank + 11.0 * key / scale, t, 2) - mass;
    float rim = clamp(0.61 + (0.54 - mass) * 2.2 - 2.5 * slope * (1.0 - evening), 0.0, 1.0);
    vec3 shade = mix(vec3(0.13, 0.14, 0.27), vec3(0.51, 0.69, 0.83), day);
    vec3 lit = mix(vec3(0.48, 0.39, 0.59), vec3(1.0, 0.98, 0.90), day);
    vec3 tint = mix(vec3(1.0), layer.hazeTint.rgb, day);
    shade = mix(shade, vec3(0.72) * tint, 1.0 - min(tint.b, tint.g));
    lit = mix(lit * mix(tint, vec3(1), 0.32), vec3(1.0, 0.68, 0.36), evening);
    shade = mix(shade, vec3(0.36, 0.23, 0.40), evening);
    float glow = exp(-dot(toLight, toLight) / 40500.0) * (1.0 - evening);
    return vec4(mix(shade, lit, clamp(rim + glow * 0.55, 0.0, 1.0)), alpha * smoothstep(0.0, 0.25, cover));
}

// --- The sea ---
// A plane of water in true perspective from the horizon to the lower edge of the picture, with waves computed as on a real
// sea (SeaWaves.cpp). The island stands in it at the waterline. What is far away shows no single waves any more: the slopes
// a pixel averages away make the surface rough there instead, so it stays calm and glitters as a whole.
const float kSeaTile[3] = float[3](89.0, 23.0, 5.3); // m, SeaWaves::kMeters
const vec2  kSeaTurn[3] = vec2[3](vec2(1.0, 0.0), vec2(0.940, 0.342), vec2(0.921, -0.390)); // cos, sin: hides that they repeat
const float kSeaFocal = 420.0; // units: how wide the view over the water is
const float kSeaSoft = 2.6;    // pixels: waves of less are not drawn but make the surface rough
const float kSeaCrest = 0.62;  // m, the highest crests

vec3 linearOf(vec3 c) { return pow(max(c, vec3(0)), vec3(2.2)); }

float seaHeight(vec2 p, float perMetre) { // perMetre: the width (m) that is seen as one
    float h = 0.0;
    for (int i = 0; i < 2; ++i) {
        vec2 turn = kSeaTurn[i], q = vec2(turn.x * p.x - turn.y * p.y, turn.y * p.x + turn.x * p.y) / kSeaTile[i];
        h += textureLod(seaWaves, vec3(q, i), max(log2(perMetre * 128.0 / kSeaTile[i]), 0.0)).x;
    }
    return h;
}

// The surface at p (m; x along the shore, y away from the viewer). across, along: the size of a pixel there (m).
// Returns height, slopes along x and away from the viewer, how much the crest is squeezed; rough: variance of the slopes
// too fine to be seen
vec4 seaSurface(vec2 p, float across, float along, out float rough) {
    vec4 sum = vec4(0);
    rough = 0.0;
    for (int i = 0; i < 3; ++i) {
        float c = kSeaTurn[i].x, s = kSeaTurn[i].y, tile = kSeaTile[i];
        vec4 w = textureGrad(seaWaves, vec3(vec2(c * p.x - s * p.y, s * p.x + c * p.y) / tile, i),
                             vec2(c, s) * across / tile, vec2(-s, c) * along / tile);
        sum += vec4(w.x, c * w.y + s * w.z, c * w.z - s * w.y, w.w);
        float level = clamp(log2(max(max(across, along) * 128.0 / tile, 1e-4)), 0.0, 7.0);
        int low = int(level), high = min(low + 1, 7), base = 8 * i;
        rough += mix(layer.seaLost[(base + low) >> 2][(base + low) & 3], layer.seaLost[(base + high) >> 2][(base + high) & 3],
                     level - float(low));
    }
    return sum;
}

// How bright a light shines back from the surface: the share of its facets that stand just right for it.
// slope: of the surface, rough: variance of the finer facets, both directions together
float glitter(vec3 toEye, vec3 toLight, vec2 slope, float rough) {
    vec3 between = normalize(toEye + toLight);
    if (between.y <= 0.02) return 0.0;
    rough *= 0.5; // (of one direction)
    vec2 off = -between.xz / between.y - slope;
    float facing = 0.02 + 0.98 * pow(1.0 - max(dot(between, toEye), 0.0), 5.0);
    return facing * exp(-0.5 * dot(off, off) / rough) / (6.28319 * rough * 4.0 * pow(between.y, 4.0));
}

// Light that quiet water throws on the rock near it, 0..1: soft patches that swell and fade where they are (a net of
// bright lines, as caustics really are, looks like cobwebs on a painted rock). p in metres
float dapples(vec2 p, float t) {
    float a = softNoise(p * vec2(0.27, 0.80) + vec2(t * 0.06, -t * 0.10));
    float b = softNoise(p * vec2(0.36, 0.62) + vec2(31.0 - t * 0.07, t * 0.08));
    return smoothstep(0.08, 0.58, a * b);
}

// A screen can use a finer repeating fill than its destructible mask. Alpha in the fill
// is height, independent of coverage. Clamp filtered samples to the tile inside the atlas.
vec4 fillAt(vec2 p, vec2 size, float row) {
    vec2 at = vec2(layer.fillRect.xy) + clamp(mod(p, size), vec2(0.5), size - 0.5);
    at.y += row;
    return textureLod(sprites, at / vec2(textureSize(sprites, 0)), 0.0);
}

// Combine the albedo and height of three taps together. Use the same
// blend for all taps so the boundary never becomes a synthetic ridge.
void materialSamples(vec2 uv, vec2 tile, float row, float radius, out vec4 l, out vec4 r, out vec4 u) {
    l = fillAt(uv + vec2(-0.866, 0.5) * radius, tile, row);
    r = fillAt(uv + vec2(0.866, 0.5) * radius, tile, row);
    u = fillAt(uv - vec2(0.0, radius), tile, row);
}

// Water and dry land share the same world-anchored painting.
void rockMaterial(vec2 p, float radius, bool blendTiles, out vec3 base, out vec3 n) {
    vec2 uv = (p + layer.fillParams.xy) * layer.fillParams.z;
    vec2 tile = vec2(layer.fillRect.zw);
    vec4 l, r, u;
    if (blendTiles) {
        // Patch sizes, offsets and colour are fixed in the world. Sample
        // an independent section of the second painting in each region.
        tile.y *= 0.5;
        vec2 region = uv / vec2(740.0, 527.0);
        float wash = valueNoise(region + 33.5);
        float patchMix = 0.66 * valueNoise(region) + 0.24 * valueNoise(region * 2.43 + 0.7)
                       + 0.10 * valueNoise(region * 9.8);
        vec2 bend = vec2(wash, valueNoise(region.yx + 71.2)) - 0.5;
        materialSamples(uv + bend * 129.0, tile, 0.0, radius, l, r, u);
        // Skip the second painting where even its tallest relief cannot reach the blend.
        float threshold = patchMix - 0.23 * (l.a + r.a + u.a) / 3.0;
        if (threshold + 0.23 > 0.50) {
            vec4 l2, r2, u2;
            materialSamples(uv * vec2(0.79, 0.88) - bend * 131.0 + tile * 0.41, tile, tile.y, radius, l2, r2, u2);
            float weight = smoothstep(0.50, 0.60, threshold + 0.23 * (l2.a + r2.a + u2.a) / 3.0);
            l = mix(l, l2, weight);
            r = mix(r, r2, weight);
            u = mix(u, u2, weight);
        }
        vec3 stain = mix(vec3(0.79, 0.84, 0.91), vec3(1.13, 1.08, 1.02), wash);
        l.rgb *= stain;
        r.rgb *= stain;
        u.rgb *= stain;
    } else {
        if (layer.sky.z >= 0.0) {
            vec2 bend = vec2(valueNoise(uv * 0.0014), valueNoise(uv * 0.0012 + 47.0));
            uv += (bend - 0.5) * vec2(245, 163);
        }
        uv += vec2(48, 34) * sin(uv.yx * vec2(0.0043, 0.0031));
        materialSamples(uv, tile, 0.0, radius, l, r, u);
    }
    base = (l.rgb + r.rgb + u.rgb) / 3.0;
    vec2 slope = vec2((l.a - r.a) * 0.57735, (l.a + r.a - 2.0 * u.a) / 3.0);
    n = normalize(vec3(slope * (4.0 * layer.fillParams.w / radius), 1.0));
}

// Filter the ground mask in screen space. Outside the image is open sea.
vec4 bankAt(vec2 uv) {
    if (any(lessThan(uv, vec2(0))) || any(greaterThanEqual(uv, vec2(1)))) return vec4(0);
    return textureLod(ground, uv, 0.0);
}

float landAt(vec2 uv) {
    return smoothstep(0.40, 0.62, bankAt(uv).a);
}

float shoreMask(vec2 uv, float radius) {
    if (uv.y < 0.0 || uv.y >= 1.0 || uv.x < -radius || uv.x >= 1.0 + radius) return 0.0;
    const int taps = 8;
    float total = 0.0;
    for (int i = -taps; i <= taps; ++i) {
        vec2 offset = vec2(float(i) * radius / float(taps), 0);
        total += float(taps + 1 - abs(i)) * landAt(uv + offset);
    }
    return total / float((taps + 1) * (taps + 1));
}

// How much of the area around uv is land, 0..1. radius: in shares of the image
float landAround(vec2 uv, vec2 radius) {
    const int taps = 9;
    float land = 0.0;
    for (int i = 0; i < taps; ++i) {
        float a = 2.39996 * float(i), r = sqrt((float(i) + 0.5) / float(taps));
        land += landAt(uv + vec2(cos(a), sin(a)) * r * radius);
    }
    return land / float(taps);
}

// The colours of the rock without its drawing: read at the corners of wide cells only and blended in between, as if
// washed over with a wide brush. (Averaging the painting around every pixel instead leaves a fine weave of its grain.)
// cell: its size in shares of the image
vec3 rockWash(vec2 uv, vec2 cell) {
    vec2 p = uv / cell, i = floor(p), f = smoothstep(0.0, 1.0, p - i);
    vec4 sum = vec4(vColor.rgb * 0.4, 1.0) * 0.02;
    for (int k = 0; k < 4; ++k) {
        vec2 corner = vec2(k & 1, k >> 1), share = (i + corner) * cell, at = share * vec2(textureSize(ground, 0));
        vec4 paint = bankAt(share);
        float land = smoothstep(0.40, 0.62, paint.a), fill = clamp((paint.a * 255.0 - 160.0) / 95.0, 0.0, 1.0);
        if (layer.fillParams.z > 0.0 && fill > 0.0) {
            vec2 tile = vec2(layer.fillRect.zw);
            if (layer.waves.z > 0.5) tile.y *= 0.5;
            paint.rgb = mix(paint.rgb, fillAt((at + layer.fillParams.xy) * layer.fillParams.z, tile, 0.0).rgb, fill);
        }
        vec2 weight = mix(1.0 - f, f, corner);
        sum += vec4(paint.rgb, 1.0) * (land * weight.x * weight.y);
    }
    return sum.rgb / sum.a;
}

// What the water mirrors: the sky by its height (0 horizon .. 1 overhead) and the hour (sRGB)
vec3 mirroredSky(float up, vec3 haze, float day, float sunset) {
    vec3 zenith = mix(vec3(0.13, 0.13, 0.36), mix(vec3(0.36, 0.63, 0.86), layer.hazeTint.rgb * vec3(0.88, 0.80, 0.78), 0.28), day);
    zenith = mix(zenith, vec3(0.45, 0.30, 0.52), sunset * 0.8);
    return mix(haze, zenith, smoothstep(0.0, 1.0, up));
}

// The sea: far water from the horizon down to the waterline, and (near pass) in front of the island. Both passes show the
// same surface, only their edge differs. glow: light (linear) it adds on top of the picture - the shimmer above the
// waterline (near pass)
const float kMistHeight = 0.95; // of the water between horizon and waterline (ScreenGraph.cpp makes the quad as high)
vec4 ocean(out vec3 glow) {
    glow = vec3(0);
    float t = vFx.z, ppm = vFx.y, height = layer.sky.w;
    float drift = 0.3 * layer.waves.x;
    float strength = mix(0.75, 2.2, abs(layer.waves.y)); // (of the waves: low in a calm, three times as high in a strong wind)
    bool front = vFx.w > 0.5;
    float pixelsPerUnit = 1.0 / fwidth(vUv.x);
    // The eye stands `eye` m above the water, the island `shoreAway` m before it
    float eye = height / ppm, shoreAway = kSeaFocal / ppm, middle = vFx.x - drift;
    float x = middle + vUv.x / ppm;
    float lift = strength * seaHeight(vec2(x, shoreAway), 1.5 / (ppm * pixelsPerUnit)); // of the waterline
    float shore = vUv.y - height + lift * ppm;
    // Let the far pass underlap the whole antialiased edge. The near
    // pass then blends once over the island or the matching distant wave.
    float feather = clamp(0.8 * fwidth(vUv.y), 0.40, 1.95);
    vec2 size = max(layer.shoreRect.zw, vec2(1));
    vec2 unit = pixelsPerUnit / size;
    vec2 uv = (gl_FragCoord.xy - layer.shoreRect.xy) / size;
    float mean = uv.y - (vUv.y - height) * unit.y; // where the waterline crosses the ground
    bool coast = front && layer.shoreRect.z > 0.0 && mean > 0.0 && mean < 1.0;
    float day = layer.sky.z;
    float sunset = 1.0 - abs(2.0 * day - 1.0);
    // (a tinted haze is the colour of the sky itself: the golden air of a jungle)
    float tinted = 1.0 - min(layer.hazeTint.g, layer.hazeTint.b);
    vec3 haze = mix(vec3(0.70, 0.90, 0.95), vec3(0.98, 0.91, 0.84), min(1.0, 2.0 * tinted)) * layer.hazeTint.rgb;
    haze = mix(vec3(0.58, 0.42, 0.63), haze, day);
    haze = mix(haze, vec3(0.97, 0.57, 0.37), sunset);
    vec3 shine = mix(vec3(0.56, 0.75, 1.0), vec3(1.0, 0.93, 0.64), day);
    shine = mix(shine, vec3(1.0, 0.53, 0.19), sunset);
    float foam = 0.0;
    float start = -feather;
    if (coast && shore > -8.0 && shore < 9.0) {
        vec2 contact = uv - vec2(0, shore * unit.y);
        float land = shoreMask(contact, clamp(1.25 * ppm, 8.0, 19.0) * unit.x);
        foam = smoothstep(0.35, 0.95, land);
        // Wash up over the two corners, keeping the central crest crisp.
        float edge = 4.0 * land * (1.0 - land);
        start -= edge * min(0.30 * ppm, 4.0);
    }
    // Mist lies over the horizon, thickest right on it: sky and water both fade into it and no line is left
    float mist = front ? 0.0 : layer.hazeTint.w;
    if (mist > 0.0 && vUv.y < 0.0) {
        float up = -vUv.y / (kMistHeight * mist * height);
        vec2 bank = vec2(x * 0.05 + t * 0.02, up * 1.3);
        up *= 1.0 + 0.7 * softNoise(bank) + 0.35 * softNoise(bank * 2.7 + 9.0); // (its upper side is uneven and drifts)
        float thin = max(1.0 - up, 0.0);
        return vec4(haze, min(mist, 1.0) * thin * thin * (1.0 + 0.6 * up)); // (no upper edge either)
    }
    float coverage = max(smoothstep(0.0, 1.6, vUv.y), min(mist, 1.0));
    if (front) coverage *= smoothstep(start, feather, shore);
    // The water throws light upwards: soft patches on the rock close above it, a breath of haze over the rest
    float above = max(-shore, 0.0) / ppm;
    if (front && layer.waves.w > 0.0 && above < 5.0) {
        float fade = exp(-above * 0.62) * (1.0 - smoothstep(3.0, 5.0, above));
        float land = coast ? landAt(uv) : 0.0;
        float patches = land > 0.0 ? dapples(vec2(x, above), t) : 0.0;
        vec3 thrown = mix(shine, mix(vec3(0.62, 0.80, 1.0), vec3(0.72, 1.0, 0.92), day), 0.45);
        glow = thrown * thrown * (layer.waves.w * (1.0 - coverage) * land * patches * fade * (0.12 + 0.17 * day));
    }
    // (no discard: with one in this branch an AMD driver lost the far water in blocks of 8 pixels)
    if (front ? shore <= start : shore >= feather) return vec4(0);

    // Where the look through this pixel meets the waves: from the nearest crest it could touch on, step by step
    float y = max(vUv.y, 0.7);
    float away = kSeaFocal * eye / y, crest = kSeaCrest * strength;
    float reach = away * crest / eye; // (that much nearer or farther it may meet them)
    if (crest * kSeaFocal / away * pixelsPerUnit > 0.7) {
        const int steps = 12;
        float near = max(away - reach, 0.05 * away), stride = (away + reach - near) / float(steps), before = near, over = 1.0, seen = away / kSeaFocal / pixelsPerUnit;
        for (int i = 0; i <= steps; ++i) {
            float z = near + stride * float(i);
            float gap = eye - y * z / kSeaFocal - strength * seaHeight(vec2(middle + vUv.x * z / kSeaFocal, z), max(seen, 0.35 * stride));
            if (gap <= 0.0 || i == steps) {
                away = i == 0 ? z : mix(before, z, clamp(over / max(over - gap, 1e-4), 0.0, 1.0));
                break;
            }
            before = z;
            over = gap;
        }
    }
    vec2 place = vec2(middle + vUv.x * away / kSeaFocal, away);
    // (seen as wide as two to three pixels: ripples hardly larger than one would weave a pattern of tiny boxes)
    float pixel = kSeaSoft * away / (kSeaFocal * pixelsPerUnit), rough;
    vec4 wave = seaSurface(place, pixel, pixel * kSeaFocal / y, rough) * strength;
    rough = rough * strength * strength + 0.0012;
    vec2 slope = wave.yz;
    // Gusts run over the water with the wind: dull patches of fine ripples
    float blow = abs(layer.waves.y);
    float gust = blow * smoothstep(0.45, 0.80, softNoise(vec2((place.x - layer.waves.x) * 0.075, place.y * 0.045)));
    rough += 0.022 * gust;

    // How much it mirrors: little where one looks into it, nearly all where the look grazes it
    vec3 look = normalize(vec3(vUv.x, -y, kSeaFocal)), up = normalize(vec3(-slope.x, 1.0, -slope.y));
    float facing = max(-dot(look, up), 0.0), spread = sqrt(rough);
    float mirrored = 0.02 + 0.98 * pow(1.0 - facing, 5.0 * exp(-2.69 * spread)) / (1.0 + 22.7 * pow(spread, 1.5));
    vec3 back = reflect(look, up);
    float skyward = sqrt(back.y * back.y + 0.6 * rough);
    vec3 sky = linearOf(mirroredSky(1.5 * skyward, haze, day, sunset));
    // The light stands where the picture shows it, far behind the horizon
    vec3 toLight = normalize(vec3(layer.sky.x, max(-layer.sky.y, 4.0), kSeaFocal));
    float high = smoothstep(0.0, 90.0, -layer.sky.y);
    vec3 beam = linearOf(shine);
    sky += beam * (high * 0.35 * pow(max(dot(back, toLight), 0.0), 9.0));

    // The water itself: dark below, green where light comes through the crests
    vec3 deep = mix(vec3(0.060, 0.095, 0.27), vColor.rgb * vec3(0.55, 0.86, 0.94), day);
    deep = linearOf(mix(deep, vec3(0.17, 0.17, 0.32), sunset * 0.6));
    vec3 through = mix(vec3(0.10, 0.36, 0.62), vec3(0.05, 0.62, 0.56), day);
    through = linearOf(mix(through, vec3(0.30, 0.50, 0.58), 0.7 * sunset));
    float against = pow(max(dot(normalize(look.xz), normalize(toLight.xz)), 0.0), 3.0);
    float thin = smoothstep(-0.10, 0.45, wave.x + 0.8 * max(slope.y, 0.0));
    vec3 body = deep + through * (0.16 + 0.30 * facing * facing + thin * (0.22 + 0.80 * against * high));

    float low = max(vUv.y - height, 0.0); // units below the mean waterline
    if (coast && low < 14.0 * ppm) {
        float metres = max(shore, 0.0) / ppm, wide = max(shoreAway - away, 0.0) * ppm;
        // The foot of the rock shows through the water: red is swallowed first, then green and blue
        vec3 left = exp(-metres * vec3(1.9, 0.85, 0.70));
        vec2 bent = uv + vec2(-slope.x, 0.4 * slope.y) * min(12.0, 5.0 + low) * unit;
        float rock = landAround(bent, (4.0 + 0.3 * low) * unit);
        vec3 wet = linearOf(rockWash(bent, vec2(2.0, 1.4) * ppm * unit)) * mix(vec3(0.30, 0.45, 0.80), vec3(1.0, 1.35, 1.25), day);
        // (light falls through the water in front of it, right up to the bright bottom of the shallows)
        body += through * (0.34 * exp(-0.55 * metres) * (0.6 + 0.8 * thin));
        body = mix(body, wet, rock * left);
        // ... and the island stands on its head in it, broken by the waves
        // (the ripples blur it, only the larger waves bend it: broken into specks it would flicker)
        vec2 shift = clamp(-0.9 * slope * wide, vec2(-60), vec2(60));
        vec2 image = uv + vec2(shift.x, -2.0 * low - 1.0 + min(shift.y, low)) * unit;
        float land = landAround(image, (4.0 + 0.30 * low + wide * spread) * unit);
        vec3 stone = linearOf(rockWash(image, vec2(1.6, 1.2) * ppm * unit)) * mix(vec3(0.24, 0.32, 0.62), vec3(0.85, 0.95, 0.85), day);
        sky = mix(sky, stone, 0.85 * land);
    }
    vec3 water = mix(body, sky, clamp(mirrored, 0.0, 1.0));

    // The sun or the moon on the waves, and in front of the island every fire and flash
    float sparkle = glitter(-look, toLight, slope, rough) * mix(1.0, 1.5, sunset) * high;
    water += beam * (1.6 * (1.0 - exp(-0.55 * sparkle)));
    if (front) {
        for (int i = 0; i < int(layer.origin.w + 0.5); ++i) {
            Lamp lamp = layer.lamps[i];
            vec2 at = vUv + (lamp.place.xy - gl_FragCoord.xy) / pixelsPerUnit; // units
            vec3 to = vec3(at.x / ppm, eye - at.y / ppm, shoreAway) - vec3(vUv.x * away / kSeaFocal, wave.x, away);
            if (to.y <= 0.0) continue;
            float far = length(to) * ppm * pixelsPerUnit / lamp.place.z; // in radii
            water += lamp.color.rgb * (min(lamp.place.w, 2.5) * (1.0 - exp(-0.35 * glitter(-look, to / length(to), slope, rough + 0.004)))
                                       * exp(-0.8 * far));
        }
    }

    // Foam: a few breaking crests, and a torn hem where the water meets the rock
    float torn = valueNoise(place * vec2(2.3, 1.7) + vec2(t * 0.21, -t * 0.13)) * 0.6 + valueNoise(place * 6.1 - t * 0.17) * 0.4;
    float white = smoothstep(0.52, 0.95, wave.w + 0.35 * (torn - 0.5)) * 0.55 * smoothstep(0.35, 0.65, torn);
    // (a strong wind breaks more of them, and they topple the way it blows: foam on that side of the crest)
    float lee = smoothstep(0.02, 0.22, -slope.x * sign(layer.waves.y)) * smoothstep(-0.05, 0.25, wave.x);
    float broken = smoothstep(0.45, 1.0, blow) * lee * smoothstep(0.10, 0.55, wave.w + 0.5 * (torn - 0.5) + 0.25 * gust);
    white = max(white, 0.6 * broken * smoothstep(0.38, 0.62, torn));
    if (foam > 0.0) {
        float lap = 0.5 + 0.5 * sin(t * 0.9 + 1.7 * sin(x * 0.45) + 6.0 * lift);
        float hem = valueNoise(vec2(x * 0.7 + 0.3 * sin(t * 0.3), 3.0 + t * 0.08)); // (long stretches of the rock have none)
        white = max(white, foam * (1.0 - smoothstep(0.3, 1.6 + 6.0 * lap * torn, shore)) * smoothstep(0.42, 0.72, 0.6 * torn + 0.4 * hem + 0.12 * lap) * 0.6);
    }
    water = mix(water, linearOf(mix(mix(vec3(0.42, 0.50, 0.74), vec3(0.95, 0.98, 0.96), day), haze, 0.45)), white);

    // The air before the horizon
    water = mix(linearOf(haze), water, mix(0.25 + 0.75 * smoothstep(0.0, 0.42 * height, y), smoothstep(0.0, 0.75 * max(mist, 1.0) * height, y), min(mist, 1.0)));
    vec3 paint = pow(max(water, vec3(0)), vec3(1.0 / 2.2));
    // (half a step of grain: a gradient this slow would show the steps of 8 bits at night)
    paint += (fract(52.9829 * fract(dot(gl_FragCoord.xy, vec2(0.06711, 0.00584)))) - 0.5) / 255.0;
    return vec4(paint, coverage);
}

float fbm(vec2 p) {
    const mat2 turn = mat2(1.62, 1.18, -1.18, 1.62);
    float sum = 0.5 * valueNoise(p);
    p = turn * p + 3.7;
    sum += 0.27 * valueNoise(p);
    p = turn * p + 1.9;
    sum += 0.15 * valueNoise(p);
    return sum + 0.08 * valueNoise(turn * p);
}

// A fire on the ground, seen from the side: hot gas that rises, breaks up into tongues and cools from yellow to a deep
// red, thin smoke, sparks and a bed of embers. at: x -1..1 across it, y the height above the ground (1 = as high as it
// can get, below 0 inside the ground); ground: how high that lies above the foot of the fire; aspect: half its width as a share of that height; unitPx: pixels of that height;
// hold: 0 where no ground lies below. Colour (sRGB, already multiplied) and how much of the picture it covers
vec4 flames(vec2 at, float ground, float aspect, float seed, float t, float lean, float power, float unitPx, float hold) {
    if (hold <= 0.0 || at.y < -0.14) return vec4(0);
    float y = max(at.y, 0.0);
    float gust = (valueNoise(vec2(seed * 17.3, t * 0.9 - y * 1.5)) - 0.5) * 0.62
               + (valueNoise(vec2(seed * 5.1 + 40.0, t * 2.4 - y * 3.4)) - 0.5) * 0.26;
    float x = at.x - (0.62 * lean + gust) * y * (0.45 + 0.9 * y);
    vec2 q = vec2(x * aspect * 2.7 + seed * 31.0, y * 2.3 - t * 2.05);
    vec2 bend = vec2(valueNoise(q * 1.25 + vec2(5.2, t * 0.6)), valueNoise(q * 1.4 + vec2(17.0, -t * 0.5))) - 0.5;
    float n = fbm(q * vec2(1.35, 0.8) + bend * vec2(1.35, 0.9));
    // Tongues: how high the fire reaches in this column
    float tongue = valueNoise(vec2(x * 3.6 + seed * 9.0, t * 1.5)) * 0.58 + valueNoise(vec2(x * 8.3 - seed * 4.0, t * 2.9)) * 0.42;
    tongue = smoothstep(0.16, 0.84, tongue);
    float side = 1.0 - smoothstep(0.30, 1.0, abs(x) + 0.40 * (n - 0.5));
    side *= hold;
    float reach = power * (0.20 + 0.66 * tongue) * (0.22 + 0.78 * side) + 0.02;
    // On a slope the tips stay level: from the lower side the flames climb past the upper one
    float up = max(y + 0.55 * ground, 0.3 * y) / reach;
    float heat = sqrt(side) * min(1.02 - up, 0.98) + (n - 0.52) * (1.55 + 1.5 * clamp(up, 0.0, 1.2)) * side;
    // It licks a little over the edge of the ground in front of it
    float foot = 0.035 + 0.05 * (valueNoise(vec2(at.x * aspect * 9.0 + seed * 21.0, t * 1.9)) - 0.35);
    heat = clamp(heat, 0.0, 1.15) * smoothstep(-foot, 0.25 * foot, at.y) * (1.0 - smoothstep(0.78, 0.98, y));
    // Black body: deep red over orange to a pale yellow core
    float c = heat * (0.52 + 0.62 * n);
    vec3 rgb = vec3(1.25 * sqrt(c), 1.42 * pow(c, 1.75), 0.95 * pow(c, 4.2));
    float a = smoothstep(0.04, 0.40, heat);
    vec3 glow = min(rgb, vec3(1.12, 1.0, 0.86)) * a;
    float cover = a * (0.74 + 0.26 * smoothstep(0.2, 0.7, heat));
    // Thin smoke above the tips
    float smoke = smoothstep(0.25, 0.7, y / max(power, 0.3)) * (1.0 - smoothstep(0.72, 1.0, y)) * (1.0 - smoothstep(0.25, 0.8, abs(x)));
    if (smoke > 0.0) smoke *= smoothstep(0.42, 0.75, fbm(vec2(x * aspect * 1.7 + seed * 11.0, y * 1.5 - t * 0.75)));
    smoke *= 0.30 * hold * (1.0 - cover);
    vec3 col = glow + vec3(0.15, 0.115, 0.10) * smoke;
    cover += smoke;
    return vec4(col, min(cover, 1.0));
}

// Hash of one number, 0..1
float hash1(float n) { return fract(sin(n * 12.9898) * 43758.547); }

// The gas of a fire from a filmed (simulated) loop: a sheet of columns x rows pictures in the atlas, the bed of the
// fire at 15/16 of their height. Red: how bright it is, green: how hot, blue: how dense the smoke.
// The same arguments as flames(); linear light (already multiplied) and how much of the picture it covers
vec4 filmedFlames(vec2 at, float ground, float seed, float t, float lean, float power, float hold) {
    const float kBed = 0.9375;
    if (hold <= 0.0 || at.y < -0.06) return vec4(0);
    float size = max(power * (1.45 - 0.45 * power), 0.02); // (a dying fire is smaller, not only lower, down to nothing)
    float y = at.y / size;
    // On a slope the bed follows the ground, the tips stay level
    y += 0.6 * ground * smoothstep(0.0, 0.4, y);
    float own = hash1(seed + 0.37), other = hash1(seed * 1.7 + 4.1);
    float x = (at.x - 0.55 * lean * max(at.y, 0.0) * (0.5 + 0.8 * max(at.y, 0.0))) / mix(1.0, size, 0.6);
    if (own > 0.5) x = -x;
    y *= 0.88 + 0.28 * other;
    // (its lowest gas is still dark: the film sinks a little into the ground, which cuts it off)
    vec2 at01 = vec2(0.5 + 0.5 * x, kBed * (1.0 - y) - 0.028);
    if (any(lessThan(at01, vec2(0))) || any(greaterThan(at01, vec2(1)))) return vec4(0);
    vec2 grid = layer.fillParams.xy, cell = vec2(layer.fillRect.zw) / grid;
    float frames = grid.x * grid.y;
    float now = mod(t * layer.fillParams.z * (0.90 + 0.2 * other) + own * 977.0, frames);
    float first = floor(now), second = mod(first + 1.0, frames);
    vec2 inside = clamp(at01 * cell, vec2(0.5), cell - 0.5), texel = 1.0 / vec2(textureSize(sprites, 0));
    vec2 from = vec2(layer.fillRect.xy) + inside;
    vec3 film = mix(textureLod(sprites, (from + cell * vec2(mod(first, grid.x), floor(first / grid.x))) * texel, 0.0).rgb,
                    textureLod(sprites, (from + cell * vec2(mod(second, grid.x), floor(second / grid.x))) * texel, 0.0).rgb,
                    now - first);
    film *= hold * smoothstep(-0.022, 0.0, at.y);
    // Glowing soot: deep orange where it is thin and cool, a pale yellow in the hottest depth
    // (the film is thin at the bed, where gas has only begun to burn: from the side a fire starts at the ground)
    float body = film.r * (1.0 + 1.6 * exp(-max(y, 0.0) * 9.0));
    vec3 light = body * mix(vec3(1.0, 0.19, 0.018), vec3(1.0, 0.56, 0.13), film.g) * mix(3.0, 6.5, film.g);
    light = 1.0 - exp(-light);
    float smoke = film.b * (1.0 - film.r);
    // (a flame lets most of what is behind it through; on a bright sky it would be gone without a little body)
    float cover = clamp(0.90 * smoothstep(0.06, 0.62, body) + 0.85 * smoke, 0.0, 1.0);
    return vec4(light + vec3(0.016, 0.013, 0.012) * smoke, cover);
}

// Sparks over a fire and the glowing bed below it, on top of its gas (sRGB, already multiplied)
vec4 embers(vec2 at, float aspect, float seed, float t, float lean, float power, float unitPx, float hold) {
    if (hold <= 0.0 || at.y < -0.14) return vec4(0);
    vec3 col = vec3(0);
    float cover = 0.0;
    // Sparks ride up in the draught and die on the way
    float px = 1.0 / unitPx;
    for (int i = 0; i < 7; ++i) {
        float k = float(i) + seed * 13.0;
        float rate = 0.42 + 0.4 * fract(k * 0.618);
        float life = t * rate + fract(k * 0.379) * 7.0, born = floor(life);
        life -= born;
        float h1 = fract(sin(born * 12.98 + k * 78.2) * 437.5), h2 = fract(sin(born * 39.3 + k * 11.1) * 291.3);
        vec2 s = vec2((h1 - 0.5) * 0.8 + (0.6 * lean + 0.35 * sin(life * 7.0 + k * 3.0)) * life * (0.3 + 0.5 * h2), life * (0.55 + 0.45 * h2) * (0.4 + 0.6 * power));
        vec2 d = (at - s) * vec2(aspect, 1.0);
        float size = max(0.0085 * (1.0 - 0.5 * life), 0.75 * px);
        float spark = exp(-dot(d, d) / (size * size)) * (1.0 - life) * step(0.1, power) * hold;
        col += vec3(1.6, 0.75, 0.18) * spark;
        cover = max(cover, 0.8 * spark);
    }
    // The bed: embers on the ground and a scorched edge below it
    if (at.y < 0.05) {
        float down = max(-at.y, 0.0);
        float bed = hold * (1.0 - smoothstep(0.35, 0.92, abs(at.x))) * (1.0 - smoothstep(0.02, 0.13, down));
        float crack = valueNoise(vec2(at.x * aspect * 17.0 + seed * 50.0, at.y * 30.0));
        float pulse = 0.65 + 0.35 * sin(t * 2.3 + crack * 9.0);
        float ember = bed * smoothstep(0.42, 0.85, crack) * pulse * smoothstep(-0.10, -0.01, at.y) * (1.0 - smoothstep(0.0, 0.045, at.y));
        float dark = bed * 0.62 * step(at.y, 0.0) * smoothstep(0.005, 0.03, down);
        col = col * (1.0 - dark) + vec3(1.25, 0.34, 0.05) * ember;
        cover = max(cover, max(dark, ember * 0.7));
    }
    return vec4(col, min(cover, 1.0));
}

// (the quad is an upright strip of a fire: ScreenGraph cuts it into kFireStrips, each with the height of the ground and
// whether there is any at its two edges)
// Linear light (already multiplied) and coverage
vec4 fireStrip() {
    const float kStrips = 8.0, kFoot = 0.7, kRange = 0.42; // ScreenGraph.cpp has the same numbers
    vec2 span = max(fwidth(vUv), vec2(1e-6));
    float share = clamp(vLocal.x * span.x * kStrips, 0.0, 1.0);
    float ground = (mix(vColor.r, vColor.g, share) * 2.0 - 1.0) * kRange;
    float high = kFoot / span.y; // pixels
    vec2 at = vec2(vUv.x * 2.0 - 1.0, (kFoot - vUv.y) / kFoot - ground);
    float aspect = 0.5 / span.x / high, hold = mix(vColor.b, vColor.a, share);
    vec4 gas;
    if (layer.fillRect.z > 0) gas = filmedFlames(at, ground, vFx.x, vFx.y, vFx.z, vFx.w, hold);
    else {
        gas = flames(at, ground, aspect, vFx.x, vFx.y, vFx.z, vFx.w, high, hold);
        gas.rgb = shaded(gas.rgb, vec3(0, 0, 1), false, false, false);
    }
    vec4 glow = embers(at, aspect, vFx.x, vFx.y, vFx.z, vFx.w, high, hold) * smoothstep(0.0, 0.35, vFx.w); // (the bed cools)
    return vec4(gas.rgb * (1.0 - 0.5 * glow.a) + shaded(glow.rgb, vec3(0, 0, 1), false, false, false),
                max(gas.a, glow.a));
}

vec4 reliefGround(float span, bool blendTiles) {
    ivec2 size = textureSize(ground, 0);
    vec2 p = vUv * vec2(size);
    ivec2 at = ivec2(floor(p - 0.5));
    vec2 f = fract(p - 0.5);
    // A single gather locates the edges. Decode each class before interpolating:
    // averaging air and a natural cave must never produce a tinted dug wall.
    vec4 tag = textureGather(ground, (vec2(at) + 1.0) / vec2(size), 3).wzxy;
    vec4 weights = vec4(1.0 - f.x, f.x, 1.0 - f.x, f.x) * vec4(1.0 - f.y, 1.0 - f.y, f.y, f.y);
    vec4 ink = step(0.5, tag);
    vec4 dug = step(0.125, tag) - step(0.25, tag);
    float coverage = dot(weights, ink + dug * vFx.a);
    if (coverage <= 0.0) discard;
    vec4 fill = clamp((tag * 255.0 - 160.0) / 95.0, 0.0, 1.0);
    float rock = dot(weights, fill);
    vec3 rgb = vec3(0);
    if (rock < coverage) {
        vec4 paint = weights * (ink - fill);
        vec4 wall = weights * dug * vFx.a;
        vec2 corner = (vec2(at) + 0.5) / vec2(size);
        rgb = textureLod(ground, corner, 0.0).rgb * (paint.x + wall.x * vFx.rgb)
            + textureLodOffset(ground, corner, 0.0, ivec2(1, 0)).rgb * (paint.y + wall.y * vFx.rgb)
            + textureLodOffset(ground, corner, 0.0, ivec2(0, 1)).rgb * (paint.z + wall.z * vFx.rgb)
            + textureLodOffset(ground, corner, 0.0, ivec2(1, 1)).rgb * (paint.w + wall.w * vFx.rgb);
    }
    vec3 n = vec3(0, 0, 1);
    if (rock > 0.0) {
        vec3 base;
        rockMaterial(p, clamp(span * 0.45, 0.5, 2.5), blendTiles, base, n);
        float sun = dot(n, vec3(-0.54, 0.72, 0.435));
        vec3 light = vec3(0.82, 0.86, 0.91) + vec3(0.43, 0.36, 0.26) * sun;
        rgb += rock * base * (layer.sky.z < 0.0 ? light : vec3(1.0));
    }
    rgb /= coverage;
    vec3 face = n; // (with the lie of the edge near by)
    if (layer.sky.z >= 0.0) {
        float day = layer.sky.z;
        float sunset = 1.0 - abs(2.0 * day - 1.0);
        // Catch the moving key on exposed ledges and deepen the undersides.
        vec2 key = layer.sky.xy;
        vec2 du = vec2(13.0, 0.0) / vec2(size), dv = vec2(0.0, 13.0) / vec2(size);
        float above = textureLod(ground, vUv - dv, 0.0).a;
        float below = textureLod(ground, vUv + dv, 0.0).a;
        float left = textureLod(ground, vUv - du, 0.0).a;
        float right = textureLod(ground, vUv + du, 0.0).a;
        face = normalize(n + vec3(left - right, below - above, 0) * 0.76);
        float diffuse = max(dot(face, normalize(vec3(key, 0.54))), 0.0) * smoothstep(0.0, 0.30, key.y);
        vec3 ambient = mix(vec3(0.39, 0.41, 0.67), vec3(0.79, 0.84, 0.87), day);
        vec3 beam = mix(vec3(0.24, 0.67, 0.92), vec3(0.53, 0.45, 0.32), day);
        ambient += sunset * vec3(0.15, 0.025, -0.075);
        beam = mix(beam, vec3(0.87, 0.43, 0.16), sunset);
        rgb *= ambient + beam * diffuse;
        rgb += vec3(0.029, 0.028, 0.077) * (1.0 - day);
        rgb += vec3(0.015, 0.11, 0.24) * (1.0 - day) * diffuse * max(0.0, below - above);
    }
    vec3 add = vec3(0);
    for (int i = 0; i < int(layer.origin.w + 0.5); ++i) {
        Lamp lamp = layer.lamps[i];
        vec2 delta = (lamp.place.xy - gl_FragCoord.xy) / lamp.place.z;
        float falloff = max(0.0, 1.0 - length(delta));
        if (falloff <= 0.0) continue;
        vec3 direction = normalize(vec3(delta.x, -delta.y, 0.28));
        float diffuse = 0.25 + 0.75 * max(0.0, dot(n, direction));
        // (a ledge keeps the light of a fire on it from its own underside)
        diffuse *= smoothstep(-1.0, -0.1, dot(normalize(face.xy + vec2(0.0, 1e-4)), direction.xy) * min(1.0, 2.0 * length(face.xy)));
        add += lamp.color.rgb * (lamp.place.w * falloff * falloff * diffuse);
    }
    rgb += (rgb + 0.18) * add;
    return vec4(shaded(clamp(rgb, 0.0, 1.0), n, false, false, false), coverage);
}

// The picture is blended with colours already multiplied by their coverage, so a flame can also add light
void put(vec3 rgb, float coverage) { outColor = vec4(rgb * coverage, coverage); }

void main() {
    int kind = int(vKind.x + 0.5), flags = int(vKind.y + 0.5);
    if (kind == kWater || kind == kClouds) {
        vec3 glow = vec3(0);
        vec4 paint = kind == kWater ? ocean(glow) : clouds();
        put(shaded(min(paint.rgb, vec3(1)), vec3(0, 0, 1), false, false, false), paint.a);
        outColor.rgb += glow; // (light: linear)
        return;
    }
    if (kind == kFire) {
        vec4 paint = fireStrip();
        if (paint.a <= 0.003) discard;
        outColor = paint;
        return;
    }
    if (kind == kFragment) {
        // Freeze the source patch at the cut. In contrast to the ground
        // itself, the moving piece is independent of the current air mask.
        vec2 q = vUv * 2.0 - 1.0;
        float skew = fract(vFx.x * 23.17 + vFx.y * 31.7) - 0.5;
        float edge = max(max(abs(q.x + q.y * skew * 0.37), abs(q.y)),
                         max(abs(q.x + q.y * 0.72) * 0.79, abs(q.y - q.x * 0.81) * (0.74 + skew * 0.19)));
        float alpha = vColor.a * (1.0 - smoothstep(0.94 - fwidth(edge), 1.0, edge));
        if (alpha <= 0.0) discard;
        vec2 source = vFx.xy + (vUv - 0.5) * vFx.zw;
        vec3 rgb, n = vec3(0, 0, 1);
        if ((flags & kNormals) != 0) {
            rockMaterial(source, 1.2, (flags & kBlendTiles) != 0, rgb, n);
        } else {
            vec4 cut = textureLod(sprites, source, 0.0);
            rgb = cut.rgb;
            alpha *= cut.a;
        }
        // A narrow bevel catches sky and impact light as the face turns.
        float c = cos(vAngle), s = sin(vAngle);
        n = normalize(n + vec3(q.x, -q.y, 0.0) * smoothstep(0.56, 1.0, edge) * 1.8);
        n.xy = mat2(c, -s, s, c) * n.xy;
        if (layer.sky.z >= 0.0) {
            float key = max(0.0, dot(n, normalize(vec3(layer.sky.xy, 0.55))));
            rgb *= mix(vec3(0.42, 0.51, 0.76), vec3(0.89, 0.90, 0.92), layer.sky.z) + 0.46 * key;
        }
        vec3 shone = vec3(0);
        for (int i = 0; i < int(layer.origin.w + 0.5); ++i) {
            Lamp lamp = layer.lamps[i];
            float glow = max(0.0, 1.0 - length(lamp.place.xy - gl_FragCoord.xy) / lamp.place.z);
            shone += lamp.color.rgb * (lamp.place.w * glow * glow);
        }
        rgb += (rgb + 0.15) * 0.57 * shone;
        put(shaded(clamp(rgb, 0.0, 1.0), n, false, false, false), alpha);
        return;
    }
    if (kind == kGround && layer.fillParams.z > 0.0) {
        float span = fwidth(vUv.x) * float(textureSize(ground, 0).x) * layer.fillParams.z;
        vec4 paint = reliefGround(span, (flags & kBlendTiles) != 0);
        put(paint.rgb, paint.a);
        return;
    }
    bool lit = (flags & kLit) != 0;
    if (kind == kHazeBehind || kind == kHazeFront) {
        vec4 h = haze(kind == kHazeFront ? 1.0 : 0.0, lit);
        if (h.a <= 0.0) discard;
        put(shaded(h.rgb, vec3(0.0, 0.0, 1.0), lit, false, false), h.a);
        return;
    }
    vec4 col = vColor;
    float coverage = 1.0;
    vec3 normal = vec3(0.0, 0.0, 1.0);
    if (kind == kPicture) { // without filtering: every pixel of the picture stays a sharp square
        vec2 size = vec2(textureSize(sprites, 0));
        vec4 tex = texelFetch(sprites, ivec2(clamp(vUv * size, vec2(0.0), size - 1.0)), 0);
        col.rgb *= tex.rgb;
        coverage = tex.a;
        // Its normal map: the same pixel of the picture beside it; mirrored and turned with it (the angle turns
        // clockwise on the screen: the same in the plane, y up)
        if ((flags & kNormals) != 0 && lit) {
            vec3 n = texelFetch(sprites, ivec2(clamp((vUv + vFx.xy) * size, vec2(0.0), size - 1.0)), 0).xyz * 2.0 - 1.0;
            if ((flags & kMirrored) != 0) n.x = -n.x;
            float c = cos(vAngle), s = sin(vAngle);
            normal = normalize(vec3(n.x * c + n.y * s, -n.x * s + n.y * c, n.z));
        }
    }
    if (kind == kGround) { // the ground of pixels: its image over the quad, a texel per picture pixel
        ivec2 size = textureSize(ground, 0);
        ivec2 at = clamp(ivec2(floor(vUv * vec2(size))), ivec2(0), size - 1);
        vec4 tex = texelFetch(ground, at, 0);
        col.rgb *= tex.rgb;
        // (the alpha says what a texel is, FlatGroundLook: 1 the ground, less what grows over it or the wall behind
        // a cave - drawn whole all the same; 0 air)
        coverage = tex.a > ((flags & kHideWall) != 0 ? 0.5 : 0.0) ? 1.0 : 0.0;
        // A screen can reveal just the backing of a cut (48), leaving natural
        // openings (96) and sky (0) clear. The surface fringe (160) stays on top.
        if (vFx.a > 0.0 && tex.a > 0.0 && tex.a < 0.25) {
            col.rgb *= vFx.rgb;
            coverage = 1.0;
        }
        // Its edges face the air: the normal leans towards the side where the air is (the air above a surface turns
        // it up to the sky, an overhang down) - inside the ground it faces the viewer
        if ((flags & kNormals) != 0 && lit && tex.a > 0.99) {
            float l = step(0.99, texelFetch(ground, clamp(at - ivec2(1, 0), ivec2(0), size - 1), 0).a);
            float r = step(0.99, texelFetch(ground, clamp(at + ivec2(1, 0), ivec2(0), size - 1), 0).a);
            float u = step(0.99, texelFetch(ground, clamp(at - ivec2(0, 1), ivec2(0), size - 1), 0).a);
            float d = step(0.99, texelFetch(ground, clamp(at + ivec2(0, 1), ivec2(0), size - 1), 0).a);
            normal = normalize(vec3((l - r) * 0.7, (d - u) * 0.7, 1.0)); // (row + 1 is lower: y up is d - u)
        }
    }
    if (coverage <= 0.0) discard;

    put(shaded(col.rgb, normal, lit, true, (flags & kShaded) != 0), col.a * coverage);
}
