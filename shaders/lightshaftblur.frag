#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Glättet das kleine Bild der Lichtstrahlen (src/renderer/passes/LightShaftRenderer.h). lightshafts.frag versetzt die
// Schritte je Pixel nach einem festen 4x4-Muster; gemittelt über 5x5 Pixel mit den Gewichten 1/2, 1, 1, 1, 1/2 je Achse
// zählt jede Stelle des Musters gleich viel – das Muster verschwindet ganz, die Körnung mit ihm. Ohne Rücksicht auf die
// Tiefe: was von ihr abhängt (Luft vor der Fläche, Länge des Lichtwegs), kommt erst beim Mischen je Bildpixel dazu.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 2) uniform sampler2D uRaw;

void main() {
    ivec2 size = textureSize(uRaw, 0);
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 sum = vec4(0.0);
    float weights = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            ivec2 p = clamp(at + ivec2(x, y), ivec2(0), size - 1);
            float w = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0);
            sum += w * texelFetch(uRaw, p, 0);
            weights += w;
        }
    outColor = sum / weights;
}
