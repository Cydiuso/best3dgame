#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Legt das kleine Wolkenbild über das Hauptbild (Mischung: Farbe + Szene * Durchlässigkeit, siehe CloudRenderer).
// Von den vier nächsten Wolken-Pixeln zählen die mehr, deren Tiefe zu diesem Pixel passt – sonst färbten Wolken
// hinter einem Berg dessen Kante (Saum).
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 2) uniform sampler2D uClouds;

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    vec2 lowSize = vec2(textureSize(uClouds, 0));
    float here = viewDepth(textureLod(uSceneDepth, vUV, 0.0).r);
    vec2 g = vUV * lowSize - 0.5;
    vec2 base = floor(g), f = g - base;
    vec4 sum = vec4(0.0);
    float weights = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1);
        vec2 uv = (base + o + 0.5) / lowSize;
        float bilinear = (o.x > 0.5 ? f.x : 1.0 - f.x) * (o.y > 0.5 ? f.y : 1.0 - f.y);
        float there = viewDepth(textureLod(uSceneDepth, uv, 0.0).r);
        float w = bilinear / (0.02 + abs(here - there) / here) + 1e-4;
        sum += w * textureLod(uClouds, uv, 0.0);
        weights += w;
    }
    outColor = sum / weights;
}
