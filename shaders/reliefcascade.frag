#version 450
#extension GL_GOOGLE_include_directive : require
#include "relief.glsl"
#include "reliefcascade.glsl"

// Falling water in a ground in depth: glassy where it leaves the rock, then drawn out into strands of foam that run with it,
// torn open between them; at its foot foam and mist. Laid over everything drawn before, in linear light, colors multiplied by alpha
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec4 vPlace;
layout(location = 2) in vec3 vLamps;
layout(location = 3) in float vShown;

layout(set = 0, binding = 1) uniform sampler2DShadow uShadow;
layout(set = 0, binding = 2) uniform sampler3D uNoise;

layout(location = 0) out vec4 outColor;

layout(constant_id = 2) const int kLevels = 0x821; // as in relief.frag
const int kShadows = (kLevels >> 4) & 15;

// Smooth noise with a lattice spacing of 1: four independent values, 0..1 (as in reliefrock.glsl)
vec4 noises(vec3 p) {
    vec3 f = fract(p);
    return textureLod(uNoise, (floor(p) + f * f * (3.0 - 2.0 * f) + 0.5) / 64.0, 0.0);
}

const vec2 kSpread[6] = vec2[](vec2(1.0, 0.2), vec2(-0.9, 0.5), vec2(0.3, -1.0), vec2(-0.4, -0.3), vec2(0.2, 1.0), vec2(0.5, 0.1));
float sunlight(vec3 p) {
    vec4 s = relief.shadow * vec4(p, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5;
    if (kShadows == 0 || any(lessThan(uv, vec2(0.002))) || any(greaterThan(uv, vec2(0.998))) || s.z > 1.0) return 1.0;
    vec2 texel = 7.0 / vec2(textureSize(uShadow, 0)); // (water scatters: no sharp shadow lies on it, and none is black)
    float lit = 0.0;
    for (int i = 0; i < 6; ++i) lit += texture(uShadow, vec3(uv + kSpread[i] * texel, s.z - 0.0012));
    return 0.42 + 0.58 * lit / 6.0;
}

// Light that falls on water and foam, soft as on snow: n its side, through: what comes from behind
vec3 lit(vec3 albedo, vec3 n, float sun, float through) {
    float facing = dot(n, relief.sunDirection.xyz);
    vec3 light = relief.sunColor.rgb * (0.58 * max(facing + 0.35, 0.0) / 1.35 + through * max(-facing, 0.0)) * sun;
    light += mix(relief.groundColor.rgb, relief.skyColor.rgb, 0.68 + 0.32 * n.y) * 1.05 + relief.skyColor.rgb * 0.22;
    light = light * relief.rock.w + vLamps;
    return albedo * light;
}

vec4 sheet() {
    float across = vPlace.x, drop = vPlace.y, on = vPlace.z, above = vPlace.w;
    float x = across * FALL_WIDTH * 0.5 + FALL_SEED * 7.31, pixel = 1.0 / relief.place.z;
    float q = on - FALL_TIME * 0.62; // (the patterns run a little slower than the water: the eye reads the same, and it stays calm)
    // Broad veils, strands, fine threads - the last only as long as a pixel can hold them
    vec4 broad = noises(vec3(x * 0.85, q * 1.15, FALL_SEED + 0.05 * FALL_TIME));
    vec4 strand = noises(vec3(x * 2.7 + broad.y * 0.9, q * 1.7, FALL_SEED + 11.0));
    vec4 thread = noises(vec3(x * 7.5 + strand.y * 0.7, q * 2.4, FALL_SEED + 23.0));
    float fine = 1.0 - smoothstep(0.05, 0.14, pixel);
    float body = broad.x * 0.48 + strand.x * 0.52, threads = mix(0.5, thread.x, fine);

    // How far it has gone from glass to foam
    float white = smoothstep(0.2, 5.5, drop) * 0.62 + 0.30 * smoothstep(1.6, 0.0, above);
    float foam = smoothstep(0.66 - 0.48 * white, 0.84 - 0.40 * white, body * 0.80 + threads * 0.20);
    // The lip: where it bends over the edge the light lies on it, and first foam breaks out of the turn
    float bend = exp(-drop * 2.2);
    foam = max(foam, 0.55 * smoothstep(0.50, 0.72, strand.z) * smoothstep(0.05, 0.35, drop) * exp(-drop * 0.7));

    // Ragged at the sides, more the farther it has fallen; torn open between the strands
    float side = 1.0 - abs(across), fray = 0.12 + 0.34 * smoothstep(0.0, 9.0, drop);
    float edge = smoothstep(0.0, 0.14 + fray * 0.5, side - fray * (0.85 * broad.z + 0.35 * strand.w - 0.35));
    float torn = smoothstep(0.30, 0.62, body + 0.16 * (threads - 0.5) + 0.26 - 0.34 * smoothstep(1.0, 9.0, drop) + 0.5 * (FALL_FLOW - 1.0));
    float shown = edge * mix(0.40, 1.0, torn) * mix(0.80, 0.97, foam);
    // It comes out of the rock softly, and goes down in its own foam
    // (cut off from its spring it thins out upwards, strand by strand)
    float dry = step(0.05, FALL_TOP - FALL_BEGINS);
    shown *= smoothstep(-0.02, mix(0.22, 2.2, dry), FALL_BEGINS - vWorld.y + dry * (2.4 * (strand.x - 0.55) + 0.8 * (broad.x - 0.5)));
    shown *= smoothstep(-0.02, 0.35, above + 0.2 * (strand.x - 0.5));

    // Around what stands in it: it parts in a round bow, foams on top of it and closes again below
    if (FALL_GAP.z > 0.0) {
        vec2 d = (vWorld.xy - FALL_GAP.xy) / FALL_GAP.z;
        float below = max(-d.y, 0.0);
        d.y = d.y < 0.0 ? d.y * 0.34 : d.y;
        float r = length(d) + 0.10 * (strand.x - 0.5);
        shown *= mix(1.0, smoothstep(0.88, 1.28, r), 0.90);
        foam = max(foam, (1.0 - smoothstep(0.0, 0.34, abs(r - 1.22))) * exp(-below * 0.8));
    }

    vec3 n = normalize(vec3((strand.y - 0.5) * 1.1 + across * 0.45 + (threads - 0.5) * 0.35, 0.18 + 0.9 * bend, 1.0));
    float sun = sunlight(vWorld + vec3(0.0, 0.0, 0.25));
    // Glass: the deep color, the sky on its bend, darker folds between the strands
    vec3 glass = piece.tint.rgb * (0.55 + 0.75 * strand.x + 0.25 * broad.w);
    vec3 water = lit(glass, n, sun, 0.5) + relief.skyColor.rgb * relief.rock.w * (0.10 + 0.34 * bend);
    vec3 strands = lit(FALL_FOAM * (0.72 + 0.22 * smoothstep(0.25, 0.8, strand.x) + 0.14 * threads), n, sun, 0.35);
    // (in the light of a low sun or the moon the bend glints, softly)
    vec3 h = normalize(relief.sunDirection.xyz + normalize(relief.eyePlace.xyz - vWorld));
    water += relief.sunColor.rgb * (0.16 * sun * pow(max(dot(n, h), 0.0), 18.0) * (1.0 - foam));
    return vec4(mix(water, strands, foam), shown * smoothstep(0.0, 0.25, FALL_FLOW));
}

vec4 spray() {
    vec2 at = vPlace.xy;
    bool mist = FALL_MIST > 0.5;
    float r = length(at);
    vec4 cloud = noises(vec3(at * (mist ? 1.5 : 1.9) + vPlace.w * 3.1, vPlace.w + vPlace.z * 1.3));
    float dense = cloud.x * 0.65 + cloud.y * 0.35;
    float soft = 1.0 - smoothstep(mist ? 0.05 : 0.25, 1.0, r + 0.55 * (0.5 - dense));
    vec3 n = normalize(vec3(at.x * 0.7 + cloud.z - 0.5, at.y * 0.8 + 0.25, 0.9));
    float sun = sunlight(vWorld + vec3(0.0, 0.0, 0.3));
    vec3 color = lit(FALL_FOAM * (mist ? 0.84 : 0.84 + 0.20 * dense), n, sun, 0.45);
    return vec4(color, soft * vShown * FALL_FLOW * (mist ? 0.24 : 0.95));
}

void main() {
    vec4 c = FALL_SPRAY > 0.5 ? spray() : sheet();
    c.a = clamp(c.a * piece.tint.a, 0.0, 1.0);
    if (c.a < 0.004) discard;
    vec3 color = mix(vec3(dot(c.rgb, vec3(0.2126, 0.7152, 0.0722))), c.rgb, relief.cover.w); // (saturation, as relief.frag)
    color = max(color, 0.0);
    color = color * (1.0 + color * 0.10) / (1.0 + color * 0.32);
    outColor = vec4(clamp(color, 0.0, 1.0) * c.a, c.a);
}
