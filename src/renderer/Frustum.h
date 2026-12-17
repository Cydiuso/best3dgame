#pragma once

#include <cmath>

#include "math/Math.h"

// Planes of the view frustum from viewProj (Vulkan clip space: -w..w in x/y, 0..w in z); normals point inwards
struct Frustum {
    float planes[6][4];

    // withNear = false: no test against the near plane (z = 0) - for a shadow map drawn with depth clamp, where what
    // lies before it (towards the sun) still counts
    explicit Frustum(const Mat4& m, bool withNear = true) {
        auto row = [&](int r, float out[4]) {
            for (int c = 0; c < 4; ++c) out[c] = m.m[c * 4 + r];
        };
        float r0[4], r1[4], r2[4], r3[4];
        row(0, r0);
        row(1, r1);
        row(2, r2);
        row(3, r3);
        for (int c = 0; c < 4; ++c) {
            planes[0][c] = r3[c] + r0[c];
            planes[1][c] = r3[c] - r0[c];
            planes[2][c] = r3[c] + r1[c];
            planes[3][c] = r3[c] - r1[c];
            planes[4][c] = r2[c];
            planes[5][c] = r3[c] - r2[c];
        }
        for (auto& p : planes) {
            float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            for (float& v : p) v /= len;
        }
        if (!withNear) planes[4][0] = planes[4][1] = planes[4][2] = 0.0f, planes[4][3] = 1.0f; // (always inside)
    }

    bool sphereVisible(const Vec3& c, float radius) const {
        for (const auto& p : planes)
            if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] < -radius) return false;
        return true;
    }

    // Axis-aligned box lo..hi: invisible if its corner lying farthest "inside" is behind a plane
    bool boxVisible(const Vec3& lo, const Vec3& hi) const {
        for (const auto& p : planes) {
            const float x = p[0] >= 0 ? hi.x : lo.x, y = p[1] >= 0 ? hi.y : lo.y, z = p[2] >= 0 ? hi.z : lo.z;
            if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0) return false;
        }
        return true;
    }
};
