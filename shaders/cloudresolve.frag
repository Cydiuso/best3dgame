#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Temporal upscaling of the clouds (src/renderer/passes/CloudRenderer.h): from the small image of the rays
// (clouds.frag, one pixel per 2x2 here) and the fine image of the last frame the fine image of this frame is made.
// The one pixel per 2x2 the ray aimed at this frame is mixed with its old value (smooths the noise of the steps); the
// other three take over the old value. The old value is read at the spot where the cloud was in the last frame (camera
// and wind since then), and clamped to the values of the surrounding rays – so nothing ghosts when something changes (a
// mountain moves in front, the camera turns fast).
// "Surrounding" only counts rays that ended at a similar depth as this pixel: at a mountain edge the rays ending at the
// slope see less cloud than the free sky next to them (otherwise there would be a bright fringe there).
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;
layout(set = 2, binding = 3) uniform sampler2D uHistory; // fine image of the last frame
layout(set = 2, binding = 4) uniform sampler2D uMarch;   // result of the rays (small)

#include "cloudshared.glsl"

const float kNewWeight = 0.15; // share of the new ray (every pixel gets one every four frames): averages ~12

// Distance with which the old value is searched: entry into the cloud layer (the visible clouds mostly lie soon behind
// it). Turning the camera does not depend on it, only moving – and the clouds are far away.
float reprojectDistance(vec3 cam, vec3 dir) {
    if (cam.y > kCloudBottom && cam.y < kCloudTop) return 800.0;
    float plane = cam.y < kCloudBottom ? kCloudBottom : kCloudTop;
    float t = (plane - cam.y) / dir.y;
    return t > 0.0 ? min(t + 400.0, 30000.0) : 2000.0;
}

// Read the old image sharply (Catmull-Rom over 9 bilinear accesses): the clouds move a bit with the wind every frame,
// read bilinearly they would blur over time
vec4 sampleSharp(sampler2D tex, vec2 uv) {
    vec2 size = vec2(textureSize(tex, 0));
    vec2 pos = uv * size;
    vec2 p1 = floor(pos - 0.5) + 0.5;
    vec2 f = pos - p1;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 t0 = (p1 - 1.0) / size, t3 = (p1 + 2.0) / size, t12 = (p1 + w2 / w12) / size;
    vec4 c = textureLod(tex, vec2(t0.x, t0.y), 0.0) * w0.x * w0.y + textureLod(tex, vec2(t12.x, t0.y), 0.0) * w12.x * w0.y
           + textureLod(tex, vec2(t3.x, t0.y), 0.0) * w3.x * w0.y + textureLod(tex, vec2(t0.x, t12.y), 0.0) * w0.x * w12.y
           + textureLod(tex, vec2(t12.x, t12.y), 0.0) * w12.x * w12.y + textureLod(tex, vec2(t3.x, t12.y), 0.0) * w3.x * w12.y
           + textureLod(tex, vec2(t0.x, t3.y), 0.0) * w0.x * w3.y + textureLod(tex, vec2(t12.x, t3.y), 0.0) * w12.x * w3.y
           + textureLod(tex, vec2(t3.x, t3.y), 0.0) * w3.x * w3.y;
    return max(c, vec4(0.0));
}

float linearDepth(float depth) { // reversed-Z, like water.frag (0 = sky -> far plane)
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (depth * (f - n) + n);
}

void main() {
    ivec2 fine = ivec2(gl_FragCoord.xy);
    ivec2 coarse = fine >> 1;
    ivec2 marchSize = textureSize(uMarch, 0);
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(vFarPoint - cam);
    // Something nearer than the clouds in front (tree, slope): no cloud, and take over nothing from the last frame –
    // otherwise clouds would move across the tree while moving
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    float here = linearDepth(depth);
    if (cloudsHidden(depth, here, cam, dir, vForward)) {
        outColor = vec4(0.0, 0.0, 0.0, kCloudHidden);
        return;
    }

    // The surrounding rays (3x3 in the small image), as far as they ended at a similar depth and nothing stood in
    // front:
    // - "upscaled": smoothly enlarged value for this pixel (weights like bilinear)
    // - mean ± 1.25 standard deviations of the neighbors: the new ray and the old value are clamped to that.
    //   (Not min/max: single noisy rays would stretch the range differently every frame, the old image would flicker
    //   along. And single outliers – a ray missed a thin spot or hit differently than all neighbors – would stay as
    //   dark or bright spots.)
    vec2 inCoarse = (vec2(fine & 1) + 0.5) * 0.5; // center of this pixel in the small pixel, 0..1
    vec4 fresh = vec4(0.0), upscaled = vec4(0.0), sum = vec4(0.0), sumSq = vec4(0.0);
    float upWeight = 0.0, count = 0.0;
    bool freshValid = false;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            ivec2 at = clamp(coarse + ivec2(x, y), ivec2(0), marchSize - 1);
            vec4 c = texelFetch(uMarch, at, 0);
            if (c.a > 1.001) continue; // something stood in front of the cloud layer there (kCloudHidden)
            float there = linearDepth(textureLod(uSceneDepth, (vec2(at) + 0.5) / vec2(marchSize), 0.0).r);
            if (abs(here - there) > 0.25 * min(here, there)) continue; // ended elsewhere (slope against sky)
            vec2 d = abs(vec2(x, y) + 0.5 - inCoarse);
            float w = max(0.0, 1.0 - d.x) * max(0.0, 1.0 - d.y);
            upscaled += w * c;
            upWeight += w;
            if (x == 0 && y == 0) {
                fresh = c;
                freshValid = true;
            } else {
                sum += c;
                sumSq += c * c;
                count += 1.0;
            }
        }
    if (count == 0.0) { // no comparable neighbor (narrow gap between branches): only the own ray, if present
        outColor = freshValid ? fresh : vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec4 mean = sum / count;
    vec4 spread = sqrt(max(sumSq / count - mean * mean, vec4(0.0))) * 1.25 + 0.01;
    vec4 lo = mean - spread, hi = mean + spread;
    if (freshValid) fresh = clamp(fresh, lo, hi);
    upscaled = upWeight > 0.05 ? upscaled / upWeight : mean;

    bool valid = light.cloudHistory.y > 0.5;
    vec4 history = vec4(0.0);
    float motion = 0.0; // how far the spot has moved in the image since the last frame (fine pixels)
    if (valid) {
        // The clouds have moved with the wind since then: the same part of the cloud was offset by the displacement
        // back then
        vec3 p = cam + dir * reprojectDistance(cam, dir) + vec3(light.cloudHistory.z, 0.0, light.cloudHistory.w);
        vec4 clip = light.cloudPrevViewProj * vec4(p, 1.0);
        vec2 uv = clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;
        valid = clip.w > 0.0 && all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)));
        motion = length((uv - vUV) * vec2(textureSize(uHistory, 0)));
        if (valid) {
            history = sampleSharp(uHistory, uv);
            // In the last frame something stood in front here (or right next to it): the old image knows nothing about
            // the cloud.
            // Even a transmittance just above 1 means a marked pixel has flowed in.
            valid = history.a <= 1.001;
            history = clamp(history, lo, hi);
        }
    }

    // If the image moves (camera turns, walks), the old image is read shifted every frame and gets softer; then the new
    // counts more – somewhat more restless, but sharp. Standing still it stays calm.
    float moving = smoothstep(0.2, 2.5, motion);
    bool marched = freshValid && all(equal(vec2(fine & 1), cloudSubPixel())); // the ray aimed at this pixel
    if (marched)
        outColor = valid ? mix(history, fresh, mix(kNewWeight, 0.7, moving)) : fresh;
    else
        outColor = valid ? mix(history, upscaled, 0.6 * moving) : upscaled; // without an old value: smoothly enlarged
    outColor = clamp(outColor, vec4(0.0), vec4(vec3(1e4), 1.0)); // transmittance > 1 brightened the image
}
