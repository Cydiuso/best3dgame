#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Bloom, upsampling (PostProcess): enlarge the smaller level smoothly with a 3x3 tent filter and add it onto the larger
// one (premultiplied blending, alpha 0). This way the largest level collects the glow of all levels: sharp near, very
// soft far.
// post.a.xy = size of a texel of the source (the smaller level, UV), post.a.z = weight of the source
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSource;

vec3 tap(float x, float y) { return textureLod(uSource, vUV + vec2(x, y) * post.a.xy, 0.0).rgb; }

void main() {
    vec3 sum = tap(0, 0) * 4.0;
    sum += (tap(-1, 0) + tap(1, 0) + tap(0, -1) + tap(0, 1)) * 2.0;
    sum += tap(-1, -1) + tap(1, -1) + tap(-1, 1) + tap(1, 1);
    outColor = vec4(sum / 16.0 * post.a.z, 0.0);
}
