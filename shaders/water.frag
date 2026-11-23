#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "waterwaves.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal; // xz = current (m/s, rivers only), y = height of the water level without waves (m)
layout(location = 2) in vec3 vColor; // r = water depth 0 (shore) .. 1 (deep), gb = position relative to the pond center (m)

layout(location = 3) in float vKeep; // < 0.5: the lake surface lies here (river mouth), discard the pixel; 1..2: turbulence
// Rivers (flow map along the course, Terrain::buildWaterMesh): x = distance along the center (m), y = across the center
// (m), z = speed (m/s, greatest in the middle), w = white water 0..1. Pond and lakes: 0
layout(location = 4) in vec4 vRiver;

layout(location = 0) out vec4 outColor;

// Copy of the opaque image (src/renderer/lighting/SceneCopy.h): the color is already finished (fog, grading), the depth
// is the value from the depth buffer (0 = near plane, 1 = far plane/sky)
layout(set = 2, binding = 0) uniform sampler2D uSceneColor;
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;
// Reflection probe (src/renderer/lighting/ReflectionProbe.h): all-round image from a point above the pond center –
// reflected wherever the screen-space reflection finds nothing (occluded, outside the picture). For every direction it
// knows color and depth of what was drawn there.
layout(set = 2, binding = 2) uniform samplerCube uProbe;
layout(set = 2, binding = 3) uniform ProbeData {
    vec4 centerRadius; // xyz = capture point (m), w = radius of the area around the pond (m)
    vec4 nearFar;      // x/y = near/far plane of the cube faces (m), z = level: 0 off, 1 probe only, 2 SSR + probe
} uProbeData;
layout(set = 2, binding = 4) uniform samplerCube uProbeDepth;
// Planar reflection (src/renderer/lighting/PlanarReflection.h): the scene from the camera mirrored at the water
// surface, half resolution, upside down. Valid if light.mirror.y = 1 (otherwise SSR + probe)
layout(set = 2, binding = 5) uniform sampler2D uPlanar;

// Reflection from the planar image for the ray dir from origin (on the water surface). On smooth water the ray mirrored
// at the surface lies on the extension of the view ray – the image at the own screen position.
// Waves tilt the ray: take a point a bit along the ray, mirror it at the surface and project it into the picture. The
// distance determines how strongly the waves shift the mirror image (shore and trees lie about this far away on
// average); exact would be the distance to the mirrored thing, but the image does not know that.
vec3 planarReflection(vec3 origin, vec3 dir) {
    const float kDistance = 8.0; // m
    vec3 p = origin + dir * kDistance;
    p.y = 2.0 * light.mirror.x - p.y;
    vec4 clip = scene.viewProj * vec4(p, 1.0);
    vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
    uv.y = 1.0 - uv.y; // the mirror camera stands upside down (see PlanarReflection.h)
    return textureLod(uPlanar, uv, 0.0).rgb;
}

// Distance (m) from the capture point to the surface the probe sees in direction d (sky: very far)
float probeDistance(vec3 d) {
    float z = textureLod(uProbeDepth, d, 0.0).r;
    if (z <= 0.0) return 1e6; // reversed-Z: 0 = nothing hit (sky)
    float n = uProbeData.nearFar.x, f = uProbeData.nearFar.y;
    float alongAxis = n * f / (z * (f - n) + n); // depth along the view axis of the cube face
    // The face is chosen by the largest component; the distance along d is correspondingly longer
    return alongAxis * length(d) / max(abs(d.x), max(abs(d.y), abs(d.z)));
}

// Reflection from the probe for a ray that starts at origin. The probe sees everything from the capture point, but the
// ray starts elsewhere – simply looking up in direction dir would put trees at the wrong spot.
// Hence follow the ray as with SSR: view every point from the capture point and check whether it lies behind what the
// probe saw in this direction. Then the mirrored surface is there.
vec3 probeReflection(vec3 origin, vec3 dir) {
    const int   kSteps = 32;
    const float kFirstStep = 0.3; // m
    const float kGrowth = 1.15;   // fine near, coarse far (up to ~175 m)
    vec3 fromCenter = origin - uProbeData.centerRadius.xyz;
    float t = 0.0, stepLen = kFirstStep, prevT = 0.0;
    bool wasBehind = false;
    // Closest miss: if the ray grazes a surface at a flat angle (far shore), the decision per texel of the probe depth
    // was otherwise hard "hit" or "sky" – that gave a pattern of blocks. Blend softly instead.
    vec3 nearColor = vec3(0.0);
    float nearGap = 1e9, nearTol = 1.0;
    for (int i = 0; i < kSteps; ++i) {
        prevT = t;
        t += stepLen;
        stepLen *= kGrowth;
        vec3 p = fromCenter + dir * t;
        bool behind = length(p) > probeDistance(p);
        // Only the change from "in front" to "behind" is a candidate (as long as the ray stays behind something, it is
        // the same spot)
        bool candidate = behind && !wasBehind;
        wasBehind = behind;
        if (!candidate) continue;
        float lo = prevT, hi = t; // narrow down more precisely (bisection)
        for (int k = 0; k < 6; ++k) {
            float mid = 0.5 * (lo + hi);
            vec3 q = fromCenter + dir * mid;
            if (length(q) > probeDistance(q)) hi = mid; else lo = mid;
        }
        // Real hit only if the ray really lies on the surface there. Behind a trunk (seen from the capture point) lies
        // an area the probe does not know – if the ray runs sideways past the trunk through this "shadow", the depth
        // jumps there, and that must not become a second trunk.
        vec3 q = fromCenter + dir * hi;
        float gap = length(q) - probeDistance(q);
        float tolerance = 0.25 + 0.01 * length(q);
        // And only if the ray hits the surface from the front: shortly before (lo) the probe must see the same surface
        // just behind. If it sees something far there, the ray came out sideways from behind a silhouette (runs past
        // behind a trunk) – that gave a slanted line next to the real mirror image of the trunk
        vec3 qFront = fromCenter + dir * lo;
        bool fromFront = probeDistance(qFront) - length(qFront) <= 1.5 + 4.0 * tolerance;
        if (!fromFront) continue;
        if (gap <= tolerance) return textureLod(uProbe, q, 0.0).rgb;
        if (gap < nearGap) {
            nearGap = gap;
            nearTol = tolerance;
            nearColor = textureLod(uProbe, q, 0.0).rgb;
        }
    }
    // Nothing hit: the ray flies into the sky or to something very far. But the probe may see something near in
    // direction dir (a trunk the ray ran past) – that would be a shifted double image.
    // Only use what is farther away than the ray has run; otherwise sky.
    // Whether the probe sees something far in direction dir is queried in four directions offset by about one texel and
    // the share taken: the depth is unfiltered, a single test switched hard per texel (blocks at broken-up leaves).
    // Take the color only from the far ones of these directions, never from the middle: if dir lies at the edge of a
    // near tree (seen from the capture point), the filtered color there is already half tree – that gave pale outlines
    // of near crowns at the wrong spot next to their real mirror image (double image).
    // Even a far direction close to the edge still carries tree color: the probe is drawn with MSAA, the color is
    // averaged at edges, the depth is not. Hence read the color twice as far out and demand "far" there too – far
    // things (mountains, sky) are so coarse that 3 texels of offset do not stand out.
    vec3 side = normalize(cross(dir, abs(dir.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    vec3 up2 = cross(dir, side);
    const float kTexel = 3.0 / 512.0; // ReflectionProbe::kSize; 1.5 texels: the filtering does not reach back to the edge
    float far = 0.0;
    vec3 farColor = vec3(0.0);
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1) * 2.0 - 1.0;
        vec3 offset = (side * o.x + up2 * o.y) * kTexel;
        vec3 outer = dir + offset * 2.0;
        if (probeDistance(dir + offset) > t && probeDistance(outer) > t) {
            far += 0.25;
            farColor += textureLod(uProbe, outer, 0.0).rgb;
        }
    }
    vec3 sky = grade(skyColor(dir));
    vec3 miss = far > 0.0 ? mix(sky, farColor / (far * 4.0), far) : sky;
    return mix(nearColor, miss, smoothstep(nearTol, nearTol * 6.0, nearGap));
}

// Value from the depth buffer -> distance along the view axis (m); matches perspectiveVk in src/math/Math.h
// (reversed-Z: 1 = near plane, 0 = far plane)
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

// Screen-space reflection: follows the mirrored ray through the world, projects every point into the picture and checks
// whether it lies behind what is drawn there. dir is already tilted by the waves – the same ray as for the probe, so
// both reflections move the same way. Returns the mirrored color, in .a the confidence 0..1 (0 = nothing hit or the ray
// leaves the picture -> take the probe).
vec4 traceReflection(vec3 origin, vec3 dir, float blur) {
    const int   kSteps = 28;
    const float kFirstStep = 0.25; // m
    const float kGrowth = 1.16;    // steps get longer: fine near, coarse far (up to ~60 m)
    // The mirrored ray runs away from the viewer: everything that lies closer to the camera than the water point itself
    // (leaves, trunks in the foreground) it can never hit – such pixels do not count as hits
    const float originDepth = (scene.viewProj * vec4(origin, 1.0)).w;
    float t = 0.0, stepLen = kFirstStep;
    float prevT = 0.0, prevDepth = originDepth;
    bool blocked = false; // the ray ran past behind foreground (leaves, trunk) – the image knows nothing there
    for (int i = 0; i < kSteps; ++i) {
        prevT = t;
        t += stepLen;
        stepLen *= kGrowth;
        vec4 clip = scene.viewProj * vec4(origin + dir * t, 1.0);
        if (clip.w <= scene.fogColor.a) break;
        vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float surface = viewDepth(textureLod(uSceneDepth, uv, 0.0).r);
        float behind = clip.w - surface;
        // Only a hit if the ray moved behind the surface in this step (by at most its own depth growth) – otherwise it
        // runs past behind an object whose back the image does not know
        float thickness = max(clip.w - prevDepth, 0.0) * 1.5 + 0.3;
        prevDepth = clip.w;
        if (surface < originDepth - 0.5 && behind > 0.0) blocked = true;
        if (behind <= 0.0 || behind > thickness || surface < originDepth - 0.5) continue;
        // How confident the hit is: less right at the limit of the thickness (the ray could run past behind the object)
        // – so SSR blends softly into the probe there instead of switching hard
        float sureDepth = 1.0 - smoothstep(0.5, 1.0, behind / thickness);

        // Narrow down more precisely: bisection between the last point in front and this one behind. Foreground does
        // not count as a surface here either, otherwise the search would land at leaf edges in front of the water.
        float lo = prevT, hi = t;
        for (int k = 0; k < 5; ++k) {
            float mid = 0.5 * (lo + hi);
            vec4 c = scene.viewProj * vec4(origin + dir * mid, 1.0);
            vec2 u = c.xy / c.w * 0.5 + 0.5;
            float d = viewDepth(textureLod(uSceneDepth, u, 0.0).r);
            if (c.w > d && d >= originDepth - 0.5) hi = mid; else lo = mid;
        }
        clip = scene.viewProj * vec4(origin + dir * hi, 1.0);
        uv = clip.xy / clip.w * 0.5 + 0.5;
        if (viewDepth(textureLod(uSceneDepth, uv, 0.0).r) < originDepth - 0.5) continue; // foreground after all
        // Blend softly into the probe towards the image edge and at the last (farthest) steps, so no edge becomes
        // visible
        vec2 edge = min(uv, 1.0 - uv);
        float confidence = sureDepth * smoothstep(0.0, 0.06, min(edge.x, edge.y))
                         * (1.0 - smoothstep(0.75, 1.0, float(i) / float(kSteps)));
        // Average over a few pixels in the distance (blur = pixels): seen at a grazing angle many pixels of the
        // mirrored image fall onto one water pixel – a single access would sometimes hit leaves, sometimes a gap to the
        // sky (flicker)
        vec3 color = textureLod(uSceneColor, uv, 0.0).rgb;
        if (blur > 0.25) {
            // farther vertically than horizontally: mirror images on moving water are stretched lengthwise
            vec2 px = blur * vec2(0.5, 1.6) / vec2(textureSize(uSceneColor, 0));
            color = 0.25 * color + 0.1875 * (textureLod(uSceneColor, uv + vec2(px.x, px.y), 0.0).rgb +
                                             textureLod(uSceneColor, uv + vec2(-px.x, px.y), 0.0).rgb +
                                             textureLod(uSceneColor, uv + vec2(px.x, -px.y), 0.0).rgb +
                                             textureLod(uSceneColor, uv + vec2(-px.x, -px.y), 0.0).rgb);
        }
        return vec4(color, confidence);
    }
    // No hit: a = -1 means "occluded by the foreground" (then the probe is only an approximation, water main)
    return vec4(0.0, 0.0, 0.0, blocked ? -1.0 : 0.0);
}

// Irregular ripples: three noise layers of different size that drift in different directions (like several stacked,
// moving normal maps) – their superposition gives no uniform bands. The layers are rotated against the wind (wind =
// wind direction). footprint (m per pixel): layers finer than a few pixels fade out (otherwise they flicker in the
// distance)
float waveHeight(vec2 p, float t, float footprint, vec2 wind) {
    vec3 keep = smoothstep(vec3(3.0), vec3(8.0), vec3(1.0 / 0.9, 1.0 / 2.3, 1.0 / 5.1) / max(footprint, 1e-4));
    vec2 w1 = wind, w2 = vec2(0.8 * wind.x - 0.6 * wind.y, 0.6 * wind.x + 0.8 * wind.y), w3 = vec2(-wind.y, wind.x);
    // plus a large, slow layer (~4 m, drifting across the wind): gentle swell under the ripples
    return latticeNoise(p * 0.25 - w3 * (t * 0.10) + 41.0) * 0.6
         + latticeNoise(p * 0.9 - w1 * (t * 0.40)) * 0.55 * keep.x
         + latticeNoise(p * 2.3 - w2 * (t * 0.55) + 13.0) * 0.30 * keep.y
         + latticeNoise(p * 5.1 - w3 * (t * 0.45) + 29.0) * 0.15 * keep.z;
}

// Ripples on flowing water: the pattern drifts with the current (flow, m/s). Only shifting would not work – where the
// current changes (bends), the pattern would stretch longer and longer over time. Hence two phases that each float
// along for 4 s and alternately jump back invisibly (flow map, as with Valve/Vlachos)
float flowHeight(vec2 p, float t, float footprint, vec2 wind, vec2 flow) {
    if (dot(flow, flow) < 1e-4) return waveHeight(p, t, footprint, wind);
    const float kPeriod = 4.0; // s
    float a = fract(t / kPeriod), b = fract(t / kPeriod + 0.5);
    float blend = abs(a * 2.0 - 1.0); // 1 when a just jumps back: then b counts
    return mix(waveHeight(p - flow * (a * kPeriod), t, footprint, wind),
               waveHeight(p - flow * (b * kPeriod) + 17.0, t, footprint, wind), blend);
}

// Flow pattern of a river in river coordinates s (x along, y across, m): lengthwise stretched grooves and streaks, plus
// large, slowly welling eddies. footprint: layers that are too fine fade out (flicker)
float riverPattern(vec2 s, float footprint) {
    float fine = smoothstep(3.0, 8.0, 0.3 / max(footprint, 1e-4));
    float mid = smoothstep(3.0, 8.0, 0.55 / max(footprint, 1e-4));
    return latticeNoise(vec2(s.x / 2.4, s.y / 0.55)) * 0.5 * mid
         + latticeNoise(vec2(s.x / 0.9, s.y / 0.3) + 9.0) * 0.3 * fine
         + latticeNoise(s / 3.5 + 21.0) * 0.35;
}

// Gradient (d/d along, d/d across) of the pattern that drifts with the current: two phases that each float along for
// kPeriod and alternately jump back invisibly (flow map after Vlachos/Valve). In river coordinates drifting only means:
// shift along – that follows every bend without distorting
vec2 riverGradient(vec2 s, float speed, float t, float footprint) {
    const float kPeriod = 3.0; // s
    const float e = 0.05;      // m
    float a = fract(t / kPeriod), b = fract(t / kPeriod + 0.5);
    float blend = abs(a * 2.0 - 1.0);
    vec2 sa = s - vec2(speed * a * kPeriod, 0.0), sb = s - vec2(speed * b * kPeriod, 0.0) + vec2(37.0, 11.0);
    float ha = riverPattern(sa, footprint), hb = riverPattern(sb, footprint);
    vec2 ga = vec2(riverPattern(sa + vec2(e, 0.0), footprint) - ha, riverPattern(sa + vec2(0.0, e), footprint) - ha);
    vec2 gb = vec2(riverPattern(sb + vec2(e, 0.0), footprint) - hb, riverPattern(sb + vec2(0.0, e), footprint) - hb);
    return mix(ga, gb, blend) / e;
}

void main() {
    if (vKeep < 0.5) discard;
    float t = scene.cameraPosTime.w;
    vec2 p = vWorld.xz;
    vec2 flow = vNormal.xz;

    // Normal from the gradient: fine ripples (always some, weaker in wind against the wind waves) and wind waves
    // Width of a pixel on the water (m), the coarser direction: seen at a grazing angle it is long in depth
    float footprint = max(length(dFdx(vWorld)), length(dFdy(vWorld)));
    const float e = 0.05;
    vec2 windHere = windDir(p);
    float h0 = flowHeight(p, t, footprint, windHere, flow);
    float hx = flowHeight(p + vec2(e, 0.0), t, footprint, windHere, flow);
    float hz = flowHeight(p + vec2(0.0, e), t, footprint, windHere, flow);
    // Wind waves (waterwaves.glsl): all trains, also the short ones the grid in water.vert cannot raise. p is already
    // shifted; the phases from the position before shifting, as in the vertex shader
    float local = windLocal(p);
    WaterWaves waves = waterWaves(p, vColor.gb, t, 0.0, footprint);
    // Water depth (m, from the grid including the wave): 0 at the water line, the shore below
    float depthM = vColor.r;
    float deep = smoothstep(0.0, 0.8, depthM); // 0 flat .. 1 deep
    vec2 wave = waves.grad * mix(0.35, 1.0, deep) * 0.3; // directed trains only slightly (otherwise bands), the ripples lead
    // Calm: almost smooth (mirror), breeze: ripples as before, strong wind: the wind waves take over (overall a quarter
    // weaker than before: calm pond)
    float ripple = 0.225 * mix(0.3, 1.0, smoothstep(0.0, 0.3, local)) * (1.0 + 0.4 * smoothstep(0.3, 1.2, local));
    ripple *= 1.0 + 0.5 * length(flow); // flowing water is more turbulent, even without wind
    // Smooth the normal a bit in the distance: one pixel covers many waves there. Completely without, single wave
    // flanks tilted towards the camera show dark water instead of reflection at a grazing view (spots); too much makes
    // a mirror
    float distant = smoothstep(0.01, 0.08, footprint);
    float calm = 1.0 - 0.25 * distant;
    // River: flow pattern in river coordinates, rotated into the world gradient (along = flow direction, across = to
    // the left of it, as in the water mesh). Stronger in bends and at drops (vKeep - 1), weak at the shore and at
    // mouths
    float riverSpeed = vRiver.z;
    float unrest = clamp(vKeep - 1.0, 0.0, 1.0);
    float riverAmount = smoothstep(0.05, 0.6, riverSpeed) * (0.32 + 0.3 * unrest);
    vec2 riverGrad = vec2(0.0), riverGradCoarse = vec2(0.0);
    vec2 flowDir = length(flow) > 1e-4 ? normalize(flow) : vec2(1.0, 0.0), flowSide = vec2(-flowDir.y, flowDir.x);
    if (riverAmount > 0.0) {
        vec2 g = riverGradient(vRiver.xy, riverSpeed, t, footprint);
        riverGrad = (flowDir * g.x + flowSide * g.y) * riverAmount;
        // For the direction of the reflection only the coarse layers and weaker: otherwise the mirror image would fray
        vec2 gc = riverGradient(vRiver.xy, riverSpeed, t, max(footprint, 0.15));
        riverGradCoarse = (flowDir * gc.x + flowSide * gc.y) * riverAmount * 0.35;
        ripple *= 1.0 - 0.4 * smoothstep(0.05, 0.6, riverSpeed); // the flow pattern leads, wind only on top
    }
    vec3 n = normalize(vec3((-(hx - h0) / e * ripple - wave.x - riverGrad.x) * calm, 1.0,
                            (-(hz - h0) / e * ripple - wave.y - riverGrad.y) * calm));

    vec3 toCamera = scene.cameraPosTime.xyz - vWorld;
    vec3 v = normalize(toCamera);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // Light that the water itself scatters back (suspended particles): the color a very thick layer takes on. Clear
    // forest pond: green to turquoise. How much of it you see is determined by the attenuation below (Beer-Lambert)
    // Murky forest pond: suspended particles scatter the light back – greenish-brown, a bit lighter than clear water
    vec3 body = vec3(0.042, 0.068, 0.048);
    // The own color is light from the water: as bright as the light around (noon = 1, clearly darker at night)
    float lightLevel = dot(light.ambientSky.rgb, vec3(1.0 / 3.0)) / 0.383 * 0.7 + dot(kSunColor, vec3(1.0 / 3.0)) / 0.85 * 0.3;
    body *= lightLevel;

    // Reflection, stronger at a grazing view angle (Fresnel, Schlick, F0 = 0.02: water is a dielectric). From a
    // half-smoothed normal: at a grazing view Fresnel reacts extremely to small tilts – every wave tilted towards the
    // camera jumped to almost full reflection of the bright horizon (silvery like mercury). One pixel sees many small
    // waves on average, so rather the value of the mean surface (debug view "Fresnel")
    vec3 nFresnel = normalize(mix(vec3(0.0, 1.0, 0.0), n, 0.5));
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(nFresnel, v), 0.0), 5.0);
    // No smooth mirror in the distance: stripes of different roughness, stretched along the wind and moving with it (as
    // on lakes). Rougher stripes reflect more matte. Several meters large – does not flicker
    {
        vec2 along = windDir(p), across = vec2(-along.y, along.x);
        vec2 s = vec2(dot(vColor.gb, along) / 9.0, dot(vColor.gb, across) / 3.0) - vec2(t * 0.12, 0.0);
        float lanes = latticeNoise(s) * 0.65 + latticeNoise(s * 2.3 + 5.0) * 0.35;
        float rough = distant * smoothstep(0.05, 0.5, local) * smoothstep(0.3, 0.75, lanes);
        fresnel *= 1.0 - 0.45 * rough;
    }
    // The same ray for SSR and probe, mirrored at a calmed wave (a quarter) – with the full wave neighboring pixels
    // would hit completely different spots and the shore would fray
    // Rough water (strong wind) breaks the mirror image more strongly
    // Less in the distance: otherwise the ray jumps from pixel to pixel between "hits tree" and "hits sky", and the
    // mirror image gets jagged, flickering edges
    float tilt = (0.065 + 0.03 * smoothstep(0.4, 1.3, local)) * (1.0 - 0.4 * smoothstep(0.015, 0.1, footprint));
    // Own, smoother normal for the direction of the reflection: only the large layers (as if a pixel were 15 cm wide –
    // the fine ones then drop out). The fine details show in the light and in the Fresnel, but do not bend the mirror
    // image: otherwise trunks would wriggle in the water instead of being distorted calmly
    float coarse = max(footprint, 0.15);
    float g0 = flowHeight(p, t, coarse, windHere, flow);
    float gx = flowHeight(p + vec2(0.1, 0.0), t, coarse, windHere, flow);
    float gz = flowHeight(p + vec2(0.0, 0.1), t, coarse, windHere, flow);
    vec2 coarseWave = waterWaves(p, vColor.gb, t, 0.0, coarse).grad * mix(0.35, 1.0, deep) * 0.3;
    vec3 nMirror = normalize(vec3(-(gx - g0) / 0.1 * ripple - coarseWave.x - riverGradCoarse.x, 1.0,
                                  -(gz - g0) / 0.1 * ripple - coarseWave.y - riverGradCoarse.y));
    vec3 tilted = mix(vec3(0.0, 1.0, 0.0), nMirror, tilt * 1.5);
    // Far: horizontal bands that push the mirror image sideways back and forth – this is how you recognize water from a
    // distance. Long across the view (~6 m), short along it (~1.5 m), moving with the wind; large enough not to
    // flicker. Only the direction of the mirror ray, not the light
    {
        vec2 fwd = normalize(-v.xz + vec2(1e-4, 0.0)), side = vec2(-fwd.y, fwd.x);
        vec2 b = vec2(dot(vColor.gb, fwd) / 1.5, dot(vColor.gb, side) / 6.0) + vec2(t * 0.6, t * 0.1);
        float wobble = (latticeNoise(b) - 0.5) + 0.5 * (latticeNoise(b * 1.9 + 11.0) - 0.5);
        float amount = distant * (0.03 + 0.06 * smoothstep(0.0, 0.8, local));
        tilted.xz += side * wobble * amount;
    }
    vec3 waveDir = reflect(-v, normalize(tilted));
    waveDir.y = abs(waveDir.y);
    // Level "high": SSR, otherwise only probe or (off) only sky – then the scene copy is not current
    float level = uProbeData.nearFar.z;
    // Averaging of the mirror image: none near, up to ~3 pixels far (the mirrored image is compressed at a grazing
    // view)
    float blur = 3.0 * smoothstep(0.02, 0.12, footprint);
    // Planar reflection, if drawn in this frame: exact, no gaps (counts as a certain hit)
    // Only the body of water at whose height the mirror plane lies (other lakes, rivers: SSR and probe)
    // Soft instead of hard: at a river mouth the water gradually settles onto the lake (current -> 0, water level ->
    // height of the lake), there the reflection passes continuously from SSR/probe into the planar one – otherwise a
    // seam
    float planar = level > 1.5 && light.mirror.y > 0.5
                 ? (1.0 - smoothstep(0.02, 0.1, abs(vNormal.y - light.mirror.x))) * (1.0 - smoothstep(0.0, 0.3, length(flow)))
                 : 0.0;
    vec4 hit = vec4(0.0);
    vec3 surroundings = vec3(0.0);
    if (planar < 1.0) {
        hit = level > 1.5 ? traceReflection(vWorld, waveDir, blur) : vec4(0.0);

        // Probe and scene copy are already finished colors (fog, grading) – where SSR finds nothing, the probe
        surroundings = level > 0.5 ? probeReflection(vWorld, waveDir) : grade(skyColor(waveDir));
        // In the distance average two more, slightly fanned rays: a single one sometimes hits leaf, sometimes sky in
        // broken-up leaves – scattered bright dots that flicker with the waves. Only far (few pixels: the pond is small
        // in the picture there)
        // Likewise where SSR was occluded by the foreground: there the reflection jumps between SSR and probe as soon
        // as the leaves move – a softer probe image makes the edges less noticeable
        bool blocked = hit.a < 0.0;
        hit.a = max(hit.a, 0.0);
        if (level > 0.5 && (blur > 0.5 || blocked)) {
            vec3 side = normalize(vec3(-waveDir.z, 0.0, waveDir.x));
            float spread = max(0.012 * blur, blocked ? 0.035 : 0.0);
            surroundings = (surroundings + probeReflection(vWorld, normalize(waveDir + side * spread + vec3(0.0, spread, 0.0)))
                            + probeReflection(vWorld, normalize(waveDir - side * spread - vec3(0.0, spread * 0.5, 0.0)))) / 3.0;
        }
    }
    if (planar > 0.0) { // exact, no gaps (counts as a certain hit)
        vec3 mirrored = planarReflection(vWorld, waveDir);
        hit = mix(hit, vec4(mirrored, 1.0), planar);
        surroundings = mix(surroundings, mirrored, planar);
    }
    // Blend softly (smoothstep instead of linear: hits with little confidence hardly count, certain ones almost fully).
    // Afterwards a bit darker overall (8 %, against the silvery look) – SSR and probe the same, otherwise their borders
    // would stand out
    vec3 reflection = mix(surroundings, hit.rgb, smoothstep(0.0, 1.0, hit.a)) * 0.92;
    // Debug views (debug panel "Wasser", --water-view): 1 Fresnel as gray (written without grading, the output is sRGB
    // – 0.5 appears light), 2 normal (x, y, z -> r, g, b; flat = greenish), 3 only the reflection
    // 4 SSR confidence: green = reflection from the image (SSR), red = from the probe or the sky, mixed in between
    if (light.debug.x > 0.5) {
        vec3 view = light.debug.x < 1.5 ? vec3(fresnel)
                  : light.debug.x < 2.5 ? n * 0.5 + 0.5
                  : light.debug.x < 3.5 ? reflection
                                        : mix(vec3(0.8, 0.1, 0.05), vec3(0.1, 0.8, 0.1), hit.a);
        outColor = vec4(view, 1.0);
        return;
    }

    // Sun glitter (only where the sky is reflected – not in trees at the shore)
    // Wider and weaker in the distance (same amount of light): a sharp highlight would only hit single pixels there
    float sunHere = sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05); // shadows of the trees and clouds
    float sharpness = mix(400.0, 60.0, smoothstep(0.01, 0.12, footprint));
    vec3 glint = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), sharpness) * 4.0 * (sharpness / 400.0) * sunHere;
    glint = grade(glint) * (1.0 - hit.a);

    // Sunlight scattered at suspended particles in the water (like "single layer water" in Unreal): how much of it
    // reaches the eye is given by the Henyey-Greenstein phase function, g > 0 = directed forwards. Looking against the
    // sun the water thus glows from inside, with the sun behind you it stays darker. The directions in the water are
    // refracted per Snell (air -> water: 1/1.33) and steeper there – light and view both run downwards, so the
    // difference stays soft (about three times as bright against the sun). Only where the sun reaches the water; entry
    // per Fresnel (light at a grazing incidence is mostly reflected).
    {
        const float kG = 0.55;
        const float kEta = 1.0 / 1.33;
        const vec3 kScatter = vec3(0.45, 0.75, 0.5) * 1.2; // color of the suspended particles (greenish, forest pond) x strength
        float above = smoothstep(0.0, 0.1, scene.sunDir.y);
        vec3 lightIn = refract(-scene.sunDir.xyz, nFresnel, kEta); // direction of the sunlight in the water
        vec3 toEyeIn = -refract(-v, nFresnel, kEta);               // in the water towards the eye
        float cosTheta = dot(lightIn, toEyeIn);
        float phase = (1.0 - kG * kG) / (4.0 * 3.14159265 * pow(1.0 + kG * kG - 2.0 * kG * cosTheta, 1.5));
        float enter = 1.0 - (0.02 + 0.98 * pow(1.0 - max(scene.sunDir.y, 0.0), 5.0));
        body += kSunColor * kScatter * (phase * enter * sunHere * above);
    }

    vec3 waterColor = finalColor(body, vWorld);

    // White water at rapids (gradient of the river, from the water mesh): foam streaks, stretched along the current and
    // moving with it, churned, murky water in between. Smoothed towards the mean in the distance (otherwise the fine
    // streaks flicker)
    float rapid = vRiver.w;
    float foam = 0.0;
    vec3 foamColor = vec3(0.0);
    if (rapid > 0.0) {
        // In river coordinates, two phases like the flow pattern (the white water moves along without distorting)
        const float kPeriod = 3.0;
        float a = fract(t / kPeriod), b = fract(t / kPeriod + 0.5), blend = abs(a * 2.0 - 1.0);
        float speed = max(riverSpeed, 0.8) * 1.4;
        vec2 sa = vRiver.xy - vec2(speed * a * kPeriod, 0.0), sb = vRiver.xy - vec2(speed * b * kPeriod, 0.0) + 23.0;
        float na = latticeNoise(vec2(sa.x / 2.4, sa.y / 0.3)) * 0.65 + latticeNoise(vec2(sa.x / 0.8, sa.y / 0.15) + 7.0) * 0.35;
        float nb = latticeNoise(vec2(sb.x / 2.4, sb.y / 0.3)) * 0.65 + latticeNoise(vec2(sb.x / 0.8, sb.y / 0.15) + 7.0) * 0.35;
        float streaks = mix(na, nb, blend);
        streaks = mix(streaks, 0.45, smoothstep(0.04, 0.25, footprint));
        // At most a good half covered: white water is foam on dark, moving water, not a white surface
        foam = rapid * (0.08 + 0.5 * smoothstep(0.5, 0.78, streaks));
        // Foam is light and matte: sky and sun light like a white surface
        float lit = max(dot(n, scene.sunDir.xyz), 0.0) * sunHere * smoothstep(0.0, 0.1, scene.sunDir.y);
        foamColor = finalColor(vec3(0.66, 0.72, 0.7) * (light.ambientSky.rgb * 1.2 + kSunColor * lit * 0.8), vWorld);
    }
    // Fade out softly at the shore: vertical depth from the grid (always there; the water line moves with the waves)
    float shoreFade = smoothstep(0.0, 0.12, depthM);

    if (scene.sunDir.w > 0.5) {
        // With a scene copy: refraction. The bottom is read from the image without water, at a spot shifted by the wave
        // normal ("Looking Through Water", Catlike Coding):
        //  - the offset grows with the water thickness (0 at the shore – nothing jumps there) and is computed into the
        //  world and projected, so it looks equally large at every distance
        //  - if something lies in front of the water at the shifted spot (trunk, figure, grass at the shore), the
        //  unshifted one applies – otherwise the foreground would slide into the water
        //  - read at texel centers: bilinearly filtered the edge of a foreground would otherwise mix in
        // Then the water tints the bottom, the more the thicker the layer in front (murkiness).
        vec2 size = vec2(textureSize(uSceneDepth, 0));
        vec2 uv0 = gl_FragCoord.xy / size;
        float surface = (scene.viewProj * vec4(vWorld, 1.0)).w;
        float thickness0 = viewDepth(textureLod(uSceneDepth, uv0, 0.0).r) - surface;
        vec3 shifted = vWorld + vec3(n.x, 0.0, n.z) * (0.6 * clamp(thickness0, 0.0, 1.5));
        vec4 clip = scene.viewProj * vec4(shifted, 1.0);
        vec2 uv = (floor(clamp(clip.xy / clip.w * 0.5 + 0.5, 0.0, 1.0) * size) + 0.5) / size;
        float thickness = viewDepth(textureLod(uSceneDepth, uv, 0.0).r) - surface;
        if (thickness < 0.0) {
            uv = uv0;
            thickness = thickness0;
        }
        thickness = max(thickness, 0.0);
        vec3 ground = textureLod(uSceneColor, uv, 0.0).rgb;
        // Murkiness: half after ~0.5 m of way through the water, almost clear when shallow; the vertical depth counts
        // too (seen from above the way is short, the bottom still lies deep)
        // Attenuation per Beer-Lambert, T = exp(-σ·d), per color channel: d = way of the view ray through the water
        // (depths along the view axis, converted to the ray). Clear pond water: red is absorbed most, green least – the
        // bottom stays visible and becomes green-turquoise with the depth. What is missing is replaced by the scattered
        // light of the water. The pond is only ~1 m deep: crystal clear when shallow, tinted in the middle.
        float path = thickness * length(toCamera) / max(surface, 1e-3);
        // Plus murkiness: suspended particles scatter (the same for all colors). They take the view of the bottom
        // faster than the absorption – after ~0.6 m it can hardly be recognized – and give the water its own color
        // (body)
        const vec3 kAbsorb = vec3(1.8, 0.7, 1.0);  // je m
        const float kTurbidity = 2.2;              // je m
        vec3 transmit = exp(-(kAbsorb + kTurbidity) * (path + rapid * 0.8)); // churned: murkier
        vec3 under = ground * transmit + waterColor * (1.0 - transmit);
        vec3 col = mix(under, reflection, fresnel) + glint;
        col = mix(col, foamColor, foam);
        // Water line: fade out by the thickness in front of the drawn terrain (not by the depth from the grid – the
        // terrain is resolved more coarsely there and cuts the water off at another spot: hard, straight edges).
        // The unshifted thickness, so the line does not tremble with the waves; irregular, not as a smooth line
        float reach = 0.12 + 0.12 * latticeNoise(vColor.gb * 1.3 + vec2(t * 0.05, 0.0));
        float fade = smoothstep(0.0, reach, max(thickness0, 0.0));
        col = mix(textureLod(uSceneColor, uv0, 0.0).rgb, col, fade);
        outColor = vec4(col, 1.0);
        return;
    }

    // Without a scene copy: lay it translucently over the image. Shallow water clearer, deep dark; reflection at a
    // grazing view (Fresnel)
    // Way through the water estimated from the depth and the view angle (Beer-Lambert as above, as opacity)
    float pathEstimate = max(depthM, 0.0) / max(v.y, 0.15);
    float cover = 1.0 - dot(exp(-(vec3(1.8, 0.7, 1.0) + 2.2) * pathEstimate), vec3(1.0 / 3.0));
    vec3 col = mix(mix(waterColor, reflection, fresnel) + glint, foamColor, foam);
    float alpha = clamp(cover + fresnel + rapid * 0.5 + foam, 0.0, 1.0) * shoreFade;
    outColor = vec4(col, alpha);
}
