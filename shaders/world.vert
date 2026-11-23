#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Vertex format from src/renderer/vulkan/Mesh.h; all world meshes already lie in world coordinates
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

void main() {
    vWorld = inPosition;
    vNormal = inNormal;
    vColor = inColor;
    gl_Position = scene.viewProj * vec4(inPosition, 1.0);
}
