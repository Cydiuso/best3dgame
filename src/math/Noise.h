#pragma once

// Deterministic noise for world generation (same results for the same seed).

#include <cmath>
#include <cstdint>

// Lattice point -> random value 0..1
inline float hashToUnit(int32_t x, int32_t y, uint32_t seed = 0) {
    uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return (float)(h & 0xFFFFFFu) / (float)0xFFFFFFu;
}

// Smooth value noise 0..1 (lattice spacing 1)
inline float valueNoise(float x, float y, uint32_t seed = 0) {
    float fx = std::floor(x), fy = std::floor(y);
    int32_t ix = (int32_t)fx, iy = (int32_t)fy;
    float tx = x - fx, ty = y - fy;
    float u = tx * tx * (3.0f - 2.0f * tx);
    float v = ty * ty * (3.0f - 2.0f * ty);
    float a = hashToUnit(ix, iy, seed), b = hashToUnit(ix + 1, iy, seed);
    float c = hashToUnit(ix, iy + 1, seed), d = hashToUnit(ix + 1, iy + 1, seed);
    return std::lerp(std::lerp(a, b, u), std::lerp(c, d, u), v);
}

// Several octaves stacked, result 0..1 (mostly around 0.5)
inline float fbm(float x, float y, int octaves, uint32_t seed = 0) {
    float sum = 0, amp = 0.5f, norm = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * valueNoise(x, y, seed + (uint32_t)i);
        norm += amp;
        x = x * 2.03f + 17.1f;
        y = y * 2.03f + 9.7f;
        amp *= 0.5f;
    }
    return sum / norm;
}
