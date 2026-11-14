#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in vec3 vAlbedo;
layout(location = 3) flat in float vSeed;
layout(location = 4) flat in float vOcclusion;
layout(location = 5) in float vSun; // Sonne (1 = frei), mit Raytracing je Ecke berechnet (grass.vert)

layout(location = 0) out vec4 outColor;

// Bei MSAA bestimmt Alpha, wie viele Abtastpunkte eines Pixels ein Halm abdeckt (Alpha-to-Coverage),
// dadurch werden die Halmkanten geglättet. Ohne MSAA wird hart bei halber Abdeckung abgeschnitten.
layout(constant_id = 0) const bool kAlphaToCoverage = false;

float rand(float n) { return fract(sin(n) * 43758.5453); }

// Anteil des Pixels, der auf einem Halm liegt (0..1): mehrere spitz zulaufende, leicht gebogene Halme pro
// Sprite. pixelWidth = Breite eines Pixels in uv.x
float bladeCoverage(vec2 uv, float seed, float pixelWidth) {
    float coverage = 0.0;
    for (int i = 0; i < 6; ++i) {
        float s = seed + float(i) * 13.17;
        float baseX  = 0.1 + 0.8 * rand(s);
        float height = 0.55 + 0.45 * rand(s + 1.3);
        float lean   = (rand(s + 2.7) - 0.5) * 0.6;
        float y = uv.y / height; // 0..1 entlang des Halms
        if (y >= 1.0) continue;
        float center = baseX + lean * y * y;
        float halfWidth = 0.055 * (1.0 - y);
        float inside = halfWidth - abs(uv.x - center); // > 0 innerhalb des Halms
        coverage = max(coverage, clamp(inside / pixelWidth + 0.5, 0.0, 1.0));
    }
    return coverage;
}

void main() {
    // Ableitungen vor jeder Verzweigung bilden (müssen in einheitlichem Kontrollfluss stehen)
    float pixelWidth = max(length(vec2(dFdx(vUV.x), dFdy(vUV.x))), 1e-5);
    float coverage = bladeCoverage(vUV, vSeed, pixelWidth);
    if (coverage < (kAlphaToCoverage ? 0.02 : 0.5)) discard;

    vec3 albedo = vAlbedo * mix(0.45, 1.25, vUV.y); // dunkel an der Wurzel, hell an der Spitze
    float sun = vSun;
    vec3 col = lighting(albedo, vec3(0.0, 1.0, 0.0), vOcclusion, sun);

    // Gegenlicht scheint durch die Halme
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    float backLight = pow(max(dot(-toCamera, scene.sunDir.xyz), 0.0), 4.0);
    col += albedo * kSunColor * backLight * 0.6 * vUV.y * vOcclusion * sun;

    outColor = vec4(finalColor(col, vWorld), kAlphaToCoverage ? coverage : 1.0);
}
