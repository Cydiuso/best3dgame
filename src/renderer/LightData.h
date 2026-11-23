#pragma once

#include "math/Math.h"

// Point light (torch, campfire, spell ...) for one frame. The game puts the list together per frame (game/TorchFire),
// the renderer assigns the lights to the clusters (lighting/LightClusters) and every lit shader adds them
// (pointLighting in shaders/common.glsl).
struct PointLight {
    Vec3  position;    // m
    float radius = 8;  // m: the light reaches up to here, fading softly to 0 (smaller = cheaper)
    Vec3  color;       // linear, already multiplied by the strength (torch about (1, 0.5, 0.2) * 3)
    int   shadow = -1; // reserved for later (rooms, caves): index of a shadow source, -1 = casts no shadow
};
