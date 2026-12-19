#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#define VERTEX_STAGE
#include "common.glsl"
#include "shadow.glsl"
#include "particle.glsl"

// Particles of the ambience: one quad per instance (ParticleInstance in src/renderer/ParticleData.h)
layout(location = 0) in vec4 inPosSize;    // xyz = center (m), w = half edge length (m)
layout(location = 1) in vec4 inColorAlpha; // rgb = base color, a = opacity
layout(location = 2) in vec4 inParams;     // x = kind, y = angle, z = phase, w = random

layout(location = 0) out vec2 vUV;          // -1..1 over the quad (x across, y along or up)
layout(location = 1) out vec3 vColor;       // lit color
layout(location = 2) out float vAlpha;
layout(location = 3) flat out int vKind;
layout(location = 4) flat out float vPhase;
layout(location = 5) flat out float vSeed;
layout(location = 6) out float vFog;        // share of distance fog
layout(location = 7) flat out vec2 vHoleView; // direction toward the eye in the plane of a bullet hole

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void main() {
    int kind = int(inParams.x + 0.5);
    float angle = inParams.y, phase = inParams.z;
    vec3 center = inPosSize.xyz;
    float size = inPosSize.w;
    float alpha = inColorAlpha.a;
    vec2 c = kCorners[gl_VertexIndex];

    vec3 toCam = scene.cameraPosTime.xyz - center;
    float dist = length(toCam);
    vec3 forward = -toCam / max(dist, 1e-4);

    vHoleView = vec2(0);
    if (kind == kBulletHole) {
        // A rigid tangent frame on the struck face, stretched along the shot at glancing angles.
        vec3 n = inColorAlpha.xyz;
        vec3 x = normalize(cross(abs(n.y) > 0.98 ? vec3(0, 0, 1) : vec3(0, 1, 0), n));
        vec3 y = cross(n, x);
        mat2 turn = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
        vec2 q = turn * (c * vec2(phase, 1.0));
        vHoleView = vec2(dot(toCam, x), dot(toCam, y)) * turn / max(dot(toCam, n), 0.5 * max(dist, 0.001));
        vec3 world = center + n * 0.0008 + (x * q.x + y * q.y) * size;
        float sun = sunVisibility(center, n, 0.04);
        vec3 lit = ambientLight(n) + kSunColor * sun * max(dot(scene.sunDir.xyz, n), 0.0);
        vColor = lit + pointLighting(center, n, 0.1, 0.0);
        vUV = c;
        vAlpha = alpha;
        vKind = kind;
        vPhase = angle;
        vSeed = inParams.w;
        vFog = fogAmount(center);
        gl_Position = dot(toCam, n) > 0.0 ? scene.viewProj * vec4(world, 1.0) : vec4(0, 0, 0, 1);
        return;
    }

    // Tiny particles (midges, distant birds, fireflies) never smaller than about 1.5 pixels: otherwise they flicker or
    // disappear. Instead larger and correspondingly paler (the same "amount" of color).
    if (kind == kGnat || kind == kBird || kind == kFirefly) {
        float minSize = dist * 0.0011;
        if (size < minSize) {
            alpha *= (size / minSize) * (size / minSize);
            size = minSize;
        }
    }

    vec3 axisX, axisY;
    if (kind == kLeafGround || kind == kBeetle) {
        // flat on the ground, long axis in direction angle
        axisY = vec3(sin(angle), 0.0, cos(angle));
        axisX = vec3(axisY.z, 0.0, -axisY.x);
    } else {
        // turned towards the camera
        vec3 right = abs(forward.y) > 0.98 ? vec3(1.0, 0.0, 0.0) : normalize(cross(forward, vec3(0.0, 1.0, 0.0)));
        vec3 up = cross(right, forward);
        if (kind == kBird || kind == kButterfly || kind == kRain) {
            // long axis = flight direction as it appears in the picture (the wings stand across it); rain: its fall,
            // slanted by phase towards angle
            vec3 dir = kind == kRain ? vec3(sin(angle) * phase, -1.0, cos(angle) * phase)
                                     : vec3(sin(angle), 0.0, cos(angle));
            vec2 d = vec2(dot(dir, right), dot(dir, up));
            d = length(d) > 0.05 ? normalize(d) : vec2(0.0, 1.0);
            axisY = right * d.x + up * d.y;
            axisX = right * d.y - up * d.x;
        } else {
            float ca = cos(angle), sa = sin(angle);
            axisX = right * ca + up * sa;
            axisY = -right * sa + up * ca;
        }
    }

    vec2 q = c;
    if (kind == kFog) q.x *= 1.8;                                  // banks are wide and flat
    if (kind == kLeaf) q.x *= max(abs(cos(phase * 6.2831853)), 0.15); // tumbles: tips about the long axis
    if (kind == kButterfly) q.x *= mix(0.2, 1.0, abs(cos(phase * 6.2831853))); // wings flap
    if (kind == kRain) {
        // a streak 1 cm wide, but at least about 1.5 pixels (paler instead, like the midges)
        float width = 0.01, minWidth = dist * 0.0016;
        if (width < minWidth) {
            alpha *= width / minWidth;
            width = minWidth;
        }
        q.x *= width / size;
    }
    vec3 world = center + (axisX * q.x + axisY * q.y) * size;

    // Light once per particle (at the center): sun with shadows, sky, with fog a bit more ambient light
    float sun = 1.0;
    if (kSunShadows && kind == kFog) {
        // Fog: mean of five soft lookups over the area of the puff (fixed world directions, so it does not change when
        // looking around). A single point flipped the whole puff light/dark at once as soon as it drifted over a shadow
        // edge – this way it gets lighter gradually, like haze moving into the sun.
        float r = size * 0.5;
        sun = (sunVisibilitySoft(center, vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center + vec3(r, 0.0, 0.0), vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center - vec3(r, 0.0, 0.0), vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center + vec3(0.0, 0.0, r), vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center - vec3(0.0, 0.0, r), vec3(0.0, 1.0, 0.0), 0.15)) * 0.2;
    } else if (kSunShadows && kind != kRain) { // rain falls from clouds: no sun lookup for a thousand drops
        sun = sunVisibility(center, vec3(0.0, 1.0, 0.0), 0.15);
    }
    vec3 base = inColorAlpha.rgb;
    vec3 lit;
    if (kind == kFog) {
        // Fog scatters: color of the haze at the horizon, brightened by sun and sky
        lit = scene.fogColor.rgb * 0.55 + light.ambientSky.rgb * 0.5 + kSunColor * 0.35 * sun;
        // Backlight: when looking towards the sun the haze glows (light scatters forwards)
        float towardSun = max(dot(forward, scene.sunDir.xyz), 0.0);
        lit += kSunColor * (pow(towardSun, 6.0) * 0.7) * sun;
        lit *= base;
    } else if (kind == kFirefly || kind == kFlame) {
        lit = base; // glows by itself
    } else {
        lit = base * (ambientLight(vec3(0.0, 1.0, 0.0)) + kSunColor * 0.9 * sun);
    }
    // Torches light fog, leaves and insects from all sides (thin, scattering) – once per particle
    if (kind != kFirefly && kind != kFlame) lit += base * pointLighting(center, vec3(0.0, 1.0, 0.0), 1.0, 1.0);

    vUV = c;
    vColor = lit;
    vAlpha = alpha;
    vKind = kind;
    vPhase = phase;
    vSeed = inParams.w;
    vFog = fogAmount(center); // like applyFog in common.glsl
    gl_Position = scene.viewProj * vec4(world, 1.0);
}
