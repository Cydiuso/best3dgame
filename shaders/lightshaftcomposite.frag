#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Legt das kleine Bild der Lichtstrahlen auf das Hauptbild (addiert, src/renderer/passes/LightShaftRenderer.h). Wie bei
// den Wolken (cloudcomposite.frag) zählen von den vier nächsten kleinen Pixeln die mit passender Tiefe mehr – sonst
// leuchtete das Licht hinter einem Ast als Saum auf den Ast.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 3) uniform sampler2D uShafts; // geglättet (lightshaftblur.frag)

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    vec2 lowSize = vec2(textureSize(uShafts, 0));
    float here = viewDepth(textureLod(uSceneDepth, vUV, 0.0).r);
    vec2 g = vUV * lowSize - 0.5;
    vec2 base = floor(g), f = g - base;
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1);
        vec2 uv = (base + o + 0.5) / lowSize;
        float bilinear = (o.x > 0.5 ? f.x : 1.0 - f.x) * (o.y > 0.5 ? f.y : 1.0 - f.y);
        float there = viewDepth(textureLod(uSceneDepth, uv, 0.0).r);
        float w = bilinear / (0.02 + abs(here - there) / here) + 1e-4;
        sum += w * textureLod(uShafts, uv, 0.0).rgb;
        weights += w;
    }
    outColor = vec4(grade(sum / weights), 0.0); // Alpha 0: nur addieren (grade ist linear)
}
