#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Glättet das kleine Bild der Lichtstrahlen (src/renderer/passes/LightShaftRenderer.h). lightshafts.frag versetzt die
// Schritte je Pixel nach einem festen 4x4-Muster; gemittelt über 5x5 Pixel mit den Gewichten 1/2, 1, 1, 1, 1/2 je Achse
// zählt jede Stelle des Musters gleich viel – das Muster verschwindet ganz, die Körnung mit ihm. Es zählen nur Pixel
// in ähnlicher Tiefe: Licht hinter einem Stamm soll nicht auf den Stamm verschmieren.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 2) uniform sampler2D uRaw;

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    ivec2 size = textureSize(uRaw, 0);
    ivec2 at = ivec2(gl_FragCoord.xy);
    float here = viewDepth(textureLod(uSceneDepth, vUV, 0.0).r);
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            ivec2 p = clamp(at + ivec2(x, y), ivec2(0), size - 1);
            float there = viewDepth(textureLod(uSceneDepth, (vec2(p) + 0.5) / vec2(size), 0.0).r);
            float w = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0);
            w *= 1.0 - smoothstep(0.1, 0.3, abs(here - there) / min(here, there));
            sum += w * texelFetch(uRaw, p, 0).rgb;
            weights += w;
        }
    outColor = vec4(sum / max(weights, 1e-4), 0.0);
}
