#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Bloom, downsampling (PostProcess): halves the source with 13 samples (Jimenez, "Next Generation Post Processing in
// Call of Duty: Advanced Warfare", 2014) – smooth and without the flicker of a simple 2x2 average.
// post.a.xy = size of a texel of the source (UV), post.a.z = 1: first level from the HDR image
// post.b.x = threshold (linear brightness), post.b.y = width of the soft transition around it
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSource;

// NaN/infinity (a faulty shader) counts as black – otherwise a pixel would grow into a huge glowing spot
vec3 tap(float x, float y) {
    vec3 c = textureLod(uSource, vUV + vec2(x, y) * post.a.xy, 0.0).rgb;
    return any(isnan(c)) || any(isinf(c)) ? vec3(0.0) : c;
}

// Karis average: bright single pixels (sun glitter on the water, sparks) count less, otherwise the glow flickers when
// they jump from pixel to pixel
float karis(vec3 c) { return 1.0 / (1.0 + luminance(c)); }

void main() {
    vec3 a = tap(-2, -2), b = tap(0, -2), c = tap(2, -2);
    vec3 d = tap(-1, -1), e = tap(1, -1);
    vec3 f = tap(-2, 0), g = tap(0, 0), h = tap(2, 0);
    vec3 i = tap(-1, 1), j = tap(1, 1);
    vec3 k = tap(-2, 2), l = tap(0, 2), m = tap(2, 2);
    // Five overlapping 2x2 blocks: the middle one counts half, the four corners one eighth each
    vec3 groups[5] = vec3[5]((d + e + i + j) * 0.25, (a + b + f + g) * 0.25, (b + c + g + h) * 0.25,
                             (f + g + k + l) * 0.25, (g + h + l + m) * 0.25);
    const float kWeights[5] = float[5](0.5, 0.125, 0.125, 0.125, 0.125);
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    for (int n = 0; n < 5; ++n) {
        float w = kWeights[n] * (post.a.z > 0.5 ? karis(groups[n]) : 1.0);
        sum += groups[n] * w;
        weights += w;
    }
    vec3 color = sum / weights;
    if (post.a.z > 0.5) {
        // Only what is brighter than the threshold glows over; soft transition (quadratic) instead of a hard edge
        color = min(color, vec3(64.0)); // protection against single extreme values
        float peak = max(max(color.r, color.g), color.b);
        float knee = post.b.y;
        float soft = clamp(peak - post.b.x + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-5);
        color *= max(soft, peak - post.b.x) / max(peak, 1e-5);
    }
    outColor = vec4(color, 1.0);
}
