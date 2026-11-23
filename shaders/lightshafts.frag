#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

// Compute the light shafts into the small image (src/renderer/passes/LightShaftRenderer.h). Output: strengths (times
// kSunColor), still without what depends on the depth of the single image pixel – lightshaftcomposite.frag adds that
// per pixel of the large image:
//   r   = screen-space shafts; there times "how much air lies in front of the surface"
//   gba = volumetric: share of sunlit air in the sections kVolumeSplit (0-8, 8-20, 20-50 m) times scattering; there
//   only the sections up to the surface count
// Why: one pixel of the small image covers 4x4 pixels. If its value depended on a single depth, it would jump between
// "near" and "far" at every trunk and branch at the slightest movement – the edges would flicker.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 4) uniform sampler3D uNoise;   // noise of the clouds (CloudRenderer), for sunThroughClouds
layout(set = 2, binding = 5) uniform sampler2D uSkyMask; // sunlit sky per small pixel (lightshaftmask.frag)
#include "cloudshared.glsl"

const int   kScreenSamples = 40;   // steps towards the sun in the picture
const float kScreenRange = 0.55;   // at most this far (share of the image height)
const float kVolumeRange = 50.0;   // m: light shafts arise over a few dozen meters; farther would only be haze
const vec4  kVolumeSplit = vec4(0.0, 8.0, 20.0, kVolumeRange); // m: borders of the sections (as in the blending)

// How much sunlit sky can be seen at uv (0..1): sky times transmittance of the clouds, averaged and bilinearly filtered
// (lightshaftmask.frag)
float skyLight(vec2 uv) { return textureLod(uSkyMask, uv, 0.0).r; }

// Screen space: walk from the pixel towards the sun in the picture and collect the sky light, stronger close to the
// sun. If a tree or a cloud lies in between, a part is missing – the shadow in the light is the shaft.
float screenShafts(vec2 sunUV, float aspect, float jitter) {
    vec2 delta = sunUV - vUV;
    vec2 deltaSquare = delta * vec2(aspect, 1.0); // distances in the picture without distortion by the aspect ratio
    float dist = length(deltaSquare);
    vec2 stepUV = delta * (min(dist, kScreenRange) / max(dist, 1e-4)) / float(kScreenSamples);
    float sum = 0.0;
    for (int i = 0; i < kScreenSamples; ++i) {
        vec2 uv = vUV + stepUV * (float(i) + jitter);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float toSun = length((sunUV - uv) * vec2(aspect, 1.0));
        sum += skyLight(uv) * exp(-toSun * 5.0); // sky close to the sun glows most
    }
    // Only where the way to the sun is short does that give shafts; farther away it fades
    return sum / float(kScreenSamples) * exp(-dist * 1.6);
}

// Volumetric: a ray through the air, per step "does this point see the sun?". Always the full kVolumeRange, without
// regard to the depth; result per section (kVolumeSplit) the share of sunlit air. The blending only takes what lies in
// front of the surface of the image pixel. Shafts between trunks, light through gaps in the crowns.
// Finer near, coarser far: the shafts are wider in the picture there.
vec3 volumeShafts(vec3 cam, vec3 dir, float jitter) {
#ifdef RAY_SHADOWS
    const int perPart[3] = int[3](5, 5, 6); // ray queries are expensive
#else
    const int perPart[3] = int[3](8, 8, 12);
#endif
    vec3 lit = vec3(0.0);
    for (int part = 0; part < 3; ++part) {
        float from = kVolumeSplit[part], dt = (kVolumeSplit[part + 1] - from) / float(perPart[part]);
        float sum = 0.0;
        for (int i = 0; i < perPart[part]; ++i) {
            vec3 p = cam + dir * (from + (float(i) + jitter) * dt);
            sum += sunVisibility(p, vec3(0.0, 1.0, 0.0), 0.05);
        }
        lit[part] = sum / float(perPart[part]);
    }
    return lit;
}

// Fixed offset of the steps per pixel (4x4 Bayer pattern, 0..1): lightshaftblur.frag averages exactly over it, then
// neither grain nor stripes remain. Fixed instead of changing, otherwise it would flicker (the shafts have no temporal
// smoothing).
float bayerJitter(ivec2 p) {
    const float m[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (m[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}

// How much sun the clouds let through to the camera (0 = the sun is inside a cloud): a ray from the camera to the sun
// through the cloud layer, with the same shape as the visible clouds (cloudDensity, without fine erosion). Without sun
// there are neither shafts in the picture nor shafts in the air.
// Formerly the cloud image at the position of the sun applied – but if a tree stood in front, the lookup fell back to
// the coarse weather map, and in the forest shafts glowed out of the crowns although the sun was behind a cloud.
// The same for every pixel (depends only on camera and sun); 32 steps, one 3D noise value each.
float sunThroughClouds(vec3 cam) {
    if (light.clouds.x <= 0.01) return 1.0;
    vec3 l = scene.sunDir.xyz;
    float sinElev = max(l.y, 0.03);
    float t0 = max((kCloudBottom - cam.y) / sinElev, 0.0);
    float t1 = min(max((kCloudTop - cam.y) / sinElev, 0.0), t0 + 30000.0); // low sun: long ways
    const int steps = 32;
    float dt = (t1 - t0) / float(steps);
    float depth = 0.0; // cloud crossed in m at full density
    for (int i = 0; i < steps; ++i) {
        vec3 p = cam + l * (t0 + (float(i) + 0.5) * dt);
        float weather = cloudWeather(p.xz);
        if (weather < 0.02) continue;
        depth += cloudDensity(p, weather, -1.0).x * dt;
    }
    // The erosion eats into the edges: there the visible cloud is thinner than the base shape. Hence weaker than when
    // looking into the cloud (kSigma = 0.05 per m) – at a thin edge the shafts stay, not from the inside.
    return exp(-depth * 0.012);
}

void main() {
    float strength = light.shafts.z;
    if (light.shafts.x < 0.5 || strength <= 0.001) {
        outColor = vec4(0.0);
        return;
    }
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 l = scene.sunDir.xyz;
    float sun = sunThroughClouds(cam) * strength;
    if (sun <= 0.003) {
        outColor = vec4(0.0);
        return;
    }
    vec3 dir = normalize(vFarPoint - cam);
    float mu = dot(dir, l);
    float jitter = bayerJitter(ivec2(gl_FragCoord.xy));

    vec4 result = vec4(0.0);
    // Sun in the picture (or just beside it, the shafts reach in)?
    vec4 sunClip = scene.viewProj * vec4(cam + l * 10000.0, 1.0);
    vec2 sunUV = sunClip.xy / max(sunClip.w, 1e-4) * 0.5 + 0.5;
    float facing = smoothstep(0.1, 0.6, dot(vForward, l));
    if (sunClip.w > 0.0 && facing > 0.0) {
        vec2 size = vec2(textureSize(uSceneDepth, 0));
        result.r = screenShafts(sunUV, size.x / size.y, jitter) * facing * 0.9;
    }
    if (light.shafts.x > 1.5) {
        // Forward scattering, narrow: strong towards the sun, hardly across it, nothing away from it (limited: directly
        // towards the sun the air would otherwise outshine). No base share: otherwise the air glows in every direction
        // and puts a milky veil over the whole image – it looks overexposed and flat
        float g = 0.6;
        float phase = min((1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5), 3.0) * 0.035;
        result.gba = volumeShafts(cam, dir, jitter) * phase;
    }
    outColor = result * sun;
}
