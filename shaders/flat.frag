#version 450

// The picture of a map in 2D (FlatRenderer.cpp, FlatLayer): pixel pictures as sharp squares, plain rectangles and the
// haze of the depth, lit per picture pixel by the light of the hour, the lamps of the map and what holds light back
layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

// Sprite atlas: the images of the project (RGBA, sRGB-encoded) and their normal maps
layout(set = 0, binding = 0) uniform sampler2D sprites;

// The layer (FlatRenderer LayerData, std430): its light and, behind it, the two planes of its shadow mask
struct Lamp {
    vec4 place; // xy: screen pixels, z: radius (pixels), w: strength
    vec4 color; // rgb, linear light
};
layout(std430, set = 0, binding = 1) readonly buffer Layer {
    vec4  origin;       // xy: screen pixels of the plane's origin, z: screen pixels per m, w: number of lamps
    vec4  depth;        // x: from here down (m) the light of the sky fades out, y: gone here
    vec4  ambient;      // rgb, linear light
    vec4  sunDirection; // xyz towards the sun in the plane (x right, y up, z towards the viewer)
    vec4  sun;          // rgb
    ivec4 mask;         // first column and row, columns and rows of the shadow mask (0 columns: none)
    Lamp  lamps[16];
    uint  bits[];       // a bit per picture pixel, row by row: the plane of what is solid, then of what only shades
} layer;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;
layout(location = 2) in vec2 vLocal;
layout(location = 3) flat in vec4 vFx;
layout(location = 4) flat in vec2 vKind; // FlatLayer::Kind, FlatLayer::Flag added up
layout(location = 5) flat in float vAngle;

layout(location = 0) out vec4 outColor;

const int kRect = 0, kPicture = 1, kHazeBehind = 2, kHazeFront = 3;         // FlatLayer::Kind
const int kLit = 1, kMirrored = 2, kNormals = 4, kShaded = 8;               // FlatLayer::Flag

// --- The haze of the depth of a map in 2D (FlatLayer::haze) ---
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

// --- The light ---

// Whether the picture pixel at cell (counted from the plane's origin, y down) is set in a plane of the shadow mask
// (0: what is solid in the play plane; 1: what stands behind it and shades the sun only - trees); outside it nothing is
bool maskAt(ivec2 cell, int plane) {
    ivec2 at = cell - layer.mask.xy;
    int cols = layer.mask.z, rows = layer.mask.w;
    if (at.x < 0 || at.y < 0 || at.x >= cols || at.y >= rows) return false;
    int i = at.y * cols + at.x + plane * (((cols * rows + 31) / 32) * 32);
    return ((layer.bits[i >> 5] >> uint(i & 31)) & 1u) != 0u;
}
bool solidAt(ivec2 cell) { return maskAt(cell, 0); }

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
float reaches(ivec2 cell, vec2 dir, int cells, bool shaded) {
    vec2 p = vec2(cell) + 0.5;
    int inside = 0;  // cells of its own solid the ray went through
    int blocked = 0; // solid cells in a row after the air
    int leaves = 0;  // cells of a tree in a row in the air
    float most = 1.0; // what a tree on the way leaves of the sun
    bool wasOpen = !solidAt(cell);
    for (int i = kStride; i <= cells; i += kStride) {
        ivec2 at = ivec2(floor(p + dir * float(i)));
        bool solid = solidAt(at);
        if (!solid) {
            wasOpen = true;
            blocked = 0;
            if (shaded && most == 1.0) {
                if (!maskAt(at, 1)) leaves = 0;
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
float seeps(ivec2 cell, vec2 dir, int cells) {
    vec2 p = vec2(cell) + 0.5;
    float solid = solidAt(cell) ? 1.0 : 0.0;
    for (int i = kStride; i <= cells; i += kStride)
        if (solidAt(ivec2(floor(p + dir * float(i)))) && (solid += float(kStride)) >= kSeep) return 0.0;
    float left = 1.0 - solid / kSeep;
    return left * left;
}

// In linear light per picture pixel (8 per m): the light of the sky (ambient and sun, by the time of day) that fades
// out with the depth below the ground, and the lamps (torches) with their fall-off; n: the normal of the surface (x
// right, y up, z towards the viewer). Returned in steps, dithered - light in pixel art falls in bands
// shadows: whether it takes shadows; shaded: also those of what stands behind the play plane
vec3 lightAt(vec3 n, bool shadows, bool shaded) {
    float ppm = layer.origin.z, pp = ppm / kPicturePixels; // screen pixels per m and per picture pixel
    vec2 origin = layer.origin.xy;
    vec2 cell = floor((gl_FragCoord.xy - origin) / pp);
    vec2 pos = origin + (cell + 0.5) * pp;              // the middle of its picture pixel (screen, y down)
    float y = (origin.y - pos.y) / ppm;                 // m
    float deep = clamp((layer.depth.x - y) / (layer.depth.x - layer.depth.y), 0.0, 1.0);
    float open = 1.0 - deep * (2.0 - deep) * 0.97;      // share of the light of the sky that reaches down here
    bool masked = shadows && layer.mask.z > 0;
    ivec2 at = ivec2(cell);
    // The sun: shadows along its way in the plane, up to kSunReach cells far. Where it hardly shines - the weak moon,
    // deep below the ground - they fade out smoothly and are not looked for (they would not show; no edge where they
    // end). A shadow keeps a little of it (light comes round from the sides as well)
    vec3 sunLight = layer.sun.rgb * max(dot(n, layer.sunDirection.xyz), 0.0);
    const int kSunReach = 48; // cells (6 m)
    vec2 sunWay = vec2(layer.sunDirection.x, -layer.sunDirection.y);
    float shadowing = smoothstep(0.08, 0.3, dot(sunLight, vec3(1.0)) * open);
    if (masked && shadowing > 0.0 && dot(sunWay, sunWay) > 1e-4)
        sunLight *= mix(1.0, mix(0.1, 1.0, reaches(at, normalize(sunWay), kSunReach, shaded)), shadowing);
    vec3 light = (layer.ambient.rgb + sunLight) * open;
    int count = int(layer.origin.w + 0.5);
    for (int i = 0; i < count; ++i) {
        vec2 d = pos - layer.lamps[i].place.xy;
        float r = layer.lamps[i].place.z, q = dot(d, d) / (r * r);
        if (q >= 1.0) continue;
        vec3 toLight = normalize(vec3(-d.x, d.y, r * 0.4)); // (screen y points down, the plane's up)
        float strength = layer.lamps[i].place.w * (1.0 - q) * (1.0 - q) * max(dot(n, toLight), 0.0);
        // What is solid between uses the light up (seeps); the last cell before the light is left out (a lantern
        // stands on a block)
        float cells = length(d) / pp;
        if (masked && strength > 0.004 && cells > 2.0)
            strength *= seeps(at, -d / (pp * cells), int(cells - 2.0));
        light += layer.lamps[i].color.rgb * strength;
    }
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

void main() {
    int kind = int(vKind.x + 0.5), flags = int(vKind.y + 0.5);
    bool lit = (flags & kLit) != 0;
    if (kind >= kHazeBehind) {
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
    if (coverage <= 0.0) discard;

    outColor = vec4(shaded(col.rgb, normal, lit, true, (flags & kShaded) != 0), col.a * coverage);
}
