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
// The same instances as numbers, 16 to an instance (a shadow mask reads one number of a quad, not all of it)
layout(std430, set = 1, binding = 0) readonly buffer InstanceWords { float word[]; };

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

// Bit k (0..207) of a data quad of a shadow mask (Overlay::shadowMask: 16 bits in each of 13 of its numbers - rect,
// v0..v1, angle, flags, fx: the numbers 0-3, 5-7, 9, 11, 12-15 of the instance)
const int kMaskSlot[13] = int[13](0, 1, 2, 3, 5, 6, 7, 9, 11, 12, 13, 14, 15);
bool maskBit(int quad, int k) {
    float v = word[quad * 16 + kMaskSlot[k >> 4]];
    return ((uint(v) >> uint(k & 15)) & 1u) != 0u;
}

// Whether the picture pixel at cell (counted from the block's origin, y down) is set in a plane of the shadow mask
// (0: what is solid in the play plane; 1: what stands behind it and shades the sun only - trees; the planes lie one
// after the other, each a whole number of data quads); outside it nothing is
bool maskAt(Instance sun, int block, ivec2 cell, int plane) {
    ivec2 at = cell - ivec2(sun.rect.zw);
    int cols = int(sun.angle), rows = int(sun.flags);
    if (at.x < 0 || at.y < 0 || at.x >= cols || at.y >= rows) return false;
    int i = at.y * cols + at.x;
    return maskBit(block + int(sun.fx.w) + plane * ((cols * rows + 207) / 208) + i / 208, i % 208);
}
bool solidAt(Instance sun, int block, ivec2 cell) { return maskAt(sun, block, cell, 0); }

// How much of a light coming from direction dir (in cells, y down) reaches this picture pixel: 0 where something solid
// lies between, 1 where nothing does. A ray from the pixel towards the light, a cell a step: first through what the
// pixel itself belongs to (the solid it lies in), then through the open air; the first solid cell after the air holds
// the light back - if it is at least kThick cells thick along the ray and lies more than kNear cells beyond where the
// ray left its own solid (blades of grass, a thin twig, the bumps of the surface the ray skims along when the sun is
// low cast none: else the top of every tile would shade the next one; a wall the ray still runs in beyond kNear does
// shade - the foot of a cliff lies in its shadow). The face of the ground is lit by the sky as a whole: a
// shadow on its surface fades out over kSkin cells into it (the deeper the pixel lies below the surface the ray leaves
// by, the less of the shadow) and does not reach deeper. cells: how far it looks. The ray goes kStride cells a step
// (half the work; the edge of a shadow is dithered anyway).
// shaded: the pixel also lies in the shade of what stands behind the play plane (the second plane of the mask: trees
// over the ground). Such a thing in the open air on the ray's way, as thick and as far off as a block would have to
// be, takes most of the sun but not as much as a block (kLeaves of what a block's shadow takes stays: light comes
// through a crown, and a meadow full of black holes under its trees is no meadow) and the ray goes on - a cliff behind the tree still takes the rest. It is never
// part of the pixel's own solid: the ground below a trunk is not "inside" the tree
const int kSkin = 16; // cells (2 m)
const int kThick = 3; // cells (0.375 m)
const int kNear = 8;  // cells (1 m)
const int kStride = 2;
const float kLeaves = 0.2;
float reaches(Instance sun, int block, ivec2 cell, vec2 dir, int cells, bool shaded) {
    vec2 p = vec2(cell) + 0.5;
    int inside = 0;  // cells of its own solid the ray went through
    int blocked = 0; // solid cells in a row after the air
    int leaves = 0;  // cells of a tree in a row in the air
    float most = 1.0; // what a tree on the way leaves of the sun
    bool wasOpen = !solidAt(sun, block, cell);
    for (int i = kStride; i <= cells; i += kStride) {
        ivec2 at = ivec2(floor(p + dir * float(i)));
        bool solid = solidAt(sun, block, at);
        if (!solid) {
            wasOpen = true;
            blocked = 0;
            if (shaded && most == 1.0) {
                if (!maskAt(sun, block, at, 1)) leaves = 0;
                else if (i - inside > kNear && (leaves += kStride) >= kThick)
                    most = mix(kLeaves, 1.0, float(inside) / float(kSkin));
            }
        } else if (wasOpen) {
            if (i - inside > kNear && (blocked += kStride) >= kThick) return min(most, float(inside) / float(kSkin));
        } else if ((inside += kStride) >= kSkin) {
            return 1.0;
        }
    }
    return most;
}
// How much of the light of a lamp reaches this picture pixel through what is solid on the way: light seeps into the
// ground and through a wall and is used up in it - gone after kSeep solid cells along the ray (as in games of blocks
// lit by torches: no hard wedge of shadow that swings about with every step of the one who carries the torch, but
// the ground glowing near its surface and dark in its depth, and a room behind a wall staying dark). cells: how far
// the light is; kStride cells a step
const float kSeep = 18.0; // cells (2.25 m)
float seeps(Instance sun, int block, ivec2 cell, vec2 dir, int cells) {
    vec2 p = vec2(cell) + 0.5;
    float solid = solidAt(sun, block, cell) ? 1.0 : 0.0;
    for (int i = kStride; i <= cells; i += kStride)
        if (solidAt(sun, block, ivec2(floor(p + dir * float(i)))) && (solid += float(kStride)) >= kSeep) return 0.0;
    float left = 1.0 - solid / kSeep;
    return left * left;
}

// In linear light per picture pixel (8 per m): the light of the sky (ambient and sun, by the time of day) that fades
// out with the depth below the ground, and the point lights (torches) with their fall-off; n: the normal of the
// surface (x right, y up, z towards the viewer). Returned in steps, dithered - light in pixel art falls in bands
vec3 lightAt(int block, vec3 n, bool shadows, bool shaded) {
    Instance head = inst[block], sun = inst[block + 1];
    float ppm = head.rect.z, pp = ppm / kPicturePixels; // screen pixels per m and per picture pixel
    vec2 origin = head.rect.xy;
    vec2 cell = floor((gl_FragCoord.xy - origin) / pp);
    vec2 pos = origin + (cell + 0.5) * pp;              // the middle of its picture pixel (screen, y down)
    float y = (origin.y - pos.y) / ppm;                 // m
    float deep = clamp((head.uv.z - y) / (head.uv.z - head.uv.w), 0.0, 1.0);
    float open = 1.0 - deep * (2.0 - deep) * 0.97;      // share of the light of the sky that reaches down here
    bool masked = shadows && sun.angle > 0.5; // (a shadow mask: Overlay::shadowMask)
    ivec2 at = ivec2(cell);
    // The sun: shadows along its way in the plane, up to kSunReach cells far. Where it hardly shines - the weak moon,
    // deep below the ground - they fade out smoothly and are not looked for (they would not show; no edge where they
    // end). A shadow keeps a little of it (light comes round from the sides as well)
    vec3 sunLight = sun.fx.rgb * max(dot(n, sun.uv.yzw), 0.0);
    const int kSunReach = 48; // cells (6 m)
    vec2 sunWay = vec2(sun.uv.y, -sun.uv.z);
    float shadowing = smoothstep(0.08, 0.3, dot(sunLight, vec3(1.0)) * open);
    if (masked && shadowing > 0.0 && dot(sunWay, sunWay) > 1e-4)
        sunLight *= mix(1.0, mix(0.1, 1.0, reaches(sun, block, at, normalize(sunWay), kSunReach, shaded)), shadowing);
    vec3 light = (head.fx.rgb + sunLight) * open;
    int count = int(head.uv.y + 0.5);
    for (int i = 0; i < count; ++i) {
        Instance l = inst[block + 2 + i];
        vec2 d = pos - l.rect.xy;
        float r = l.rect.z, q = dot(d, d) / (r * r);
        if (q >= 1.0) continue;
        vec3 toLight = normalize(vec3(-d.x, d.y, r * 0.4)); // (screen y points down, the plane's up)
        float strength = l.fx.w * (1.0 - q) * (1.0 - q) * max(dot(n, toLight), 0.0);
        // What is solid between uses the light up (seeps); the last cell before the light is left out (a lantern
        // stands on a block)
        float cells = length(d) / pp;
        if (masked && strength > 0.004 && cells > 2.0)
            strength *= seeps(sun, block, at, -d / (pp * cells), int(cells - 2.0));
        light += l.fx.rgb * strength;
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
// shadows: whether it takes shadows (not the haze: it is air); behind: also those of what stands behind the play plane
// (Overlay::pixelSprite shaded)
vec3 shaded(vec3 srgb, vec3 n, bool shadows, bool behind) {
    if (vLight.x <= 0.5) return pc.srgbTarget > 0.5 ? pow(srgb, vec3(2.2)) : srgb; // (most of the HUD)
    vec3 linear = pow(srgb, vec3(2.2));
    if (vLight.x > 0.5) linear *= lightAt(int(vLight.x + 0.5) - 1, n, shadows, behind);
    return pc.srgbTarget > 0.5 ? linear : pow(linear, vec3(1.0 / 2.2)); // (an sRGB target converts when writing)
}

void main() {
    if (vUv.x >= 7.5) { // a haze (u from 8; v: 0 behind the level, 1 in front)
        vec4 h = haze(vUv.y);
        if (h.a <= 0.0) discard;
        outColor = vec4(shaded(h.rgb, vec3(0.0, 0.0, 1.0), false, false), h.a);
        return;
    }
    // u from 2: from the image atlas (Overlay::image shifts the coordinates by 2), from 4: from the sprite atlas
    // (Overlay::sprite), from 6: the sprite atlas without filtering - every pixel of a pixel picture stays a sharp
    // square (Overlay::pixelSprite, a map in 2D); color = image times tint
    vec4 col = vColor;
    float coverage;
    bool behind = false; // (it lies in the shade of trees: fx.w from 2, Overlay::pixelSprite)
    vec3 normal = vec3(0.0, 0.0, 1.0);
    if (vUv.x >= 5.5) {
        vec2 size = vec2(textureSize(sprites, 0));
        vec2 uv = vUv - vec2(6.0, 0.0);
        vec4 tex = texelFetch(sprites, ivec2(clamp(uv * size, vec2(0.0), size - 1.0)), 0);
        col.rgb *= tex.rgb;
        coverage = tex.a;
        behind = vFx.w > 1.5;
        // Its normal map (Overlay::pixelSprite): the same pixel of the picture beside it; mirrored and turned with it
        // (the angle turns clockwise on the screen: the same in the plane, y up)
        if (vFx.z > 0.5 && vLight.x > 0.5) {
            vec3 n = texelFetch(sprites, ivec2(clamp((uv + vFx.xy) * size, vec2(0.0), size - 1.0)), 0).xyz * 2.0 - 1.0;
            if (mod(vFx.w, 2.0) > 0.5) n.x = -n.x; // (mirrored: 1, + 2 shaded)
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

    outColor = vec4(shaded(col.rgb, normal, true, behind), col.a * coverage);
}
