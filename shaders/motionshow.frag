#version 450
#extension GL_GOOGLE_include_directive : require
#include "motion.glsl"

// Motion vectors as colours (MotionVectors::show): the byte of the picture is 128 + 4 per pixel it has moved
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D motionImage;

void main() {
    vec2 moved = -texture(motionImage, vUV).xy * motion.size.xy;
    vec3 c = clamp(vec3(moved * 4.0 + 128.0, 128.0) / 255.0, 0.0, 1.0);
    // (the target turns light into sRGB: undone, so the bytes are the numbers)
    outColor = vec4(mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045))), 1.0);
}
