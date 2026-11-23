#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "waterwaves.glsl"

// Pond, lakes and rivers (Terrain::buildWaterMesh): grid in world coordinates, raised and lowered with the wind waves
// here.
// Only the longer wave trains (from 0.8 m; the grid has 0.2 m) – water.frag shows the short ones alone via the normal.
// At the shore (shallow water) the waves run out flatter.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal; // xz = current (m/s, rivers), y = 1 visible (up to 2: turbulence), 0 discard (river mouth)
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec4 inRiver; // rivers: distance along (m), across the center (m), speed (m/s), white water 0..1 // r = water depth (m, negative under the shore), gb = position relative to the pond center (m)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal; // xz = current (m/s), y = height of the water level without waves (m)
layout(location = 2) out vec3 vColor;
layout(location = 3) out float vKeep; // < 0.5: discard the pixel (the lake surface lies there); 1..2: turbulence
layout(location = 4) out vec4 vRiver; // like inRiver

void main() {
    WaterWaves w = waterWaves(inPosition.xz, inColor.gb, scene.cameraPosTime.w, 0.75, 0.0);
    float shore = mix(0.3, 1.0, smoothstep(0.0, 0.6, inColor.r));
    vec3 lift = vec3(w.shift.x, w.height, w.shift.y) * shore;
    vec3 p = inPosition + lift;
    vWorld = p;
    vNormal = vec3(inNormal.x, inPosition.y, inNormal.z);
    vKeep = inNormal.y;
    vRiver = inRiver;
    vColor = vec3(inColor.r + lift.y, inColor.gb); // depth including the wave: the water line moves along
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
