#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Models from files (ModelRenderer): one mesh per model in model coordinates, one instance per placement with foot
// point and rotation. Vertex format ModelVertex (src/renderer/ModelData.h), instances GpuModelInstance
// (ModelRenderer.cpp). Also for the depth image of the sun (without a fragment shader; set 0 is not read here).
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec4 inUvFlags;   // uv, z textures (kMap* bits), w 1 = color of the instance
layout(location = 4) in vec4 inPlacement; // instance: xyz foot point (m), w rotation about the vertical axis (radians)
layout(location = 5) in vec4 inTint;      // instance: rgb color (linear) for vertices with instance color, a size
layout(location = 6) in vec4 inTangent;   // xyz tangent (direction of u), w ±1 direction of the bitangent

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;
layout(location = 3) out vec4 vUvFlags;
layout(location = 4) out vec4 vTangent;

// Rotation about y like rotY in src/models/ModelKit.h (view direction): x' = c x - s z, z' = s x + c z
vec3 turn(vec3 p, float c, float s) { return vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z); }

void main() {
    float c = cos(inPlacement.w), s = sin(inPlacement.w);
    vWorld = inPlacement.xyz + turn(inPosition * inTint.a, c, s);
    vNormal = turn(inNormal, c, s);
    vTangent = vec4(turn(inTangent.xyz, c, s), inTangent.w);
    // The instance color replaces the base color, the material in the red channel stays
    float material = floor(inColor.r * 0.5);
    vColor = inUvFlags.w > 0.5 ? vec3(inTint.r + 2.0 * material, inTint.gb) : inColor;
    vUvFlags = inUvFlags;
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
