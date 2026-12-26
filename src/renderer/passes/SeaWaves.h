#pragma once

// The waves of the sea of a screen in 2D (flat.frag, kind Water): a height field made of thousands of sine waves whose
// sizes and directions are spread as measured on a real sea under a light wind, each running at its own speed (deep
// water: long ones faster). The sum is an inverse Fourier transform on the CPU, small enough for every frame. Three
// square tiles that repeat without a seam hold waves of different size; together they never seem to repeat.
// The wind decides where they run: in a calm as many to the right as to the left, in a strong wind nearly all with it.
// Everything follows from time and wind: the same give the same sea, for every player and every test picture.

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// A number as the GPU stores it in 16 bits (flat below 0.00006, at most 65504)
inline uint16_t halfFloat(float v) {
    const uint32_t bits = std::bit_cast<uint32_t>(v), sign = (bits >> 16) & 0x8000u;
    const int32_t  exponent = (int32_t)((bits >> 23) & 0xFF) - 112;
    if (exponent <= 0) return (uint16_t)sign;
    if (exponent >= 31) return (uint16_t)(sign | 0x7BFFu);
    return (uint16_t)(sign | ((uint32_t)exponent << 10) | ((bits >> 13) & 0x3FFu));
}

class SeaWaves {
public:
    static constexpr int kSize = 128;   // texels of the side of a tile
    static constexpr int kLevels = 8;   // with its mipmaps down to 1 x 1
    static constexpr int kTiles = 3;
    static constexpr float kMeters[kTiles] = {89.0f, 23.0f, 5.3f}; // side of each tile (flat.frag kSeaTile)
    static constexpr size_t kTexelBytes = 8; // RGBA16F: height (m), slope along x and z, how much the crest is squeezed

    SeaWaves();
    // The tiles at this time (s) and wind (-1 left to 1 right), all levels of the first tile, then of the next (offset()
    // finds them)
    std::span<const std::byte> at(double time, float wind = 0);
    static size_t offset(int tile, int level); // bytes

    // Slopes that a level no longer shows (variance), summed over what a mipmap averages away: the finer waves make the
    // surface rough there
    float lostSlope(int tile, int level) const { return lost_[(size_t)tile][(size_t)level]; }

private:
    struct Half { // a wave as it was drawn by lot, and its share in the train to the right and in that to the left
        float re, im, right, left;
    };
    struct Wave { // one of the sine waves: k (1/m), its speed of turning (1/s) and its two halves at time 0
        uint32_t index, mirror;
        float    kx, kz, k, omega;
        Half     own, back;
        float    re = 0, im = 0, mirrorRe = 0, mirrorIm = 0; // under the present wind (blow)
    };
    struct Field { std::vector<float> re, im; };
    void transform(Field& f);
    void blow(float wind);
    void fill(int tile, double time);

    std::array<std::vector<Wave>, kTiles> waves_;
    std::array<std::array<float, kLevels>, kTiles> lost_{};
    Field heights_, shifts_, scratch_;
    std::vector<float> sharp_, level_, next_;
    std::vector<uint16_t> texels_;
    std::vector<float> turnRe_, turnIm_;
    std::vector<uint32_t> swapped_;
    double time_ = -1e300;
    float  wind_ = 0;
};
