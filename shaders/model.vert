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
layout(location = 4) in vec4 inPlacement; // instance: xyz foot point (m), w opacity (-1 for opaque draws)
layout(location = 5) in vec4 inTint;      // instance: rgb color (linear) for vertices with instance color, a size
layout(location = 6) in vec4 inTangent;   // xyz tangent (direction of u), w ±1 direction of the bitangent
layout(location = 7) in vec4 inTurn;      // instance: its rotation as a quaternion (renderer/ModelData.h modelRotation)

layout(location = 8) in float inParallaxScale;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;
layout(location = 3) out vec4 vUvFlags;
layout(location = 4) out vec4 vTangent;
layout(location = 5) flat out float vOpacity;

// Rotation by the quaternion of the instance (like rotate() in src/math/Math.h)
vec3 turn(vec3 p) {
    vec3 t = 2.0 * cross(inTurn.xyz, p);
    return p + inTurn.w * t + cross(inTurn.xyz, t);
}

void main() {
    vWorld = inPlacement.xyz + turn(inPosition * inTint.a);
    vOpacity = inPlacement.w;
    vNormal = turn(inNormal);
    vTangent = vec4(turn(inTangent.xyz), inTangent.w);
    // The instance color replaces the base color, the material in the red channel stays
    float material = floor(inColor.r * 0.5);
    vColor = inUvFlags.w > 0.5 ? vec3(inTint.r + 2.0 * material, inTint.gb) : inColor;
    vUvFlags = vec4(inUvFlags.xyz, inParallaxScale);
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
