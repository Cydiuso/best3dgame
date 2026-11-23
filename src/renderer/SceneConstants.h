#pragma once

#include "math/Math.h"

// Push constants for all world shaders (sky, terrain, trees, water).
// Must match the push_constant block in shaders/common.glsl. 128 bytes = guaranteed minimum.
struct SceneConstants {
    Mat4  viewProj;
    float cameraPosTime[4]; // xyz = camera, w = time in seconds
    float fogColor[4];      // rgb = horizon/fog color (linear), a = near plane of the camera (m)
    float sunDir[4];        // xyz = normalized direction to the sun, w = 1: SceneCopy has the depth in this frame
    float zenithColor[4];   // rgb = sky color at the top (linear), a = far plane of the camera (m)
    // (Near/far plane sit in otherwise unused components, because 128 bytes is the guaranteed maximum;
    //  the water shader uses them to convert depth buffer values into meters)
};
static_assert(sizeof(SceneConstants) == 128, "Layout must match common.glsl");
