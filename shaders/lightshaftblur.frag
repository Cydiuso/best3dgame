#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Smooths the small image of the light shafts (src/renderer/passes/LightShaftRenderer.h). lightshafts.frag offsets the
// steps per pixel by a fixed 4x4 pattern; averaged over 5x5 pixels with the weights 1/2, 1, 1, 1, 1/2 per axis every
// spot of the pattern counts equally – the pattern disappears completely, and the grain with it. Without regard to the
// depth: what depends on it (air in front of the surface, length of the light path) is only added when blending per
// image pixel.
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
