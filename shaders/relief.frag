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
layout(location = 5) in vec3 vRest;

layout(set = 0, binding = 1) uniform sampler2DShadow uShadow;
layout(set = 0, binding = 2) uniform sampler3D uNoise; // reliefNoise of ReliefData.h, repeating

#ifdef MODELS
layout(set = 1, binding = 0) uniform sampler2D uImage; // colors multiplied by their alpha
#endif

layout(location = 0) out vec4 outColor;

const int kRock = 0, kPlant = 1, kModel = 2, kFoliage = 3, kGloss = 4, kMetal = 5, kGlow = 6, kImage = 7;

#include "reliefrock.glsl"

float sunlight(vec3 p, vec3 n) {
    vec4 s = relief.shadow * vec4(p + n * relief.sunColor.w * 1.6, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.002))) || any(greaterThan(uv, vec2(0.998))) || s.z > 1.0) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(uShadow, 0));
    // A few soft lookups turned per pixel of the picture: a wide edge without bands
    const int taps = kDetail == 0 ? 3 : kDetail == 1 ? 5 : 12;
    float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    float lit = 0.0;
    for (int i = 0; i < taps; ++i) {
        float r = sqrt((float(i) + 0.5) / float(taps)) * 2.4, a = float(i) * 2.399963 + turn;
        lit += texture(uShadow, vec3(uv + vec2(cos(a), sin(a)) * r * texel, s.z - 0.0008));
    }
    return lit / float(taps);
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
    if (shown < 0.02) discard;
    // What stands far out has its foot in the haze over the water. It fades by covering fewer samples, in a fine pattern:
    // blended, the stones behind its front would show through
    float out1 = smoothstep(4.0, 14.0, -vWorld.z - relief.extent.x);
    float foot = mix(1.0, smoothstep(0.0, 2.6, vWorld.y - relief.heights.z), out1);
    float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    gl_SampleMask[0] = foot >= 1.0 ? ~0 : (1 << int(foot * 4.0 + grain)) - 1;
#else
    if (vKind == kRock) {
        albedo = rockAlbedo(vRest, vColor, vExtra, burnt, n, sky, wax);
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
#ifndef MODELS
    if (vKind == kRock) { // painted light: warm where it falls, cool and deep where it does not
        float shade = 1.0 - clamp(direct * lit * 1.3, 0.0, 1.0), under = smoothstep(0.15, -0.75, n.y);
        light *= mix(vec3(1.10, 1.04, 0.95), vec3(0.76, 0.83, 1.06), shade) * (1.0 - 0.28 * under);
    }
#endif
    light *= relief.rock.w; // (brightness: of sun and sky, not of the lamps)
    for (int i = 0; i < int(relief.extent.z); ++i) {
        vec3 to = vec3(relief.lampPlace[i].xy, 0.9) - vWorld;
        float reach = length(to) / max(relief.lampPlace[i].z, 0.01);
        if (reach >= 1.0) continue;
        float fall = (1.0 - reach) * (1.0 - reach);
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
    // Gloss of wet rock, and a rim of sky light on what turns away
    vec3 h = normalize(l + view);
    color += relief.sunColor.rgb * lit * wax * pow(max(dot(n, h), 0.0), 40.0) * 0.5;
    float graze = pow(clamp(1.0 - dot(n, view), 0.0, 1.0), 3.0);
    color += relief.skyColor.rgb * graze * (0.05 + 0.12 * wax + 0.40 * gloss) * sky; // (a dark ball in front of dark rock)
    // A low sun draws a bright seam around what stands against it
    float low = 1.0 - abs(2.0 * relief.sunDirection.w - 1.0);
    color += relief.sunColor.rgb * graze * low * 0.16 * lit * smoothstep(-0.35, 0.35, facing) * sky;
    // The air: what lies far behind the plane is a little paler
    float behind = clamp(-vWorld.z / max(relief.extent.x, 0.1), 0.0, 1.0);
    color = mix(color, relief.haze.rgb, relief.haze.w * behind * behind);
    // ... and what stands far out, a ship or a rock in the sea, fades into the distance
    color = mix(color, relief.haze.rgb, 0.82 * (1.0 - exp(-max(-vWorld.z - relief.extent.x - 4.0, 0.0) / 90.0)));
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
