#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Volumetric clouds (src/renderer/passes/CloudRenderer.h): per pixel of the small cloud image one ray through the cloud
// layer. Output: rgb = light of the clouds (already multiplied by their opacity), a = transmittance.
// Every frame the ray aims at a different one of the four pixels of the fine image (cloudresolve.frag upscales).
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;
#include "cloudshared.glsl"

const float kSigma = 0.05;       // extinction per meter at full density along the view (sharp edges)
const float kLightSigma = 0.028; // the same for the light paths: light penetrates farther than the view (multiple scattering)
const int   kMaxSteps = 160;     // at most this many steps per ray (coarse and fine together)
// Depending on the setting "Wolken" (FrameLight.cloudQuality): x = at most this many full samples (with light path) per
// ray, y = steps of the light path, z = factor on the fine step size

float viewDepth(float d) { // reversed-Z, like water.frag
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    // Which of the four fine pixels is due this frame (cloudresolve.frag uses the same order); offset in pixels of this
    // image: ±1/4
    vec2 shift = (cloudSubPixel() - 0.5) * 0.5;
    vec3 farPoint = vFarPoint + dFdx(vFarPoint) * shift.x + dFdy(vFarPoint) * shift.y;
    vec2 uv = vUV + vec2(dFdx(vUV).x, dFdy(vUV).y) * shift;
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(farPoint - cam);
    // Width of a pixel of this image as an angle (radians): how fine details may still be without flickering
    float pixelAngle = length(dFdx(vFarPoint)) / length(vFarPoint - cam);

    // Where does the ray end? At the terrain (depth of the scene) or never (sky)
    float depth = textureLod(uSceneDepth, uv, 0.0).r;
    float maxT = depth > 0.0 ? viewDepth(depth) / max(dot(dir, vForward), 0.05) : 1e9;

    // Section of the ray in the cloud layer
    float t0, t1;
    if (abs(dir.y) < 1e-4) {
        bool inside = cam.y > kCloudBottom && cam.y < kCloudTop;
        t0 = 0.0;
        t1 = inside ? 30000.0 : -1.0;
    } else {
        float ta = (kCloudBottom - cam.y) / dir.y, tb = (kCloudTop - cam.y) / dir.y;
        t0 = max(min(ta, tb), 0.0);
        t1 = max(ta, tb);
    }
    // Terrain or tree in front of the layer: mark it (see kCloudHidden)
    bool hidden = depth > 0.0 && (t1 <= t0 || maxT <= t0);
    t1 = min(t1, min(maxT, 40000.0));
    if (light.clouds.x <= 0.01 || t1 <= t0) {
        outColor = vec4(0.0, 0.0, 0.0, hidden ? kCloudHidden : 1.0); // no clouds possible
        return;
    }

    // Step size (Nubis: "adaptive"): coarse through empty sky, only checking the profile; if the ray hits a cloud, one
    // coarse step back and on finely – so finely that the small puffs do not blur (coarser with the distance, they are
    // also smaller in the image there; likewise deep in the cloud, little can be seen there).
    // After a few empty fine steps coarse again. The coarse step stays small enough that it does not sometimes hit and
    // sometimes skip thin cloud parts depending on the offset (otherwise they flicker).
    float len = t1 - t0;
    float coarse = clamp(len / 48.0, 60.0, 200.0);
    int maxSamples = int(light.cloudQuality.x), lightSteps = int(light.cloudQuality.y);
    float fineScale = light.cloudQuality.z;
    // Offset of the steps: spatially scattered (interleaved gradient noise) and different every four frames (golden
    // ratio) – this way many layers of the steps average out during upscaling
    vec2 px = gl_FragCoord.xy;
    float jitter = fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715))) + floor(light.cloudHistory.x / 4.0) * 0.618034);
    // A prescribed sunset tint follows the solar disc even after the moon becomes
    // the key light on the ground. Avoid a sudden reversal of the lit cloud rims.
    vec3 l = light.cloudScattering.w > 0.0 ? light.sunDisc.xyz : scene.sunDir.xyz;
    // Scattering: strongly forwards (edges glow against the sun) plus a share backwards (side towards the sun bright)
    float mu = dot(dir, l);
    // Two lobes mixed (like Nubis): the narrow one in front gives the silver lining
    float phase = mix(henyeyGreenstein(mu, -0.15), henyeyGreenstein(mu, 0.8), 0.15);

    float transmit = 1.0;
    vec3 light3 = vec3(0.0), lastLit = vec3(0.0);
    float t = t0 + jitter * coarse;
    int fineLeft = 0;  // > 0: in fine mode, this many empty fine steps left before it goes on coarsely again
    int samples = 0;
    bool budgetLeft = true;
    for (int i = 0; i < kMaxSteps && t < t1; ++i) {
        if (samples >= maxSamples) {
            budgetLeft = false;
            break;
        }
        vec3 p = cam + dir * t;
        float fine = clamp(t * 0.006, 12.0, 80.0) * fineScale * (1.0 + 0.04 * float(samples));
        float weather = cloudWeather(p.xz);
        if (fineLeft == 0) {
            // coarse: only check whether there is cloud here
            if (weather >= 0.02 && cloudDensity(p, weather, -1.0).x > 0.0) {
                // Stay fine until the found spot is surely reached – otherwise it would go on coarsely before it again,
                // the edge would be found again, and the ray would never advance (transparent speckles in the cloud)
                fineLeft = 4 + int(ceil(min(coarse, t - t0) / fine));
                t = max(t - coarse, t0) + jitter * fine;
            } else {
                t += coarse;
            }
            continue;
        }
        t += fine;
        vec2 cloud = weather < 0.02 ? vec2(0.0) : cloudDensity(p, weather, t * pixelAngle);
        float d = cloud.y, profile = cloud.x;
        if (d <= 0.001) {
            if (profile <= 0.0) fineLeft--;
            continue;
        }
        fineLeft = max(fineLeft, 4);
        ++samples;
        float h = clamp((p.y - kCloudBottom) / (kCloudTop - kCloudBottom), 0.0, 1.0);

        // Direct light: a few steps towards the sun, ever longer (up to ~800 m) – how much cloud lies in between?
        // The first two (up to ~20 m) with the eroded density instead of the coarse shape: this way the puffs shadow
        // each other – the side towards the sun glows, the next cluster behind lies in shadow. Without this the inside
        // is evenly shaded and the cloud looks soft and massive instead of sculpted
        float toward = 0.0, spread = 5.0 / float(lightSteps);
        for (int j = 0; j < lightSteps; ++j) {
            float s = (float(j) + 0.5) * spread;
            vec3 q = p + l * (40.0 * s * s);
            vec2 c = cloudDensity(q, cloudWeather(q.xz), j < 2 ? t * pixelAngle : -1.0);
            toward += (j < 2 ? c.y : c.x) * (80.0 * s * spread);
        }
        // Beer-Lambert, but loosened towards the sun and deep inside: there the light scatters many times and still
        // gets through – the cloud glows from inside (Nubis)
        float relax = mix(1.0, mix(0.85, 0.55, profile), smoothstep(0.5, 0.95, mu));
        float heavy = cloudHeaviness();
        float od = toward * kLightSigma * relax * mix(0.5, 1.0, heavy); // loose clouds: light gets in deeper
        // Multiple scattering approximated: already scattered light gets farther into the inside (weaker, softer)
        float sun = exp(-od) * phase + 0.3 * exp(-od * 0.25) * mix(phase, 1.0, 0.7) + 0.08 * exp(-od * 0.06);
        // The probability that light is scattered back to the eye grows towards the inside: thin edges are darker, gaps
        // between the puffs lighter (visible with the sun behind you)
        float inScatter = mix(1.0, mix(0.55, 1.0, sqrt(profile)), 0.5 + 0.5 * (1.0 - smoothstep(-0.6, 0.3, mu)));
        // Sky light: more outside than inside (inverted profile), occluded by cloud above
        float above = cloudDensity(p + vec3(0.0, 250.0, 0.0), weather, -1.0).x * 250.0
                    + cloudDensity(p + vec3(0.0, 700.0, 0.0), weather, -1.0).x * 450.0;
        float ambient = mix(0.35, 1.0, 1.0 - profile) * exp(-above * kLightSigma * 0.08);
        // Bottom side: the sunlight would have to go through the whole cloud above – darker than the short light path
        // suggests; it sees the ground instead of the sky (whose reflected light tints it slightly)
        float base = smoothstep(0.0, 0.3, h);
        vec3 skyLight = light.ambientSky.rgb * mix(0.4, 1.0, base) + light.ambientGround.rgb * (1.0 - base) * 0.5;
        // Dark bottom only with heavy clouds; fair-weather clouds are thin enough that light arrives at the bottom too
        // Fair-weather clouds radiantly white: sunlight in them less yellow, shadow sides brightened by the blue sky
        // (cool gray instead of brownish)
        vec3 sunTint = mix(kSunColor, vec3(dot(kSunColor, vec3(0.3, 0.45, 0.25))), 0.45 * (1.0 - heavy));
        vec3 lit = sunTint * (sun * inScatter * mix(mix(0.6, 0.35, heavy), 1.0, base) * 2.4)
                 + skyLight * ambient * mix(1.35, 0.9, heavy);

        if (light.cloudScattering.w > 0.0) {
            // Light scattered from the horizon grazes the bases. Dense cores retain the zenith tint.
            float grazing = 1.0 - smoothstep(0.0, 0.6, h);
            float facing = smoothstep(-0.65, 0.91, mu);
            // The eroded sun-facing surface has much more local contrast than the core.
            float rim = exp(-od * 1.4) * (1.0 - d);
            float relief = clamp(1.0 + 1.7 * (profile - d - 0.22), 0.45, 1.65);
            float scattering = sun * inScatter * smoothstep(0.01, 0.23, sun);
            vec3 direct = light.cloudScattering.rgb * (scattering + rim * 0.28)
                        * (0.55 + grazing) * mix(0.10, 1.14, facing) * relief;
            lit = direct + scene.zenithColor.rgb * (0.14 + ambient * 1.19);
        }
        float a = 1.0 - exp(-d * fine * kSigma);
        light3 += transmit * a * lit;
        transmit *= 1.0 - a;
        lastLit = lit;
        // Almost dense: count the rest as dense. Otherwise bright things behind (stars, moon) would shine through as
        // spots.
        if (transmit < 0.02) {
            light3 += transmit * lit;
            transmit = 0.0;
            break;
        }
    }
    // Samples or steps used up, but still in the middle of the cloud: the rest counts as dense and as bright as last.
    // Otherwise the ray would stay half transparent and the sky would shine through the cloud as speckles.
    if ((!budgetLeft || t < t1) && fineLeft > 0 && samples > 0 && transmit > 0.0) {
        light3 += transmit * lastLit;
        transmit = 0.0;
    }

    // Aerial perspective: distant clouds blur into the haze towards the horizon color
    float haze = fogAmount(cam + dir * min(mix(t0, t1, 0.3), 30000.0));
    if (light.cloudScattering.w > 0.0) haze *= 1.0 - smoothstep(0.045, 0.32, dir.y);
    light3 = mix(light3, fogColorToward(dir) * (1.0 - transmit), haze);
    outColor = vec4(gradePremultiplied(light3, 1.0 - transmit), transmit); // light3 is premultiplied
}
