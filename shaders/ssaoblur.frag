#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Smooths the ambient occlusion (AmbientOcclusion) over 4x4 pixels – exactly one period of the pattern in ssao.frag,
// which cancels out this way. Depth-aware: only neighbors at a similar distance count, edges (trunk in front of meadow)
// stay sharp.
// post.b.xy = texel of the image (UV)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uOcclusion; // r occlusion, g distance (m)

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
