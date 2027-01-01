#version 450
#extension GL_GOOGLE_include_directive : require
#define MOTION_OBJECT
#include "motion.glsl"

// A thing that has moved by itself (MotionVectors), over the motion of what stands
layout(location = 0) in vec3 inPosition;

layout(location = 0) out vec3 vNow; // x, y, w of the clip space
layout(location = 1) out vec3 vBefore;

void main() {
    gl_Position = motion.now * vec4(inPosition, 1.0);
    vNow = gl_Position.xyw;
    vBefore = (motion.before * vec4(inPosition, 1.0)).xyw;
}
