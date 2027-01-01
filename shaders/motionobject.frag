#version 450

// See motionobject.vert
layout(location = 0) in vec3 vNow;
layout(location = 1) in vec3 vBefore;

layout(location = 0) out vec2 outMotion; // before - now, share of the width and height

void main() {
    outMotion = vBefore.z > 1e-6 ? (vBefore.xy / vBefore.z - vNow.xy / vNow.z) * 0.5 : vec2(0);
}
