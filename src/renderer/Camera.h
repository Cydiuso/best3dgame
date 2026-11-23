#pragma once

#include "math/Math.h"

// First-person camera: position + view angles
struct Camera {
    Vec3  position;
    float yaw = 0, pitch = 0;
    float fovYDegrees = 75.0f;
    float zNear = 0.1f, zFar = 20000.0f; // m; far enough for the mountains on the horizon (reversed-Z, see perspectiveVk)

    Mat4 view() const { return fpsView(position, yaw, pitch); }
    Mat4 projection(float aspect) const { return perspectiveVk(radians(fovYDegrees), aspect, zNear, zFar); }
};
