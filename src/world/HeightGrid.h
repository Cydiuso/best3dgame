#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Hand-shaped terrain (editor, scene in "custom map" mode): a height grid over ±halfSize m around the origin, one point
// every kSpacing m – the same spacing as the fine grid of the terrain renderer (Terrain::kDetailSpacing), so every
// point lands exactly on a drawn one. Outside it continues flat (height at the edge).
struct HeightGrid {
    static constexpr float kSpacing = 2.5f; // m, like Terrain::kDetailSpacing

    float              halfSize = 256.0f; // m
    int                stride = 0;        // points per edge
    std::vector<float> heights;           // m, row by row (z, then x)

    void reset(float half, float base) {
        halfSize = std::clamp(half, 32.0f, 1200.0f);
        stride = (int)std::lround(2.0f * halfSize / kSpacing) + 1;
        halfSize = (float)(stride - 1) * kSpacing * 0.5f;
        heights.assign((size_t)stride * (size_t)stride, base);
    }
    float& at(int ix, int iz) { return heights[(size_t)iz * (size_t)stride + (size_t)ix]; }
    float  at(int ix, int iz) const { return heights[(size_t)iz * (size_t)stride + (size_t)ix]; }
    // Grid point (fractional) for a position in m
    float gridX(float x) const { return (x + halfSize) / kSpacing; }

    // Height at (x, z), bilinear between the points
    float sample(float x, float z) const {
        if (stride < 2) return 0.0f;
        const float gx = std::clamp(gridX(x), 0.0f, (float)(stride - 1));
        const float gz = std::clamp(gridX(z), 0.0f, (float)(stride - 1));
        const int ix = std::min((int)gx, stride - 2), iz = std::min((int)gz, stride - 2);
        const float fx = gx - (float)ix, fz = gz - (float)iz;
        const float a = at(ix, iz) + (at(ix + 1, iz) - at(ix, iz)) * fx;
        const float b = at(ix, iz + 1) + (at(ix + 1, iz + 1) - at(ix, iz + 1)) * fx;
        return a + (b - a) * fz;
    }
};
