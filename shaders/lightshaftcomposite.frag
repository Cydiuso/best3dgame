#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Lays the small image of the light shafts onto the main image (added, src/renderer/passes/LightShaftRenderer.h). The
// small image is soft and does not depend on the depth; what depends on it is computed by this pixel with its own depth
// – so edges of branches and trunks stay sharp and calm, and no fringe glows behind a near branch.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 3) uniform sampler2D uShafts; // smoothed (lightshaftblur.frag): r screen space, gba volumetric per section
layout(set = 2, binding = 6) uniform sampler2D uSceneColor; // scene copy (HDR, before water and clouds)

const vec4 kVolumeSplit = vec4(0.0, 8.0, 20.0, 50.0); // m: sections of the light path, as in lightshafts.frag

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    vec4 shafts = textureLod(uShafts, vUV, 0.0);
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    vec3 dir = normalize(vFarPoint - scene.cameraPosTime.xyz);
    float distance = depth > 0.0 ? viewDepth(depth) / max(dot(dir, vForward), 0.05) : 1e9; // m along the view
    // Screen space: the light arises in the air between eye and surface – in front of a near tree there is hardly any
    // air, in front of the mountains and the sky a lot. Without this a bright veil would lie on every tree in front of
    // the sun.
    float airAmount = 1.0 - exp(-distance / 150.0);
    // Volumetric: lit air (m) in the sections in front of the surface; only what lies in front glows
    vec3 overlap = clamp(vec3(distance) - kVolumeSplit.xyz, vec3(0.0), kVolumeSplit.yzw - kVolumeSplit.xyz);
    float litMeters = dot(shafts.gba, overlap);
    // This is the share of lit air times the path length, where the path length only counts up to 30 m (dividing by at
    // least 30 m). Otherwise the short rays in the forest (the next trunk is close) would give hardly any light and the
    // open field a lot of haze – the other way round than you see it: in the dark forest the bright shafts stand out,
    // over the field only a trace
    float volume = litMeters / max(min(distance, kVolumeSplit.w), 30.0);
    // In front of open sky only a part: you hardly see shafts there (nothing casts shadows into it), only an even glow,
    // and around the sun the sky already has its halo (skyColor). In full that would give a white surface
    float sky = depth > 0.0 ? 1.0 : 0.6;
    vec3 light = kSunColor * (shafts.r * airAmount * sky + volume);
    // Effect like a screen blend ("screen": target + light * (1 - target)) – in front of the bright sky around the sun
    // a simple sum would otherwise run into white. But the image is HDR (the target can lie above 1, where screen would
    // darken): hence added, and the (1 - target) from the scene copy after the shoulder (as bright as the pixel looks
    // in the end)
    vec3 shown = shoulder(max(textureLod(uSceneColor, vUV, 0.0).rgb, 0.0));
    outColor = vec4((1.0 - exp(-gradeLinear(light))) * (1.0 - shown), 0.0);
}
