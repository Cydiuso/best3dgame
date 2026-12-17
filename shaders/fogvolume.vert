#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// A box of mist (FogVolumeInstance, ParticleRenderer::recordFog): its 12 triangles from the vertex index, no mesh.
// Both sides are drawn; fogvolume.frag keeps only the far side of the box in every pixel (the exit of the view ray)
layout(location = 0) in vec4 iCenterYaw;   // xyz middle of the box (m), w = yaw (radians)
layout(location = 1) in vec4 iHalfDensity; // xyz half extents along its own axes (m), w = optical depth top to bottom
layout(location = 2) in vec4 iColor;       // rgb linear

layout(location = 0) out vec3 vWorld;
layout(location = 1) flat out vec4 vCenterYaw;
layout(location = 2) flat out vec4 vHalfDensity;
layout(location = 3) flat out vec3 vColor;

// Corners: bit 0 = +x, bit 1 = +y, bit 2 = +z (as the editor draws the edges of a volume); two triangles per side
const int kCorners[36] = int[36](0, 2, 6, 0, 6, 4,   1, 3, 7, 1, 7, 5,   0, 1, 5, 0, 5, 4,
                                 2, 3, 7, 2, 7, 6,   0, 1, 3, 0, 3, 2,   4, 5, 7, 4, 7, 6);

void main() {
    int i = kCorners[gl_VertexIndex];
    vec3 local = vec3((i & 1) != 0 ? 1.0 : -1.0, (i & 2) != 0 ? 1.0 : -1.0, (i & 4) != 0 ? 1.0 : -1.0) * iHalfDensity.xyz;
    float c = cos(iCenterYaw.w), s = sin(iCenterYaw.w);
    vWorld = iCenterYaw.xyz + vec3(c * local.x - s * local.z, local.y, s * local.x + c * local.z);
    vCenterYaw = iCenterYaw;
    vHalfDensity = iHalfDensity;
    vColor = iColor.rgb;
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
