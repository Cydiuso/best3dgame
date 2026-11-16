#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Glättet die Umgebungsverdeckung (AmbientOcclusion) über 4x4 Pixel – genau eine Periode des Musters in ssao.frag, das
// sich so aufhebt. Tiefenrichtig: nur Nachbarn in ähnlichem Abstand zählen, Kanten (Stamm vor Wiese) bleiben scharf.
// post.b.xy = Texel des Bilds (UV)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uOcclusion; // r Verdeckung, g Abstand (m)

void main() {
    vec2 center = textureLod(uOcclusion, vUV, 0.0).rg;
    float sum = 0.0, weights = 0.0;
    for (int y = -2; y < 2; ++y)
        for (int x = -2; x < 2; ++x) {
            vec2 s = textureLod(uOcclusion, vUV + vec2(x, y) * post.b.xy, 0.0).rg;
            float w = 1.0 / (0.02 + abs(s.g - center.g) / max(center.g, 0.1)) + 1e-4;
            sum += s.r * w;
            weights += w;
        }
    outColor = vec4(sum / weights, center.g, 0.0, 0.0);
}
