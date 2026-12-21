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

const int kRect = 0, kPicture = 1, kHazeBehind = 2, kHazeFront = 3, kGround = 4; // FlatLayer::Kind
const int kLit = 1, kMirrored = 2, kNormals = 4, kShaded = 8, kHideWall = 16;               // FlatLayer::Flag

// --- The haze of the depth of a map in 2D (FlatLayer::haze) ---
// Units: m on the plane of the map; a picture has 8 pixels per m (FlatView::kPixelsPerMeter). The haze begins
// layer.depth.x above y = 0 (inside a pit, below its rim) and is as thick and dark as it gets layer.depth.y (the
// scene's FlatAir: by default 2.5 and -7 m). Nowhere a hard edge: behind the level it turns the backdrop seen through
// a pit smoothly into the colour of the void (layer.voidColor, FlatView::level's rect below y = 0) by y = 0, and in
// front everything darkens smoothly with depth

float hash12(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), f.x), mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), f.x), f.y);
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

// A screen can use a finer repeating fill than its destructible mask. Alpha in the fill
// is height, independent of coverage. Clamp filtered samples to the tile inside the atlas.
vec4 fillAt(vec2 p) {
    vec2 size = vec2(layer.fillRect.zw);
    vec2 at = vec2(layer.fillRect.xy) + clamp(mod(p, size), vec2(0.5), size - 0.5);
    return textureLod(sprites, at / vec2(textureSize(sprites, 0)), 0.0);
}

vec4 reliefGround(float span) {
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
        // Gently bend the strata in plane space so adjacent repeats do not line up.
        uv += vec2(48, 34) * sin(uv.yx * vec2(0.0043, 0.0031));
        // A triangle around the sample gives a centred height gradient and
        // area filtering for the distant view with the same three fetches.
        float radius = clamp(span * 0.45, 0.5, 2.5);
        vec4 l = fillAt(uv + vec2(-0.866, 0.5) * radius);
        vec4 r = fillAt(uv + vec2(0.866, 0.5) * radius);
        vec4 u = fillAt(uv - vec2(0.0, radius));
        vec3 base = (l.rgb + r.rgb + u.rgb) / 3.0;
        vec2 slope = vec2((l.a - r.a) * 0.57735, (l.a + r.a - 2.0 * u.a) / 3.0);
        n = normalize(vec3(slope * (4.0 * layer.fillParams.w / radius), 1.0));
        float sun = dot(n, vec3(-0.54, 0.72, 0.435));
        vec3 light = vec3(0.82, 0.86, 0.91) + vec3(0.43, 0.36, 0.26) * sun;
        rgb += rock * base * light;
    }
    rgb /= coverage;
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
    if (int(vKind.x + 0.5) == kGround && layer.fillParams.z > 0.0) {
        float span = fwidth(vUv.x) * float(textureSize(ground, 0).x) * layer.fillParams.z;
        outColor = reliefGround(span);
        return;
    }
    int kind = int(vKind.x + 0.5), flags = int(vKind.y + 0.5);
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
