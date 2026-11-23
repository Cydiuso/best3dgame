#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Sky mask of the light shafts (src/renderer/passes/LightShaftRenderer.h), as large as their small image: how much
// sunlit sky can be seen under the 4x4 pixels of this small pixel (share of sky times transmittance of the clouds).
// lightshafts.frag walks on it in steps towards the sun and reads bilinearly. Why not the depth directly: single pixels
// in the leaves flip between leaf and sky at the slightest movement, the shafts would then tremble in fine waves.
// Averaged and filtered, the mask changes continuously when a branch moves.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler2D uClouds; // fine cloud image, a = transmittance (> 1: terrain in front)

void main() {
    vec2 texel = 1.0 / vec2(textureSize(uSceneDepth, 0));
    // Four 2x2 groups around the center = 4x4 pixels (depth 0 = sky, reversed-Z)
    float sky = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1) * 2.0 - 1.0;
        sky += dot(vec4(equal(textureGather(uSceneDepth, vUV + o * texel, 0), vec4(0.0))), vec4(1.0 / 16.0));
    }
    // Clouds: transmittance; the marker "terrain in front" (> 1, also half filtered in) counts like free sky – the sky
    // is already missing in the share there anyway
    if (light.shafts.y > 0.5) sky *= min(textureLod(uClouds, vUV, 0.0).a, 1.0);
    outColor = vec4(sky, 0.0, 0.0, 0.0);
}
