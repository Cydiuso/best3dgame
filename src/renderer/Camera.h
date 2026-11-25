#pragma once

#include <cmath>

#include "math/Math.h"

// First-person camera: position + view angles
struct Camera {
    Vec3  position;
    float yaw = 0, pitch = 0;
    float roll = 0; // radians: the picture tilted sideways around the view direction (camera graphs: shake, leaning)
    float fovYDegrees = 75.0f;
    float zNear = 0.1f, zFar = 20000.0f; // m; far enough for the mountains on the horizon (reversed-Z, see perspectiveVk)

    Mat4 view() const {
        const Mat4 level = fpsView(position, yaw, pitch);
        if (roll == 0) return level;
        Mat4 turn; // rotation around the view axis (z of the view space)
        turn.m[0] = turn.m[5] = std::cos(roll);
        turn.m[1] = std::sin(roll);
        turn.m[4] = -std::sin(roll);
        turn.m[10] = turn.m[15] = 1.0f;
        return turn * level;
    }
    Mat4 projection(float aspect) const { return perspectiveVk(radians(fovYDegrees), aspect, zNear, zFar); }
};
