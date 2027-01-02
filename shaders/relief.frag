#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"

// A ground of pixels in depth: rock (reliefrock.glsl), what grows over it, blades, leaves and models, in
// the light of the sun, the sky and the lamps. Linear light; the picture is laid over the layers behind it (reliefcopy).
// With MODELS for models placed by a screen rune: gloss, metal, pictures and see-through ones, but no rock
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec3 vExtra;
layout(location = 4) flat in int vKind;
layout(location = 5) in vec4 vRest;

layout(set = 0, binding = 1) uniform sampler2DShadow uShadow;
layout(set = 0, binding = 2) uniform sampler3D uNoise; // reliefNoise of ReliefData.h, repeating
layout(set = 0, binding = 3) uniform sampler2D uShade; // reliefshade.frag: x how open a place is, y how far in front it lies (m)
layout(set = 0, binding = 4) uniform sampler2D uDepths; // the same image as uShadow, its bare depths

#ifdef MODELS
layout(set = 1, binding = 0) uniform sampler2D uImage; // colors multiplied by their alpha
#endif

layout(location = 0) out vec4 outColor;

const int kRock = 0, kPlant = 1, kModel = 2, kFoliage = 3, kGloss = 4, kMetal = 5, kGlow = 6, kImage = 7, kSkin = 16; // (kSkin: and above)

// The graphics levels (GraphicsPipelineDesc::shaderVariant, ReliefRenderer::levels): bits 0-3 how rich the surfaces are, 4-7 the
// shadows (0 none, 1 and 2 an edge of one width, 3 a softer one, 4 sharp at the foot and wider the farther off what throws them),
// 8 whether the joints are shaded, 9-11 samples per pixel
layout(constant_id = 2) const int kLevels = 0x821;
const int  kDetail = kLevels & 15, kShadows = (kLevels >> 4) & 15;
const bool kShade = ((kLevels >> 8) & 1) != 0;
const int  kSamples = (kLevels >> 9) & 7;
#ifdef MODELS
const bool kSkins = false;
const bool kWalled = true;  // (what stands in a room is lit by the lamps of that room alone, where there are walls)
#else
const bool kCraft = ((kLevels >> 13) & 1) != 0; // ... one of the patterns of reliefcraft.glsl is among it
const bool kSkins = ((kLevels >> 12) & 1) != 0; // the rules have built something: a ground without that pays nothing for it
const bool kWalled = kSkins;
#endif

#include "reliefrock.glsl"
#ifndef MODELS
#include "reliefskin.glsl"
#endif

float sunlight(vec3 p, vec3 n) {
    vec4 s = relief.shadow * vec4(p + n * relief.sunColor.w * 1.6, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.002))) || any(greaterThan(uv, vec2(0.998))) || s.z > 1.0) return 1.0;
    if (kShadows == 0) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(uShadow, 0));
    // A few soft lookups turned per pixel of the picture: a wide edge without bands
    const int taps = kShadows > 3 ? 16 : kShadows > 2 ? 12 : kDetail == 0 ? 3 : 5;
    float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    float lit = 0.0;
    if (kShadows > 3) { // how far off is what stands in the way? The farther, the wider the edge
        float away = 0.0, found = 0.0;
        for (int i = 0; i < 8; ++i) {
            float r = sqrt((float(i) + 0.5) / 8.0) * 14.0, a = float(i) * 2.399963 + turn;
            float d = s.z - 0.0010 - textureLod(uDepths, uv + vec2(cos(a), sin(a)) * r * texel, 0.0).x;
            if (d > 0.0) away += d, found += 1.0;
        }
        if (found == 0.0) return 1.0;
        texel *= mix(0.55, 5.4, clamp(away / found / relief.shape.x, 0.0, 1.0));
    }
    for (int i = 0; i < taps; ++i) {
        float r = sqrt((float(i) + 0.5) / float(taps)) * 2.4, a = float(i) * 2.399963 + turn;
        lit += texture(uShadow, vec3(uv + vec2(cos(a), sin(a)) * r * texel, s.z - 0.0008));
    }
    return lit / float(taps);
}

// How open this place is to the light around it, 0..1: the mean of the small image near it, of what lies about as deep
float openness() {
    vec3 p = vWorld;
    if (relief.turnZ.w > 0.0) p.z = dot(relief.turnZ.xyz, vWorld - vec3(relief.turnX.w, relief.turnY.w, 0.0));
    vec2 at = gl_FragCoord.xy / relief.eye.zw, texel = 1.0 / vec2(textureSize(uShade, 0));
    float sum = 0.0, all = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 s = textureLod(uShade, at + (vec2(i & 1, i >> 1) * 2.0 - 1.0) * texel, 0.0).xy;
        float w = 1.0 / (0.02 + (s.y - p.z) * (s.y - p.z));
        sum += s.x * w, all += w;
    }
    return sum / all;
}

// What a polished surface shows in this direction: the sky, a pale horizon, the dark ground
vec3 mirrored(vec3 r) {
    vec3 over = mix(relief.haze.rgb * 0.9 + relief.sunColor.rgb * 0.10, relief.skyColor.rgb * 0.9, smoothstep(0.05, 0.75, r.y));
    return mix(relief.groundColor.rgb * 0.45, over, smoothstep(-0.22, 0.10, r.y));
}

vec3 linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }

void main() {
    vec3 n = normalize(vNormal);
    vec3 view = normalize(relief.eyePlace.xyz - vWorld);
    if ((vKind == kPlant || vKind == kFoliage) && dot(n, view) < 0.0) n = normalize(n - 1.6 * dot(n, view) * view);
    float sky = clamp(vExtra.x, 0.0, 1.0), through = 0.0, wax = 0.0;
    vec3 albedo;

    float burnt = 0.0;
#ifndef MODELS
    ivec2 spot = ivec2(floor((vWorld.xy - relief.scorchGrid.xy) * relief.scorchGrid.zw));
    if (relief.extent.y > 0.0 && all(greaterThanEqual(spot, ivec2(0))) && spot.x < 8 && spot.y < 7) {
        uvec4 two = relief.scorchCells[(spot.y * 8 + spot.x) >> 1];
        uvec2 reached = (spot.x & 1) == 0 ? two.xy : two.zw;
        while ((reached.x | reached.y) != 0u) { // (only the places that reach this one: a long match leaves four dozen)
            int i = reached.x != 0u ? findLSB(reached.x) : 32 + findLSB(reached.y);
            if (reached.x != 0u) reached.x &= reached.x - 1u; else reached.y &= reached.y - 1u;
            vec4 s = relief.scorched[i];
            burnt = max(burnt, s.w * (1.0 - smoothstep(0.45, 1.1, length(vWorld.xy - s.xy) / max(s.z, 0.01))));
        }
    }
#endif

#ifdef MODELS
    float gloss = vKind == kGloss || vKind == kImage ? 1.0 : 0.0, metal = vKind == kMetal ? 1.0 : 0.0, own = piece.more.x;
    float shown = piece.tint.a;
    if (vKind == kImage) {
        vec2 at = (vec2(vColor.r * 65280.0 + vColor.g * 255.0, vColor.b * 65280.0 + vColor.a * 255.0) / 65535.0) * piece.cell.zw;
        at = clamp(at, piece.more.zw, max(piece.cell.zw - piece.more.zw, piece.more.zw)); // (nothing of the cell beside it)
        vec4 c = texture(uImage, piece.cell.xy + at);
        albedo = c.rgb / max(c.a, 1e-3) * linear(vec3(vExtra.y));
        shown *= c.a;
    } else albedo = linear(vColor.rgb);
    albedo *= piece.tint.rgb;
    if (vKind == kFoliage) through = 0.45;
    if (vKind == kGlow) own += 1.0;
    // Edges of pictures and fading are laid over what was drawn before: models come in the order of the script
    if (shown < 0.02) discard;
    // What stands far out has its foot in the haze over the water. It fades by covering fewer samples, in a fine pattern:
    // blended, the stones behind its front would show through
    float out1 = relief.wet.w > 0.0 ? 0.0 : smoothstep(4.0, 14.0, -vWorld.z - relief.extent.x);
    float foot = mix(1.0, smoothstep(0.0, 2.6, vWorld.y - relief.heights.z), out1);
    float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    gl_SampleMask[0] = foot >= 1.0 ? ~0 : (1 << int(foot * float(kSamples) + grain)) - 1;
#else
    if (vKind == kRock) {
        albedo = rockAlbedo(vRest.xyz, vColor, vExtra, burnt, n, sky, wax);
    } else if (kSkins && vKind >= kSkin) {
        albedo = skinAlbedo(vRest.xyz, vKind, vColor, vExtra, burnt, n, sky, wax);
    } else {
        if (vKind == kPlant && burnt > 0.25 + 0.5 * vExtra.z) discard;
        albedo = linear(vColor.rgb);
        if (vKind == kPlant) {
            albedo *= 0.42 + 0.75 * vExtra.y; // (dark at the root)
            through = 0.55;
        } else if (vKind == kFoliage) through = 0.45;
    }
    float gloss = vKind == kGloss ? 1.0 : 0.0, metal = vKind == kMetal ? 1.0 : 0.0, own = vKind == kGlow ? 1.0 : 0.0;
    albedo *= 1.0 - 0.82 * burnt;
#endif

    vec3 l = relief.sunDirection.xyz;
    float facing = dot(n, l);
    float lit = facing > -0.35 || through > 0.0 ? sunlight(vWorld, n) : 0.0;
#ifndef MODELS
    if (kSkins && kShadows == 0) lit *= 1.0 - 0.75 * vRest.w; // (nothing throws a shadow into a room then, yet it is darker in there)
#endif
    // A little wrapped around, so round shapes stay soft
    float direct = max(facing + 0.18, 0.0) / 1.18;
    vec3 light = relief.sunColor.rgb * direct * lit;
    light += relief.sunColor.rgb * vec3(1.0, 1.05, 0.55) * (through * max(-facing, 0.0) * lit * 0.55);
    vec3 around = mix(relief.groundColor.rgb, relief.skyColor.rgb, 0.5 + 0.5 * n.y) + relief.skyColor.rgb * 0.25 * max(n.z, 0.0);
    // Where stones meet, under a root, at the foot of a crate: less light from all around, and a little less of the sun
    float open = kShade ? openness() : 1.0;
    if (kShade) {
        open *= open;
        light *= mix(0.60, 1.0, open);
        around *= mix(vec3(open), vec3(1.0), vec3(0.10, 0.13, 0.24)); // (what is left in the joints is blue)
    }
#ifndef MODELS
    // Indoors the light of the sky comes in through the windows only; what is left far from them has a color of its own
    if (kSkins) {
        around *= 1.0 - vRest.w * relief.indoors.w;
        light += relief.indoors.rgb * ((0.4 + 0.6 * relief.sunDirection.w) * vRest.w * (0.75 + 0.25 * n.y) * (0.35 + 0.65 * open));
    }
#endif
    light += around * (0.30 + 0.70 * sky);
#ifndef MODELS
    if (vKind == kRock || vKind >= kSkin) { // painted light: warm where it falls, cool and deep where it does not
        float shade = 1.0 - clamp(direct * lit * 1.3, 0.0, 1.0), under = smoothstep(0.15, -0.75, n.y);
        vec3 warm = kDetail > 1 ? vec3(1.19, 1.07, 0.92) : vec3(1.10, 1.04, 0.95), cool = kDetail > 1 ? vec3(0.70, 0.79, 1.06) : vec3(0.76, 0.83, 1.06);
        if (kSkins) cool = mix(cool, vec3(0.96, 0.88, 0.80), 0.85 * vRest.w); // (not in a room)
        light *= mix(warm, cool, shade) * (1.0 - 0.28 * under);
    }
#endif
    light *= relief.rock.w; // (brightness: of sun and sky, not of the lamps)
    ivec2 cell = ivec2(floor((vWorld.xy - relief.lampGrid.xy) * relief.lampGrid.zw));
    uvec2 near = uvec2(0);
    if (relief.extent.z > 0.0 && all(greaterThanEqual(cell, ivec2(0))) && cell.x < 24 && cell.y < 14) {
        uvec4 two = relief.lampCells[(cell.y * 24 + cell.x) >> 1];
        near = (cell.x & 1) == 0 ? two.xy : two.zw;
    }
    while ((near.x | near.y) != 0u) { // (only the lamps that reach this place: a castle has three dozen)
        int i = near.x != 0u ? findLSB(near.x) : 32 + findLSB(near.y);
        if (near.x != 0u) near.x &= near.x - 1u; else near.y &= near.y - 1u;
        vec2 half1 = lampHalf(i), from = vWorld.xy - relief.lampPlace[i].xy;
        float long2 = dot(half1, half1), t = long2 > 0.0 ? clamp(dot(from, half1) / long2, -1.0, 1.0) : 0.0; // nearest of a tube
        vec3 to = vec3(relief.lampPlace[i].xy + half1 * t, 0.9) - vWorld;
        if (kWalled && relief.lampColor[i].w > 0.0) to.z *= 0.5; // (in a room it hangs nearer to the wall behind)
        float reach = length(to) / max(relief.lampPlace[i].z, 0.01);
        if (reach >= 1.0) continue;
        float fall = (1.0 - reach) * (1.0 - reach);
        if (kWalled && relief.lampColor[i].w > 0.0) { // (walls and floors catch it: they shine themselves, what lies behind stays dark)
            float way;
            int   a, b;
            if (long2 > 0.0) {
                way = (t * 0.5 + 0.5) * 31.0;
                int side = half1.x * from.y - half1.y * from.x >= 0.0 ? 0 : 32;
                a = side + min(int(way), 31), b = side + min(int(way) + 1, 31);
            } else {
                way = (atan(-to.y, -to.x) * 0.15915494 + 0.5) * 64.0;
                a = int(way) & 63, b = (a + 1) & 63;
            }
            float end = mix(lampWay(i, a), lampWay(i, b), fract(way));
            fall *= 1.0 - smoothstep(end + 0.25, end + 1.25, length(to.xy));
        }
        light += relief.lampColor[i].rgb * (relief.lampPlace[i].w * fall * 1.6 * (0.25 + 0.75 * max(dot(n, normalize(to)), 0.0)));
    }
#ifndef MODELS
    // A body is brightest at its top and grows heavier towards the water: that ties its many stones together
    light *= mix(0.66, 1.06, smoothstep(0.0, 13.0, vWorld.y - relief.heights.z));
#endif
    vec3 color = albedo * light;
    if (gloss + metal > 0.0) { // lacquer and polished metal: the sky in it, a clear highlight, a rim that stands out
        vec3 r = reflect(-view, n), half1 = normalize(l + view);
        float edge = pow(clamp(1.0 - max(dot(n, view), 0.0), 0.0, 1.0), 4.0);
        vec3 seen = mirrored(r) * (0.35 + 0.65 * sky);
        float spot = smoothstep(0.955, 0.985, dot(n, half1)) * lit * step(0.0, facing);
        color = mix(color, albedo * (light * 0.35 + seen * 1.7), metal);
        color += seen * gloss * (0.045 + 0.55 * edge) + mix(vec3(1.0), albedo, metal) * relief.sunColor.rgb * spot * (0.30 + 0.35 * metal);
    }
    color += albedo * own * 1.6;
#ifndef MODELS
    if (kCraft) color += gGlow * (1.0 - burnt);
#endif
    // Gloss of wet rock, and a rim of sky light on what turns away
    vec3 h = normalize(l + view);
    color += relief.sunColor.rgb * lit * wax * pow(max(dot(n, h), 0.0), 40.0) * 0.5;
    float graze = pow(clamp(1.0 - dot(n, view), 0.0, 1.0), 3.0);
    color += relief.skyColor.rgb * graze * (0.05 + 0.12 * wax + 0.40 * gloss) * sky; // (a dark ball in front of dark rock)
    // A low sun draws a bright seam around what stands against it
    float low = 1.0 - abs(2.0 * relief.sunDirection.w - 1.0);
    color += relief.sunColor.rgb * graze * low * 0.16 * lit * smoothstep(-0.35, 0.35, facing) * sky;
#ifndef MODELS
    // Of walls and floors only what stands in the plane is ground to stand on: the back of a floor and the wall behind step back
    if (kSkins && vKind >= kSkin) {
        // (by night the lamps hang at the wall behind, so the plane needs more to stay the brighter one)
        float back = smoothstep(0.25, 1.6, -vWorld.z), dusk = 1.0 - relief.sunDirection.w;
        color *= mix(vec3(1.0), mix(vec3(1.10 + 0.45 * dusk), vec3(0.47, 0.53, 0.63) * (1.0 - 0.28 * dusk), back), relief.shape.z);
    }
#endif
    // The air: what lies far behind the plane is a little paler
    float behind = clamp(-vWorld.z / max(relief.extent.x, 0.1), 0.0, 1.0);
    float thick = relief.haze.w * behind * behind;
    if (kSkins) thick *= 1.0 - 0.9 * max(vRest.w, vKind >= kSkin && (vKind & 8) != 0 ? 0.7 : 0.0); // (not in a room)
    color = mix(color, relief.haze.rgb, thick);
    // ... and what stands far out, a ship or a rock in the sea, fades into the distance
    color = mix(color, relief.haze.rgb, 0.82 * (1.0 - exp(-max(-vWorld.z - relief.extent.x - 4.0, 0.0) / 90.0)));
#ifdef MODELS
    if (relief.wet.w > 0.0) { // a scene that stands in water: foam laps around it, below it everything fades out
        float over = vWorld.y - relief.heights.z, t = relief.skyColor.w;
        float lap = 0.5 + 0.5 * sin(1.3 * t + 1.9 * vWorld.x + 2.7 * vWorld.z + 1.6 * sin(0.9 * vWorld.x - 0.5 * t));
        float rim = relief.wet.w * (0.05 + 0.13 * lap);
        float foam = 1.0 - smoothstep(0.55 * rim, rim, abs(over + 0.02 * relief.wet.w));
        color = mix(color, (relief.sunColor.rgb * 0.30 + relief.skyColor.rgb * 0.75) * relief.rock.w, 0.85 * foam);
        color *= mix(vec3(1.0), vec3(0.55, 0.85, 0.90), smoothstep(0.0, 0.35 * relief.wet.w, -over));
        shown *= 1.0 - smoothstep(0.0, relief.wet.w, -over);
    }
#endif
    color = max(mix(vec3(dot(color, vec3(0.2126, 0.7152, 0.0722))), color, relief.cover.w), 0.0); // saturation
    // Bright places roll off instead of clipping
    color = color * (1.0 + color * 0.10) / (1.0 + color * 0.32);
#ifdef MODELS
    shown = clamp(shown, 0.0, 1.0);
    outColor = vec4(clamp(color, 0.0, 1.0) * shown, shown);
#else
    outColor = vec4(clamp(color, 0.0, 1.0), 1.0);
#endif
}
