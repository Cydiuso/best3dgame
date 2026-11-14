#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // r = Wassertiefe 0 (Ufer) .. 1 (tief)

layout(location = 0) out vec4 outColor;

// Animierte Wellenhöhe aus mehreren wandernden Rauschschichten
float waveHeight(vec2 p, float t) {
    return valueNoise(p * 0.9 + vec2(t * 0.35, t * 0.22)) * 0.6
         + valueNoise(p * 2.3 - vec2(t * 0.28, -t * 0.40)) * 0.3
         + valueNoise(p * 5.1 + vec2(-t * 0.50, t * 0.30)) * 0.1;
}

void main() {
    float t = scene.cameraPosTime.w;
    vec2 p = vWorld.xz;

    // Normale aus dem Gefälle der Wellen
    const float e = 0.05;
    float h0 = waveHeight(p, t);
    float hx = waveHeight(p + vec2(e, 0.0), t);
    float hz = waveHeight(p + vec2(0.0, e), t);
    vec3 n = normalize(vec3(-(hx - h0) / e * 0.25, 1.0, -(hz - h0) / e * 0.25));

    vec3 toCamera = scene.cameraPosTime.xyz - vWorld;
    vec3 v = normalize(toCamera);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // Flach am Rand grünlich-trüb, in der Mitte dunkel
    float depth = vColor.r;
    vec3 body = mix(vec3(0.07, 0.14, 0.08), vec3(0.015, 0.05, 0.05), depth);

    // Spiegelung des Himmels, stärker bei flachem Blickwinkel (Fresnel)
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(n, v), 0.0), 5.0);
    vec3 col = mix(body, skyColor(r), fresnel);

    // Sonnenglitzern
    col += kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 400.0) * 4.0 * sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05);

    float alpha = clamp(mix(0.45, 0.92, depth) + fresnel, 0.0, 1.0);
    outColor = vec4(finalColor(col, vWorld), alpha);
}
