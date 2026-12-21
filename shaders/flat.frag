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

#define FLAT_LAYER_BINDING 1
#include "flat.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;
layout(location = 2) in vec2 vLocal;
layout(location = 3) flat in vec4 vFx;
layout(location = 4) flat in vec2 vKind; // FlatLayer::Kind, FlatLayer::Flag added up
layout(location = 5) flat in float vAngle;

layout(location = 0) out vec4 outColor;

const int kRect = 0, kPicture = 1, kHazeBehind = 2, kHazeFront = 3, kGround = 4, kWater = 5, kClouds = 6; // FlatLayer::Kind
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

// Waves live in metres on the XZ plane. Sum the analytic derivatives of
// crossing waves so the reflected sky moves with the slopes of the surface.
vec2 waveSlope(vec2 p, float t) {
    vec4 a = vec4(dot(p, vec2(0.23, 0.87)), dot(p, vec2(-0.49, 1.2)),
                  dot(p, vec2(0.99, 2.6)), dot(p, vec2(1.38, -3.1))) + t * vec4(1.31, 1.65, 2.1, 2.54);
    vec4 c = cos(a) * vec4(0.10, 0.072, 0.036, 0.021);
    return vec2(dot(c, vec4(0.23, -0.49, 0.99, 1.38)), dot(c, vec4(0.87, 1.2, 2.6, -3.1)));
}

vec4 ocean() {
    float t = vFx.z, ppm = vFx.y, height = layer.sky.w;
    float x = vFx.x + vUv.x / ppm;
    float shore = vUv.y - height;
    float amplitude = min(0.20 * ppm, 4.0);
    if (abs(shore) <= 1.47 * amplitude + 2.4)
        shore -= (sin(x * 0.34 + t * 1.05) + 0.47 * sin(x * 0.81 - t * 1.45)) * amplitude;
    // Let the far pass underlap the whole antialiased edge. The near
    // pass then blends once over the island or the matching distant wave.
    float feather = max(0.40, 0.72 * fwidth(shore));
    bool front = vFx.w > 0.5;
    if (front ? shore <= -feather : shore >= feather) discard;
    // Intersect a pinhole-camera ray with y=0. At the play plane z=focal/ppm,
    // a metre in the water projects to exactly one metre of the level.
    const float focal = 810.0;
    float depth = height / max(vUv.y, 0.5);
    vec2 p = vec2(vFx.x + vUv.x * depth / ppm, focal * (depth - 1.0) / ppm);
    // Long swells with broad patches of sky reflection. The short waves
    // fade into the distance before they shrink to subpixel highlights.
    p *= vec2(0.31, 0.125);
    t *= 0.53;
    vec2 warp = waveSlope(p * 0.55, t * 0.64);
    vec2 slope = waveSlope(p + warp * 2.65, t);
    float near = smoothstep(0.03, 0.68, 1.0 / depth);
    slope += waveSlope(p * 3.3 - warp, t * 1.52) * (0.44 * near);
    vec3 n = normalize(vec3(-slope.x, 1.0, -slope.y));
    vec3 eye = normalize(vec3(-vUv.x, vUv.y, -focal));
    vec3 light = normalize(vec3(layer.sky.x, -layer.sky.y, focal));
    vec3 reflected = reflect(-eye, n);
    float day = layer.sky.z;
    float sunset = 1.0 - abs(2.0 * day - 1.0);
    vec3 haze = mix(vec3(0.61, 0.44, 0.62), vec3(0.72, 0.88, 0.90) * layer.hazeTint.rgb, day);
    haze = mix(haze, vec3(0.94, 0.55, 0.37), sunset);
    vec3 deep = mix(vec3(0.11, 0.095, 0.32), vColor.rgb, day);
    deep = mix(deep, vec3(0.22, 0.16, 0.27), sunset * 0.48);
    // Break the reflection into broad painted facets. Their boundaries
    // advect with the swell instead of sliding across it as a screen tint.
    vec2 patchUV = p * vec2(0.64, 0.88) + warp * 1.8;
    float patchLight = valueNoise(patchUV - vec2(t * 0.13, 0)) * 0.70
                     + valueNoise(patchUV * 2.7 + slope + vec2(0, t * 0.32)) * 0.30;
    float ripple = smoothstep(-0.08, 0.19, slope.y + warp.y * 0.45);
    float facets = smoothstep(0.53, 0.62, patchLight + 0.15 * slope.y);
    float fresnel = pow(1.0 - clamp(abs(dot(n, eye)), 0.0, 1.0), 4.0);
    vec3 water = mix(deep, haze, 0.045 + 0.17 * fresnel + 0.18 * ripple + 0.26 * facets * near);
    vec3 shine = mix(vec3(0.56, 0.75, 1.0), vec3(1.0, 0.93, 0.64), day);
    shine = mix(shine, vec3(1.0, 0.53, 0.19), sunset);
    float alignment = clamp(dot(light, reflected), 0.0, 1.0);
    float glint = pow(alignment, 260.0) + 0.29 * pow(alignment, 52.0);
    float sunPath = exp(-abs(vUv.x - layer.sky.x + 155.0 * slope.x) / 78.0);
    float path = 0.32 * glint + sunPath * (0.05 + 0.21 * ripple);
    water += shine * path * smoothstep(0.0, 117.0, -layer.sky.y) * mix(1.0, 0.43, smoothstep(0.88, 1.55, 1.0 / depth));
    water = mix(haze, water, smoothstep(0.0, 0.73, 1.0 / depth));
    // The two passes must have identical colour on open water. Add foam
    // only where the crest covers solid ground (alpha tags 160..255).
    float coverage = smoothstep(0.0, 9.0, vUv.y);
    if (front) {
        if (shore < 2.4 && all(greaterThan(layer.fillParams.zw, vec2(0)))) {
            vec2 uv = (gl_FragCoord.xy - layer.fillParams.xy) / layer.fillParams.zw;
            if (all(greaterThanEqual(uv, vec2(0))) && all(lessThan(uv, vec2(1)))) {
                float land = smoothstep(0.40, 0.62, textureLod(ground, uv, 0.0).a);
                water += haze * land * (1.0 - smoothstep(0.0, 2.4, shore)) * (0.14 + 0.36 * ripple);
            }
        }
        coverage *= smoothstep(-feather, feather, shore);
    }
    return vec4(water, coverage);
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
        vec2 uv = (p + layer.fillParams.xy) * layer.fillParams.z;
        vec2 tile = vec2(layer.fillRect.zw);
        float radius = clamp(span * 0.45, 0.5, 2.5);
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
        vec3 base = (l.rgb + r.rgb + u.rgb) / 3.0;
        vec2 slope = vec2((l.a - r.a) * 0.57735, (l.a + r.a - 2.0 * u.a) / 3.0);
        n = normalize(vec3(slope * (4.0 * layer.fillParams.w / radius), 1.0));
        float sun = dot(n, vec3(-0.54, 0.72, 0.435));
        vec3 light = vec3(0.82, 0.86, 0.91) + vec3(0.43, 0.36, 0.26) * sun;
        rgb += rock * base * (layer.sky.z < 0.0 ? light : vec3(1.0));
    }
    rgb /= coverage;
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
        vec3 face = normalize(n + vec3(left - right, below - above, 0) * 0.76);
        float diffuse = max(dot(face, normalize(vec3(key, 0.54))), 0.0) * smoothstep(0.0, 0.30, key.y);
        vec3 ambient = mix(vec3(0.39, 0.41, 0.67), vec3(0.79, 0.84, 0.87), day);
        vec3 beam = mix(vec3(0.24, 0.67, 0.92), vec3(0.53, 0.45, 0.32), day);
        ambient += sunset * vec3(0.15, 0.025, -0.075);
        beam = mix(beam, vec3(0.87, 0.43, 0.16), sunset);
        rgb *= ambient + beam * diffuse;
        rgb += vec3(0.029, 0.028, 0.077) * (1.0 - day);
        rgb += vec3(0.015, 0.11, 0.24) * (1.0 - day) * diffuse * max(0.0, below - above);
    }
    if (layer.origin.w > 0.0) {
        Lamp lamp = layer.lamps[0];
        vec2 delta = (lamp.place.xy - gl_FragCoord.xy) / lamp.place.z;
        float falloff = max(0.0, 1.0 - length(delta));
        vec3 direction = normalize(vec3(delta.x, -delta.y, 0.28));
        float diffuse = 0.25 + 0.75 * max(0.0, dot(n, direction));
        rgb += (rgb + 0.18) * lamp.color.rgb * (lamp.place.w * falloff * falloff * diffuse);
    }
    return vec4(shaded(clamp(rgb, 0.0, 1.0), n, false, false, false), coverage);
}

void main() {
    int kind = int(vKind.x + 0.5), flags = int(vKind.y + 0.5);
    if (kind == kWater || kind == kClouds) {
        vec4 paint = kind == kWater ? ocean() : clouds();
        outColor = vec4(shaded(paint.rgb, vec3(0, 0, 1), false, false, false), paint.a);
        return;
    }
    if (kind == kGround && layer.fillParams.z > 0.0) {
        float span = fwidth(vUv.x) * float(textureSize(ground, 0).x) * layer.fillParams.z;
        outColor = reliefGround(span, (flags & kBlendTiles) != 0);
        return;
    }
    bool lit = (flags & kLit) != 0;
    if (kind == kHazeBehind || kind == kHazeFront) {
        vec4 h = haze(kind == kHazeFront ? 1.0 : 0.0, lit);
        if (h.a <= 0.0) discard;
        outColor = vec4(shaded(h.rgb, vec3(0.0, 0.0, 1.0), lit, false, false), h.a);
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

    outColor = vec4(shaded(col.rgb, normal, lit, true, (flags & kShaded) != 0), col.a * coverage);
}
