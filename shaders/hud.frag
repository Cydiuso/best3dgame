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
layout(location = 4) flat in vec2 vLight; // the light block (+1, 0 = not lit), 1 = mirrored
layout(location = 5) flat in float vAngle;

// The instances of this draw (HudRenderer::Instance, std430): a lit quad reads its light block from them
struct Instance {
    vec4  rect;
    vec4  uv;
    uint  color;
    float angle;
    float light;
    float flags;
    vec4  fx;
};
layout(std430, set = 1, binding = 0) readonly buffer Instances { Instance inst[]; };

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

// --- The light of a map in 2D (Overlay::lighting; the block: see Overlay.cpp) ---
// In linear light per picture pixel (8 per m): the light of the sky (ambient and sun, by the time of day) that fades
// out with the depth below the ground, and the point lights (torches) with their fall-off; n: the normal of the
// surface (x right, y up, z towards the viewer). Returned in steps, dithered - light in pixel art falls in bands
vec3 lightAt(int block, vec3 n) {
    Instance head = inst[block], sun = inst[block + 1];
    float ppm = head.rect.z, pp = ppm / kPicturePixels; // screen pixels per m and per picture pixel
    vec2 origin = head.rect.xy;
    vec2 cell = floor((gl_FragCoord.xy - origin) / pp);
    vec2 pos = origin + (cell + 0.5) * pp;              // the middle of its picture pixel (screen, y down)
    float y = (origin.y - pos.y) / ppm;                 // m
    float deep = clamp((head.uv.z - y) / (head.uv.z - head.uv.w), 0.0, 1.0);
    float open = 1.0 - deep * (2.0 - deep) * 0.97;      // share of the light of the sky that reaches down here
    vec3 light = (head.fx.rgb + sun.fx.rgb * max(dot(n, sun.uv.yzw), 0.0)) * open;
    int count = int(head.uv.y + 0.5);
    for (int i = 0; i < count; ++i) {
        Instance l = inst[block + 2 + i];
        vec2 d = pos - l.rect.xy;
        float r = l.rect.z, q = dot(d, d) / (r * r);
        if (q >= 1.0) continue;
        vec3 toLight = normalize(vec3(-d.x, d.y, r * 0.4)); // (screen y points down, the plane's up)
        light += l.fx.rgb * (l.fx.w * (1.0 - q) * (1.0 - q) * max(dot(n, toLight), 0.0));
    }
    // (the steps are even for the eye - on the square root -, so the dark is not coarser than the bright)
    const float kSteps = 20.0;
    vec3 eye = floor(sqrt(max(light, vec3(0.0))) * kSteps + bayer4(cell)) / kSteps;
    return eye * eye;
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
    } else if (vLight.x > 0.5) { // in front, lit: a thinner mist only (the light fades out with the depth itself)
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

// A colour (sRGB) as the target wants it: lit by its light block if it has one (in linear light), else as it is;
// n: the normal of the surface there (flat: 0, 0, 1)
vec3 shaded(vec3 srgb, vec3 n) {
    if (vLight.x <= 0.5) return pc.srgbTarget > 0.5 ? pow(srgb, vec3(2.2)) : srgb; // (most of the HUD)
    vec3 linear = pow(srgb, vec3(2.2));
    if (vLight.x > 0.5) linear *= lightAt(int(vLight.x + 0.5) - 1, n);
    return pc.srgbTarget > 0.5 ? linear : pow(linear, vec3(1.0 / 2.2)); // (an sRGB target converts when writing)
}

void main() {
    if (vUv.x >= 7.5) { // a haze (u from 8; v: 0 behind the level, 1 in front)
        vec4 h = haze(vUv.y);
        if (h.a <= 0.0) discard;
        outColor = vec4(shaded(h.rgb, vec3(0.0, 0.0, 1.0)), h.a);
        return;
    }
    // u from 2: from the image atlas (Overlay::image shifts the coordinates by 2), from 4: from the sprite atlas
    // (Overlay::sprite), from 6: the sprite atlas without filtering - every pixel of a pixel picture stays a sharp
    // square (Overlay::pixelSprite, a map in 2D); color = image times tint
    vec4 col = vColor;
    float coverage;
    vec3 normal = vec3(0.0, 0.0, 1.0);
    if (vUv.x >= 5.5) {
        vec2 size = vec2(textureSize(sprites, 0));
        vec2 uv = vUv - vec2(6.0, 0.0);
        vec4 tex = texelFetch(sprites, ivec2(clamp(uv * size, vec2(0.0), size - 1.0)), 0);
        col.rgb *= tex.rgb;
        coverage = tex.a;
        // Its normal map (Overlay::pixelSprite): the same pixel of the picture beside it; mirrored and turned with it
        // (the angle turns clockwise on the screen: the same in the plane, y up)
        if (vFx.z > 0.5 && vLight.x > 0.5) {
            vec3 n = texelFetch(sprites, ivec2(clamp((uv + vFx.xy) * size, vec2(0.0), size - 1.0)), 0).xyz * 2.0 - 1.0;
            if (vFx.w > 0.5) n.x = -n.x;
            float c = cos(vAngle), s = sin(vAngle);
            normal = normalize(vec3(n.x * c + n.y * s, -n.x * s + n.y * c, n.z));
        }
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

    outColor = vec4(shaded(col.rgb, normal), col.a * coverage);
}
