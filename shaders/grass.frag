#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in vec3 vAlbedo;
layout(location = 3) flat in float vSeed;
layout(location = 4) flat in float vOcclusion;

layout(location = 0) out vec4 outColor;

float rand(float n) { return fract(sin(n) * 43758.5453); }

// 1 auf einem Halm, sonst 0: mehrere spitz zulaufende, leicht gebogene Halme pro Sprite
float bladeMask(vec2 uv, float seed) {
    float mask = 0.0;
    for (int i = 0; i < 6; ++i) {
        float s = seed + float(i) * 13.17;
        float baseX  = 0.1 + 0.8 * rand(s);
        float height = 0.55 + 0.45 * rand(s + 1.3);
        float lean   = (rand(s + 2.7) - 0.5) * 0.6;
        float y = uv.y / height; // 0..1 entlang des Halms
        if (y >= 1.0) continue;
        float center = baseX + lean * y * y;
        float halfWidth = 0.055 * (1.0 - y);
        mask = max(mask, step(abs(uv.x - center), halfWidth));
    }
    return mask;
}

void main() {
    if (bladeMask(vUV, vSeed) < 0.5) discard;

    vec3 albedo = vAlbedo * mix(0.45, 1.25, vUV.y); // dunkel an der Wurzel, hell an der Spitze
    vec3 col = lighting(albedo, vec3(0.0, 1.0, 0.0), vOcclusion);

    // Gegenlicht scheint durch die Halme
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    float backLight = pow(max(dot(-toCamera, scene.sunDir.xyz), 0.0), 4.0);
    col += albedo * kSunColor * backLight * 0.6 * vUV.y * vOcclusion;

    outColor = vec4(applyFog(col, vWorld), 1.0);
}
