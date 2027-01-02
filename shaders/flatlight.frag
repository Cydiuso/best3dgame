#version 450

// The light image of a map in 2D (FlatRenderer): what has to be looked for along a ray, once per picture pixel of
// the view and not once per pixel of the screen - a picture pixel is 4 x 4 of those at 720 lines and 12 x 12 at 4K.
// The image is two fields side by side, each lightMap.z x lightMap.w picture pixels:
//   left:  rgb = the light of all lamps that arrives here (fall-off, used up by what is solid on the way), without
//          the angle of the surface; a = how much of the sun arrives past what is solid in the play plane
//   right: xy = the direction the lamp light comes from (the mean of the directions, weighted by their light - the
//          direction itself where one lamp shines, which is nearly everywhere; its z towards the viewer follows, as it
//          has length 1); z = how much of the sky reaches here (skyReaches: 0 deep in a cave or the ground); a = how
//          much of the sun arrives when what stands behind the play plane (trees) shades as well
// flat.frag multiplies with the angle of the surface (its normal), which differs per picture, and with the sky.
#define FLAT_LAYER_BINDING 0
#include "flat.glsl"

layout(location = 0) in vec2 vUV; // (post.vert; not used: the picture pixel follows from gl_FragCoord)
layout(location = 0) out vec4 outLight;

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

// How much of the light of the sky reaches this picture pixel: rays towards the sky (straight up and 30 and 60 degrees to
// either side), each the less the more solid cells it passes before it is out of reach (gone after kSkyFade of them):
// a cave below a roof of rock and the ground deep below its surface lie in the dark, a pit between walls a little
// darker below, a thin platform overhead takes hardly anything. Up to kSkyReach cells (the mask's margin round the view)
const int kSkyReach = 48;   // cells (6 m)
const float kSkyFade = 24.0; // cells (3 m)
float skyReaches(ivec2 cell) {
    const vec2 kWays[5] = vec2[5](vec2(0.0, -1.0), vec2(0.5, -0.866), vec2(-0.5, -0.866), vec2(0.866, -0.5),
                                  vec2(-0.866, -0.5));
    vec2 p = vec2(cell) + 0.5;
    float sum = 0.0;
    for (int k = 0; k < 5; ++k) {
        float solid = solidAt(cell) ? 1.0 : 0.0;
        for (int i = kStride; i <= kSkyReach && solid < kSkyFade; i += kStride)
            if (solidAt(ivec2(floor(p + kWays[k] * float(i))))) solid += float(kStride);
        sum += 1.0 - min(solid / kSkyFade, 1.0);
    }
    return sum / 5.0;
}

void main() {
    ivec2 texel = ivec2(gl_FragCoord.xy);
    bool right = texel.x >= layer.lightMap.z;
    ivec2 at = layer.lightMap.xy + ivec2(right ? texel.x - layer.lightMap.z : texel.x, texel.y);
    float ppm = layer.origin.z, pp = ppm / kPicturePixels; // screen pixels per m and per picture pixel
    vec2 pos = layer.origin.xy + (vec2(at) + 0.5) * pp;    // the middle of the picture pixel (screen, y down)
    bool masked = layer.mask.z > 0;

    // The sun: shadows along its way in the plane, up to kSunReach cells far. Where it hardly shines - the weak moon,
    // deep below the ground - flat.frag fades them out and they are not looked for (the most the sun gives here, on
    // a surface that faces it, decides)
    const int kSunReach = 48; // cells (6 m)
    float reach = 1.0;
    vec2 sunWay = vec2(layer.sunDirection.x, -layer.sunDirection.y);
    float most = dot(layer.sun.rgb, vec3(1.0)) * skyOpen((layer.origin.y - pos.y) / ppm);
    if (masked && smoothstep(0.08, 0.3, most) > 0.0 && dot(sunWay, sunWay) > 1e-4)
        reach = reaches(at, normalize(sunWay), kSunReach, right);

    vec3 sum = vec3(0.0), way = vec3(0.0);
    float weight = 0.0;
    int count = int(layer.origin.w + 0.5);
    for (int i = 0; i < count; ++i) {
        vec2 d = pos - lampAt(layer.lamps[i].place, layer.lamps[i].line, pos);
        float r = layer.lamps[i].place.z, q = dot(d, d) / (r * r);
        if (q >= 1.0) continue;
        vec3 toLight = normalize(vec3(-d.x, d.y, r * 0.4)); // (screen y points down, the plane's up)
        float strength = layer.lamps[i].place.w * (1.0 - q) * (1.0 - q);
        // What is solid between uses the light up (seeps); the last cell before the light is left out (a lantern
        // stands on a block). Also where hardly any light arrives: weak light must not pass through rock
        float cells = length(d) / pp;
        if (masked && cells > 2.0)
            strength *= seeps(at, -d / (pp * cells), int(cells - 2.0));
        vec3 light = layer.lamps[i].color.rgb * strength;
        float w = dot(light, vec3(0.2126, 0.7152, 0.0722));
        sum += light;
        way += toLight * w;
        weight += w;
    }
    if (!right) {
        outLight = vec4(sum, reach);
        return;
    }
    vec3 dir = weight > 0.0 ? normalize(way / weight) : vec3(0.0, 0.0, 1.0);
    outLight = vec4(dir.xy, masked ? skyReaches(at) : 1.0, reach);
}
