#pragma once

#include "math/Math.h"

// First-Person-Kamera: Position + Blickwinkel
struct Camera {
    Vec3  position;
    float yaw = 0, pitch = 0;
    float fovYDegrees = 75.0f;
    float zNear = 0.1f, zFar = 20000.0f; // m; fern genug für die Berge am Horizont (Reversed-Z, siehe perspectiveVk)

    Mat4 view() const { return fpsView(position, yaw, pitch); }
    Mat4 projection(float aspect) const { return perspectiveVk(radians(fovYDegrees), aspect, zNear, zFar); }
};
