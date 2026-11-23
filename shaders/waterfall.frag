#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

// Curtain of a waterfall (Terrain::buildWaterfallMesh), drawn after the water (transparent, without writing depth). As
// in many games (RiME, "Season"): a pattern that moves down with the water, foam with a hard edge in it – fits the
// painted style. The pattern runs in "flight time" coordinates: at the top the water falls slowly, at the bottom fast,
// so foam flakes are pulled into long strands towards the bottom as in a real fall.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // r = fallen distance (m), g = across -1..1, b = fall height (m; second layer negative)

layout(location = 0) out vec4 outColor;

void main() {
    const float kGravity = 9.81, kStart = 1.0; // m/s², speed at the edge (m/s)
    float t = scene.cameraPosTime.w;
    float drop = max(vColor.r, 0.0);
    float across = vColor.g;
    float height = abs(vColor.b);
    float layer = vColor.b < 0.0 ? 1.0 : 0.0;

    // Flight time up to here (s): equally spaced values are equally old water particles
    float flight = (sqrt(kStart * kStart + 2.0 * kGravity * drop) - kStart) / kGravity;
    float q = (flight - t * 0.55) * 3.2 + layer * 0.37;
    vec2 p = vec2(across * 5.0 + layer * 0.21, q);
    float blobs = latticeNoise(p) * 0.6 + latticeNoise(p * vec2(2.3, 2.1) + 11.0) * 0.4;
    float streaks = latticeNoise(vec2(across * 13.0 + layer * 3.0, q * 0.35)); // long strands across the fall
    float foamNoise = blobs * 0.65 + streaks * 0.35;

    // At the bottom (last 1.5 m) churned and whiter; at the top at the edge darker, smooth water
    float bottom = smoothstep(height - 1.5, height, drop);
    float foam = smoothstep(0.5 - 0.25 * bottom, 0.62 - 0.2 * bottom, foamNoise);
    foam = max(foam, smoothstep(0.4, 1.0, drop / max(height, 1.0)) * 0.35);

    // Edges frayed, coming out of the stones at the top, going away under the water level at the bottom
    float edge = 1.0 - smoothstep(0.6, 1.0, abs(across) + (blobs - 0.5) * 0.5);
    float lip = smoothstep(0.0, 0.3, drop);
    float below = 1.0 - smoothstep(height - 0.05, height + 0.25, drop);

    // Light: foam is light and matte, thin water also lets light through from behind (hence never fully dark)
    vec3 n = normalize(vNormal);
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    if (dot(n, toCamera) < 0.0) n = -n;
    float above = smoothstep(0.0, 0.1, scene.sunDir.y);
    float sun = sunVisibility(vWorld, n, 0.1) * above;
    float lit = (max(dot(n, scene.sunDir.xyz), 0.0) * 0.7 + 0.3) * sun;
    vec3 ambient = light.ambientSky.rgb;
    vec3 water = vec3(0.20, 0.28, 0.27) * (ambient * 1.1 + kSunColor * lit * 0.45);
    vec3 white = vec3(0.80, 0.85, 0.85) * (ambient * 1.2 + kSunColor * lit * 0.9);
    vec3 col = mix(water, white, foam);

    float alpha = mix(0.45, 0.95, foam) * edge * lip * below;
    if (alpha < 0.01) discard;
    outColor = vec4(finalColor(col, vWorld), alpha);
}
