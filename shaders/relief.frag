#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"

// A ground of pixels in depth: rock (reliefrock.glsl), what grows over it, blades, leaves and models, in
// the light of the sun, the sky and the lamps. Linear light; the picture is laid over the layers behind it (reliefcopy)
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec3 vExtra;
layout(location = 4) flat in int vKind;

layout(set = 0, binding = 1) uniform sampler2DShadow uShadow;
layout(set = 0, binding = 2) uniform sampler3D uNoise; // reliefNoise of ReliefData.h, repeating

layout(location = 0) out vec4 outColor;

const int kRock = 0, kPlant = 1, kModel = 2, kFoliage = 3;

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

vec3 linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }

void main() {
    vec3 n = normalize(vNormal);
    vec3 view = normalize(vec3(relief.eye.xy, relief.place.w) - vWorld);
    if (vKind != kRock && vKind != kModel && dot(n, view) < 0.0) n = normalize(n - 1.6 * dot(n, view) * view);
    float sky = clamp(vExtra.x, 0.0, 1.0), through = 0.0, wax = 0.0;
    vec3 albedo;

    float burnt = 0.0;
    for (int i = 0; i < int(relief.extent.y); ++i) {
        vec4 s = relief.scorched[i];
        burnt = max(burnt, s.w * (1.0 - smoothstep(0.45, 1.1, length(vWorld.xy - s.xy) / max(s.z, 0.01))));
    }

    if (vKind == kRock) {
        albedo = rockAlbedo(vWorld, vColor, vExtra, burnt, n, sky, wax);
    } else {
        if (vKind == kPlant && burnt > 0.25 + 0.5 * vExtra.z) discard;
        albedo = linear(vColor.rgb);
        if (vKind == kPlant) {
            albedo *= 0.42 + 0.75 * vExtra.y; // (dark at the root)
            through = 0.55;
        } else if (vKind == kFoliage) through = 0.45;
    }
    albedo *= 1.0 - 0.82 * burnt;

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
    // Gloss of wet rock, and a rim of sky light on what turns away
    vec3 h = normalize(l + view);
    color += relief.sunColor.rgb * lit * wax * pow(max(dot(n, h), 0.0), 40.0) * 0.5;
    float graze = pow(clamp(1.0 - dot(n, view), 0.0, 1.0), 3.0);
    color += relief.skyColor.rgb * graze * (0.05 + 0.12 * wax) * sky;
    // The air: what lies far behind the plane is a little paler
    float behind = clamp(-vWorld.z / max(relief.extent.x, 0.1), 0.0, 1.0);
    color = mix(color, relief.haze.rgb, relief.haze.w * behind * behind);
    color = max(mix(vec3(dot(color, vec3(0.2126, 0.7152, 0.0722))), color, relief.cover.w), 0.0); // saturation
    // Bright places roll off instead of clipping
    color = color * (1.0 + color * 0.10) / (1.0 + color * 0.32);
    outColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
