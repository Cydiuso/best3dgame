#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"

// A ground of pixels in depth: rock of rounded plates with grooves, what grows over it, blades, leaves and models, in
// the light of the sun, the sky and the lamps. Linear light; the picture is laid over the layers behind it (reliefcopy).
// With MODELS for models placed by a screen rune: gloss, metal, pictures and see-through ones, but no rock
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec3 vExtra;
layout(location = 4) flat in int vKind;
layout(location = 5) in vec3 vRest;

layout(set = 0, binding = 1) uniform sampler2DShadow uShadow;
layout(set = 0, binding = 2) uniform sampler3D uNoise; // reliefNoise of ReliefData.h, repeating

#ifdef MODELS
layout(set = 1, binding = 0) uniform sampler2D uImage; // colors multiplied by their alpha
#endif

layout(location = 0) out vec4 outColor;

const int kRock = 0, kPlant = 1, kModel = 2, kFoliage = 3, kGloss = 4, kMetal = 5, kGlow = 6, kImage = 7;

// --- The same random numbers and plates as game/GroundRelief.cpp ---
uint mixed(uint h) {
    h = h * 747796405u + 2891336453u;
    h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;
    return (h >> 22) ^ h;
}
uint hashOf(ivec3 p) { return mixed(uint(p.x) * 73856093u ^ uint(p.y) * 19349663u ^ uint(p.z) * 83492791u); }

// Smooth noise with a lattice spacing of 1: four independent values, 0..1
vec4 noises(vec3 p) {
    vec3 f = fract(p);
    return textureLod(uNoise, (floor(p) + f * f * (3.0 - 2.0 * f) + 0.5) / 64.0, 0.0);
}
float noise3(vec3 p) { return noises(p).x; }

vec3 wandered(vec3 p, float width) {
    return p + (noises(p * (1.1 / width)).xyz - 0.5) * vec3(1.0, 0.7, 1.0) * (width * 0.9);
}

// x: distance to the next slab (1 = the width of one), y: a random number of the slab, z: how much further its face
// stands out than that of the next one; across: towards the next one
vec3 plateAt(vec3 p, float width, out vec3 across) {
    vec3 q = p / (width * vec3(1.25, 0.75, 1.1));
    ivec3 cell = ivec3(floor(q));
    float best = 1e9, second = 1e9;
    vec3 near = vec3(0), next = vec3(0);
    uint id = 0u, other = 0u;
    for (int k = -1; k <= 1; ++k)
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                ivec3 c = cell + ivec3(i, j, k);
                uint h = hashOf(c);
                vec3 r = vec3(c) + 0.1 + 0.8 * vec3(uvec3(h, h >> 10, h >> 20) & 1023u) / 1023.0 - q;
                float d = dot(r, r);
                if (d < best) {
                    second = best; next = near; other = id;
                    best = d; near = r; id = h;
                } else if (d < second) { second = d; next = r; other = h; }
            }
    across = (next - near) / max(length(next - near), 1e-4);
    return vec3(dot((near + next) * 0.5, across), float(id >> 5 & 1023u) / 1023.0,
                (float(id & 0xFFFFu) - float(other & 0xFFFFu)) / 65535.0);
}

float sunlight(vec3 p, vec3 n) {
    vec4 s = relief.shadow * vec4(p + n * relief.sunColor.w * 1.6, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.002))) || any(greaterThan(uv, vec2(0.998))) || s.z > 1.0) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(uShadow, 0));
    // Twelve soft lookups turned per pixel of the picture: a wide edge without bands
    float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    float lit = 0.0;
    for (int i = 0; i < 12; ++i) {
        float r = sqrt((float(i) + 0.5) / 12.0) * 2.6, a = float(i) * 2.399963 + turn;
        lit += texture(uShadow, vec3(uv + vec2(cos(a), sin(a)) * r * texel, s.z - 0.0008));
    }
    return lit / 12.0;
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
    for (int i = 0; i < int(relief.extent.y); ++i) {
        vec4 s = relief.scorched[i];
        burnt = max(burnt, s.w * (1.0 - smoothstep(0.45, 1.1, length(vWorld.xy - s.xy) / max(s.z, 0.01))));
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
    // What stands far out has its foot in the haze over the water
    float out1 = smoothstep(4.0, 14.0, -vWorld.z - relief.extent.x);
    shown *= mix(1.0, smoothstep(0.0, 2.6, vWorld.y - relief.heights.z), out1);
    if (shown < 0.02) discard;
#else
    if (vKind == kRock) {
        float span = length(fwidth(vRest)); // m per pixel: what is finer than that is left out
        vec3 across;
        vec3 plate = plateAt(wandered(vRest, relief.heights.w), relief.heights.w, across);
        // Broad stains and a fine grain
        float stain = noise3(vRest * vec3(0.7, 1.1, 0.7)), grain = noise3(vRest * vec3(4.0, 7.0, 4.0));
        float fine = mix(noise3(vRest * 17.0), 0.5, smoothstep(0.03, 0.10, span));
        float up = smoothstep(relief.heights.x, relief.heights.y, vRest.y + (stain - 0.5) * 5.0);
        albedo = mix(relief.rockLow.rgb, relief.rock.rgb, up);
        albedo *= 0.80 + 0.28 * plate.y + 0.22 * (stain - 0.5) + 0.20 * (grain - 0.5) + 0.12 * (fine - 0.5);
        // Where a slab stands out over the next one its edge is worn and pale, the lower one lies in the shade of it. Only
        // some of the seams are open cracks
        float soft = smoothstep(0.0, 1.6 * span / relief.heights.w, plate.x); // (no stairs where the two sides meet)
        float seam = (1.0 - smoothstep(0.0, 0.10, plate.x)) * soft;
        float worn = seam * smoothstep(0.05, 0.45, plate.z), under = (1.0 - smoothstep(0.0, 0.20, plate.x)) * smoothstep(0.05, 0.5, -plate.z) * soft;
        float crack = (1.0 - smoothstep(0.0, 0.028 + span * 0.4, plate.x)) * smoothstep(0.52, 0.66, stain);
        vec3 bend = across - n * dot(across, n);
        n = normalize(n + bend * worn * 0.55 + (noises(vRest * 3.1).yzw - 0.5) * 0.35);
        albedo *= 1.0 + 0.38 * worn;
        albedo = mix(albedo, relief.groove.rgb, max(under * 0.45, crack * 0.85));
        sky *= 1.0 - 0.45 * max(under, crack);
        // Moss and soil: over what lies open, thinning out at its rim in flecks
        float fleck = 0.55 * grain + 0.45 * noise3(vRest * 2.3);
        float grown = smoothstep(0.32, 0.62, vColor.r * 1.15 + (fleck - 0.5) * 0.55) * (1.0 - burnt);
        float moss = smoothstep(0.62, 0.78, stain + 0.35 * n.y - 0.1) * 0.5 * (1.0 - vColor.g) * (1.0 - burnt);
        vec3 green = mix(relief.coverDry.rgb, relief.cover.rgb, smoothstep(0.25, 0.7, fleck + 0.25 * vColor.b));
        albedo = mix(albedo, green, max(grown, moss));
        // Wet at the waterline
        float damp = 1.0 - smoothstep(0.2, 1.5 + 0.9 * stain, vRest.y - relief.heights.z);
        albedo = mix(albedo, albedo * relief.wet.rgb, damp);
        wax = damp * 0.5;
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
    // A little wrapped around, so round shapes stay soft
    float direct = max(facing + 0.18, 0.0) / 1.18;
    vec3 light = relief.sunColor.rgb * direct * lit;
    light += relief.sunColor.rgb * vec3(1.0, 1.05, 0.55) * (through * max(-facing, 0.0) * lit * 0.55);
    vec3 around = mix(relief.groundColor.rgb, relief.skyColor.rgb, 0.5 + 0.5 * n.y) + relief.skyColor.rgb * 0.25 * max(n.z, 0.0);
    light += around * (0.30 + 0.70 * sky);
    light *= relief.rock.w; // (brightness: of sun and sky, not of the lamps)
    for (int i = 0; i < int(relief.extent.z); ++i) {
        vec3 to = vec3(relief.lampPlace[i].xy, 0.9) - vWorld;
        float reach = length(to) / max(relief.lampPlace[i].z, 0.01);
        if (reach >= 1.0) continue;
        float fall = (1.0 - reach) * (1.0 - reach);
        light += relief.lampColor[i].rgb * (relief.lampPlace[i].w * fall * 1.6 * (0.25 + 0.75 * max(dot(n, normalize(to)), 0.0)));
    }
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
    // Gloss of wet rock, and a rim of sky light on what turns away
    vec3 h = normalize(l + view);
    color += relief.sunColor.rgb * lit * wax * pow(max(dot(n, h), 0.0), 40.0) * 0.5;
    float graze = pow(clamp(1.0 - dot(n, view), 0.0, 1.0), 3.0);
    color += relief.skyColor.rgb * graze * (0.05 + 0.12 * wax) * sky;
    // The air: what lies far behind the plane is a little paler
    float behind = clamp(-vWorld.z / max(relief.extent.x, 0.1), 0.0, 1.0);
    color = mix(color, relief.haze.rgb, relief.haze.w * behind * behind);
    // ... and what stands far out, a ship or a rock in the sea, fades into the distance
    color = mix(color, relief.haze.rgb, 0.88 * (1.0 - exp(-max(-vWorld.z - relief.extent.x - 4.0, 0.0) / 90.0)));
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
