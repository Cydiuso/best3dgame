#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Himmelsmaske der Lichtstrahlen (src/renderer/passes/LightShaftRenderer.h), so groß wie deren kleines Bild: wie viel
// Sonnenhimmel unter den 4x4 Pixeln dieses kleinen Pixels zu sehen ist (Anteil Himmel mal Durchlässigkeit der Wolken).
// lightshafts.frag geht darauf in Schritten Richtung Sonne und liest bilinear. Warum nicht direkt die Tiefe: einzelne
// Pixel im Laub kippen bei kleinster Bewegung zwischen Blatt und Himmel, die Strahlen zitterten dann in feinen Wellen.
// Gemittelt und gefiltert ändert sich die Maske stetig, wenn sich ein Ast verschiebt.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler2D uClouds; // feines Wolkenbild, a = Durchlässigkeit (> 1: Gelände davor)

void main() {
    vec2 texel = 1.0 / vec2(textureSize(uSceneDepth, 0));
    // Vier 2x2-Gruppen um die Mitte = 4x4 Pixel (Tiefe 0 = Himmel, Reversed-Z)
    float sky = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1) * 2.0 - 1.0;
        sky += dot(vec4(equal(textureGather(uSceneDepth, vUV + o * texel, 0), vec4(0.0))), vec4(1.0 / 16.0));
    }
    // Wolken: Durchlässigkeit; Markierung "Gelände davor" (> 1, auch halb hineingefiltert) zählt wie freier Himmel –
    // dort fehlt der Himmel ohnehin schon im Anteil
    if (light.shafts.y > 0.5) sky *= min(textureLod(uClouds, vUV, 0.0).a, 1.0);
    outColor = vec4(sky, 0.0, 0.0, 0.0);
}
