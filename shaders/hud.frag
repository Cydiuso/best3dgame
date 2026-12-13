#version 450

layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

// Font atlas: coverage 0..1 (see Font.h); image atlas: color images (RGBA, sRGB-encoded, Overlay::image)
layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(set = 0, binding = 1) uniform sampler2D images;
// Sprite atlas: the images of the screen rune of a project (RGBA, sRGB-encoded, Overlay::sprite)
layout(set = 0, binding = 2) uniform sampler2D sprites;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;
layout(location = 2) in vec2 vLocal;
layout(location = 3) flat in vec4 vFx;

layout(location = 0) out vec4 outColor;

// --- The haze of the depth of a map in 2D (Overlay::haze) ---
// Units: m on the plane of the map; a picture has 8 pixels per m (FlatView::kPixelsPerMeter). The haze begins
// kHazeTop above y = 0 (inside a pit, below its rim) and is as thick and dark as it gets kHazeBottom below it.
// Nowhere a hard edge: behind the level it turns the backdrop seen through a pit smoothly into the colour of the void
// (kVoid, FlatView::level's rect below y = 0) by y = 0, and in front everything darkens smoothly with depth
const float kPicturePixels = 8.0;
const float kHazeTop = 2.5, kHazeBottom = -7.0;
const vec3 kVoid = vec3(0x28, 0x30, 0x48) / 255.0; // sRGB, as the rect of the void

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

// The colour (sRGB) and coverage of the haze at this pixel; front 0: the mist behind the level, 1: in front of it
vec4 haze(float front) {
    vec2 plane = vec2(vFx.x + vLocal.x / vFx.z, vFx.y - vLocal.y / vFx.z);
    vec2 pixel = floor(plane * kPicturePixels); // whole picture pixels: the haze is pixel art like the rest
    vec2 p = (pixel + 0.5) / kPicturePixels;
    float t = floor(vFx.w * 10.0) / 10.0;       // it moves in steps (10 per s), not smoothly
    float deep = clamp((kHazeTop - p.y) / (kHazeTop - kHazeBottom), 0.0, 1.0); // 0 where it begins, 1 at the bottom
    if (deep <= 0.0) return vec4(0.0);
    // Banks of mist: wide and flat, drifting sideways and slowly rising; three octaves
    vec2 q = vec2(p.x * 0.22 + t * 0.12, p.y * 0.55 - t * 0.05);
    float n = valueNoise(q) * 0.55 + valueNoise(q * 2.1 + vec2(t * 0.1, 3.7)) * 0.3 + valueNoise(q * 4.3) * 0.15;
    float banks = smoothstep(0.25, 0.75, n);
    float thick = deep * (2.0 - deep);           // it thickens fast below the rim, slowly near the bottom
    float mist = clamp(thick * (0.35 + 0.9 * banks), 0.0, 1.0);
    vec3 mistColor = mix(vec3(0.42, 0.48, 0.62), vec3(0.16, 0.15, 0.27), deep); // blue-grey, violet-dark below
    float a;
    vec3 color;
    if (front < 0.5) { // behind the level: mist over the backdrop fading into the void, opaque at y = 0
        float down = clamp((kHazeTop - p.y) / kHazeTop, 0.0, 1.0);
        float fill = down * down * (3.0 - 2.0 * down);
        float veil = mist * 0.7;
        a = veil + fill * (1.0 - veil);
        color = a > 0.0 ? (mistColor * veil + kVoid * fill * (1.0 - veil)) / a : kVoid;
    } else {           // in front: the darkness of the depth with a thinner mist over it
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

void main() {
    if (vUv.x >= 7.5) { // a haze (u from 8; v: 0 behind the level, 1 in front)
        vec4 h = haze(vUv.y);
        if (h.a <= 0.0) discard;
        if (pc.srgbTarget > 0.5) h.rgb = pow(h.rgb, vec3(2.2));
        outColor = h;
        return;
    }
    // u from 2: from the image atlas (Overlay::image shifts the coordinates by 2), from 4: from the sprite atlas
    // (Overlay::sprite), from 6: the sprite atlas without filtering - every pixel of a pixel picture stays a sharp
    // square (Overlay::pixelSprite, a map in 2D); color = image times tint
    vec4 col = vColor;
    float coverage;
    if (vUv.x >= 5.5) {
        vec2 size = vec2(textureSize(sprites, 0));
        vec4 tex = texelFetch(sprites, ivec2(clamp((vUv - vec2(6.0, 0.0)) * size, vec2(0.0), size - 1.0)), 0);
        col.rgb *= tex.rgb;
        coverage = tex.a;
    } else if (vUv.x >= 3.5) {
        vec4 tex = texture(sprites, vUv - vec2(4.0, 0.0));
        col.rgb *= tex.rgb;
        coverage = tex.a;
    } else if (vUv.x >= 1.5) {
        vec4 tex = texture(images, vUv - vec2(2.0, 0.0));
        col.rgb *= tex.rgb;
        coverage = tex.a;
    } else {
        coverage = texture(atlas, vUv).r;
    }
    if (coverage <= 0.0) discard;

    if (pc.srgbTarget > 0.5) col.rgb = pow(col.rgb, vec3(2.2)); // the hardware converts back when writing
    outColor = vec4(col.rgb, col.a * coverage);
}
