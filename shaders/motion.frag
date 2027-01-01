#version 450
#extension GL_GOOGLE_include_directive : require
#include "motion.glsl"

// Motion of everything that stands in the world: from the depth of a pixel to where that place was in the picture before
// (MotionVectors). What moves by itself is drawn over it (motionobject.vert)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec2 outMotion; // before - now, share of the width and height

layout(set = 0, binding = 0) uniform sampler2D depthImage;

void main() {
    float depth = texelFetch(depthImage, ivec2(gl_FragCoord.xy), 0).r;
    outMotion = vec2(0);
    if (depth <= 0.0 && motion.look.z > 0.0) return;
    vec2 ndc = vUV * 2.0 - 1.0;
    vec4 was = motion.back * vec4(ndc, depth, 1.0);
    if (was.w <= 1e-6) return; // (it was behind the eye)
    outMotion = (was.xy / was.w - (ndc - motion.look.xy)) * 0.5;
}
