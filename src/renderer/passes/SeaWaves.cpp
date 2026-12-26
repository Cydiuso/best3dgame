// The waves of the sea (see SeaWaves.h). The method is Tessendorf's ("Simulating Ocean Water", 2001)
#include "renderer/passes/SeaWaves.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

#include "math/Random.h"

namespace {

constexpr int    kN = SeaWaves::kSize;
constexpr float  kGravity = 9.81f;
constexpr float  kLongest = 17.0f; // m, the length of the waves that carry most of the swell
constexpr float  kSteepness = 0.0070f; // variance of the slopes per factor e of wavelength: a light wind
constexpr float  kCalm = 0.22f; // how much less of it the short waves get: ripples as steep as the swell look restless
constexpr float  kPace = 0.8f;  // the time of the sea against that of the clock: slower waves read as larger ones
constexpr float  kSharpen = 0.85f; // 0: round waves, 1: as pointed as they get before they break
constexpr float  kPi = std::numbers::pi_v<float>;
constexpr float  kFinest = 0.62f; // up to this share of the finest wave a tile could hold it takes them: rounder ones only
constexpr int    kUsed = (int)(kFinest * (float)(kN / 2)) + 1; // columns of either sign with waves in them

constexpr float  kSideways = 0.57f; // rad, how far the two trains turn from straight sideways towards the viewer
constexpr float  kFollow = 0.47f;   // share of the waves that a strong wind takes from the train against it (0.5: all)

// Where the waves run to: one train to the right, one to the left, both partly towards the viewer (-z). A single one along
// the view would lie as stripes across the picture, straight across it as lines that meet at the horizon. Returns the
// share of this direction in each train, 1 over the full circle
struct Shares { float right, left; };
Shares spread(float kx, float kz, float k) {
    const float angle = std::atan2(kz, kx);
    auto train = [&](float middle, float narrow) {
        return std::pow(std::abs(std::cos(0.5f * (angle - middle))), narrow); // (abs: the same after a full turn)
    };
    // (the short ones run in all directions, the long ones keep theirs)
    const float narrow = std::clamp(14.0f * std::pow(k * kLongest / (2 * kPi), -0.45f), 2.0f, 14.0f);
    // integral of cos^n(a / 2) over the circle, close enough for n = 2 .. 14
    const float whole = 2 * std::sqrt(2 * kPi / (narrow + 0.65f));
    return {train(-kSideways, narrow) / whole, train(kSideways - kPi, narrow) / whole};
}

// Cosine and sine of a full turn times x (0..1), off by less than 0.0002: far cheaper than the exact ones, and thousands
// of waves ask for them in every picture
struct Turned { float c, s; };
Turned turned(float x) {
    // The sine of the nearest half turn as a polynomial; the cosine is the sine a quarter later
    auto sine = [](float t) { // t: turns, -0.25 .. 1.25
        t -= t > 0.5f ? 1.0f : 0.0f;              // -0.5 .. 0.75 -> about -0.5 .. 0.5
        const float half = t > 0.25f ? 0.5f - t : (t < -0.25f ? -0.5f - t : t); // the same sine within a quarter turn
        const float a = half * 2 * kPi, b = a * a;
        return a * (1.0f + b * (-0.1666666f + b * (0.0083330f - b * 0.0001950f)));
    };
    return {sine(x + 0.25f), sine(x)};
}

// Numbers as halfFloat, many at a time and without a branch
void halfFloats(const float* from, uint16_t* to, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const uint32_t bits = std::bit_cast<uint32_t>(from[i]);
        int32_t size = (int32_t)((bits & 0x7FFFFFFFu) >> 13) - (112 << 10);
        size &= ~((size - 1024) >> 31); // (0 below the smallest number)
        size = std::min(size, 0x7BFF);
        to[i] = (uint16_t)(((bits >> 16) & 0x8000u) | (uint32_t)size);
    }
}

// The next mipmap of n x n texels of four numbers: the mean of two by two
void halve(const float* from, float* to, int n) {
    const int line = 4 * n;
    for (int y = 0; y < n / 2; ++y, from += line)
        for (int x = 0; x < n / 2; ++x, from += 8, to += 4)
            for (int c = 0; c < 4; ++c) to[c] = 0.25f * (from[c] + from[c + 4] + from[c + line] + from[c + line + 4]);
}

} // namespace

size_t SeaWaves::offset(int tile, int level) {
    size_t texels = 0;
    for (int l = 0; l < kLevels; ++l) texels += (size_t)(kN >> l) * (size_t)(kN >> l);
    texels *= (size_t)tile;
    for (int l = 0; l < level; ++l) texels += (size_t)(kN >> l) * (size_t)(kN >> l);
    return texels * kTexelBytes;
}

SeaWaves::SeaWaves() {
    const size_t cells = (size_t)kN * kN;
    for (Field* f : {&heights_, &shifts_, &scratch_}) {
        f->re.assign(cells, 0.0f);
        f->im.assign(cells, 0.0f);
    }
    sharp_.resize(cells);
    level_.resize(cells * 4);
    next_.resize(cells * 4);
    texels_.resize(offset(kTiles, 0) / sizeof(uint16_t));
    for (int i = 0; i < kN / 2; ++i) {
        turnRe_.push_back(std::cos(2 * kPi * (float)i / (float)kN));
        turnIm_.push_back(std::sin(2 * kPi * (float)i / (float)kN));
    }
    const int bitCount = std::countr_zero((unsigned)kN);
    for (uint32_t i = 0; i < (uint32_t)kN; ++i) {
        uint32_t r = 0;
        for (int b = 0; b < bitCount; ++b) r |= ((i >> b) & 1u) << (bitCount - 1 - b);
        swapped_.push_back(r);
    }

    Random random(20261224);
    auto gauss = [&] {
        const float u = std::max(random.uniform(), 1e-7f);
        return std::sqrt(-2 * std::log(u)) * std::cos(2 * kPi * random.uniform());
    };
    const float peak = 2 * kPi / kLongest;
    float from = 0;
    for (int tile = 0; tile < kTiles; ++tile) {
        // Each tile takes the waves it can still draw round, the next one goes on where it ends
        const float step = 2 * kPi / kMeters[tile], to = kFinest * step * (float)(kN / 2);
        std::vector<float> re((size_t)kN * kN), im(re.size());
        std::vector<Shares> shares(re.size());
        for (int row = 0; row < kN; ++row)
            for (int col = 0; col < kN; ++col) {
                const size_t i = (size_t)row * kN + (size_t)col;
                const float a = gauss(), b = gauss();
                const float kx = step * (float)(col < kN / 2 ? col : col - kN), kz = step * (float)(row < kN / 2 ? row : row - kN);
                const float k = std::sqrt(kx * kx + kz * kz);
                if (k <= std::max(from, 0.5f * step) || k > to) continue;
                const float energy = kSteepness * std::pow(k, -4.0f) * std::pow(std::max(k / peak, 1.0f), -kCalm) * std::exp(-1.25f * (peak / k) * (peak / k));
                const float size = std::sqrt(energy * step * step) * 0.5f;
                re[i] = size * a;
                im[i] = size * b;
                shares[i] = spread(kx, kz, k);
            }
        for (int row = 0; row < kN; ++row)
            for (int col = 0; col < kN; ++col) {
                const size_t i = (size_t)row * kN + (size_t)col;
                const size_t m = (size_t)((kN - row) % kN) * kN + (size_t)((kN - col) % kN);
                if (m <= i || (re[i] == 0 && re[m] == 0)) continue; // (a wave and its mirror are worked out together)
                const float kx = step * (float)(col < kN / 2 ? col : col - kN), kz = step * (float)(row < kN / 2 ? row : row - kN);
                const float k = std::sqrt(kx * kx + kz * kz);
                waves_[(size_t)tile].push_back({(uint32_t)i, (uint32_t)m, kx, kz, k, std::sqrt(kGravity * k),
                                              {re[i], im[i], shares[i].right, shares[i].left}, {re[m], im[m], shares[m].right, shares[m].left}});
            }
        from = to;
    }
    blow(0);

    // What each level loses, measured at one moment (over a whole tile it hardly changes)
    for (int tile = 0; tile < kTiles; ++tile) {
        fill(tile, 0);
        std::array<float, kLevels> kept{};
        for (int l = 0; l < kLevels; ++l) {
            const int n = kN >> l;
            double sum = 0;
            for (int i = 0; i < n * n; ++i) sum += level_[(size_t)i * 4 + 1] * level_[(size_t)i * 4 + 1] + level_[(size_t)i * 4 + 2] * level_[(size_t)i * 4 + 2];
            kept[(size_t)l] = (float)(sum / (n * n));
            halve(level_.data(), next_.data(), n);
            std::swap(level_, next_);
        }
        for (int l = 0; l < kLevels; ++l) lost_[(size_t)tile][(size_t)l] = std::max(kept[0] - kept[(size_t)l], 0.0f);
    }
}

// The inverse transform of a square field, not divided by its size: columns, turned over, columns again. The result lies
// turned over twice, the right way round. A few columns are worked on side by side: the compiler makes wide instructions of
// it, and they stay in the fastest memory of the processor
void SeaWaves::transform(Field& f) {
    constexpr int kBeside = 16;
    alignas(64) float re[kN][kBeside], im[kN][kBeside];
    for (int pass = 0; pass < 2; ++pass) {
        for (int left = 0; left < kN; left += kBeside) {
            float* outRe = scratch_.re.data() + (size_t)left * kN;
            float* outIm = scratch_.im.data() + (size_t)left * kN;
            // (at first the columns between the longest waves to the right and to the left are empty)
            if (pass == 0 && left >= kUsed && left + kBeside <= kN - kUsed) {
                std::fill_n(outRe, kN * kBeside, 0.0f);
                std::fill_n(outIm, kN * kBeside, 0.0f);
                continue;
            }
            for (int row = 0; row < kN; ++row) {
                const size_t from = (size_t)swapped_[(size_t)row] * kN + (size_t)left;
                std::copy_n(f.re.data() + from, kBeside, re[row]);
                std::copy_n(f.im.data() + from, kBeside, im[row]);
            }
            for (int span = 1; span < kN; span *= 2)
                for (int start = 0; start < kN; start += 2 * span)
                    for (int j = 0; j < span; ++j) {
                        const float c = turnRe_[(size_t)(j * (kN / 2 / span))], s = turnIm_[(size_t)(j * (kN / 2 / span))];
                        float *ar = re[start + j], *ai = im[start + j], *br = re[start + j + span], *bi = im[start + j + span];
                        for (int x = 0; x < kBeside; ++x) {
                            const float r = br[x] * c - bi[x] * s, i = br[x] * s + bi[x] * c;
                            br[x] = ar[x] - r;
                            bi[x] = ai[x] - i;
                            ar[x] += r;
                            ai[x] += i;
                        }
                    }
            for (int x = 0; x < kBeside; ++x)
                for (int row = 0; row < kN; ++row) {
                    outRe[(size_t)x * kN + (size_t)row] = re[row][x];
                    outIm[(size_t)x * kN + (size_t)row] = im[row][x];
                }
        }
        std::swap(f.re, scratch_.re);
        std::swap(f.im, scratch_.im);
    }
}

// How high each wave stands under this wind: the energy moves between the two trains, the sea as a whole stays as rough
void SeaWaves::blow(float wind) {
    wind_ = wind;
    const float right = 0.5f + kFollow * std::clamp(wind, -1.0f, 1.0f);
    for (std::vector<Wave>& tile : waves_)
        for (Wave& w : tile) {
            const float own = std::sqrt(right * w.own.right + (1 - right) * w.own.left);
            const float back = std::sqrt(right * w.back.right + (1 - right) * w.back.left);
            w.re = own * w.own.re;
            w.im = own * w.own.im;
            w.mirrorRe = back * w.back.re;
            w.mirrorIm = back * w.back.im;
        }
}

// A tile at this time into level_ (4 numbers per texel)
void SeaWaves::fill(int tile, double time) {
    // Two real fields travel in one transform, as its real and its imaginary part: the height with how much the crests
    // are squeezed, and the shift along x with that along z
    // (the ripples of the finest tile stay round: too small to see it)
    const bool pointed = tile + 1 < kTiles;
    for (Field* f : {&heights_, &shifts_}) {
        std::ranges::fill(f->re, 0.0f);
        std::ranges::fill(f->im, 0.0f);
    }
    auto put = [](Field& f, size_t i, float aRe, float aIm, float bRe, float bIm) { // a + i b
        f.re[i] = aRe - bIm;
        f.im[i] = aIm + bRe;
    };
    for (const Wave& w : waves_[(size_t)tile]) {
        const double turns = (double)w.omega * (kPace / (2 * std::numbers::pi)) * time;
        const auto [c, s] = turned((float)(turns - std::floor(turns)));
        // h(k) = h0(k) e^(-iwt) + conj(h0(-k)) e^(iwt): both run the way of their k. h(-k) is its mirror image
        const float re = w.re * c + w.im * s + w.mirrorRe * c + w.mirrorIm * s;
        const float im = w.im * c - w.re * s + w.mirrorRe * s - w.mirrorIm * c;
        put(heights_, w.index, re, im, re * w.k, im * w.k);
        put(heights_, w.mirror, re, -im, re * w.k, -im * w.k);
        if (!pointed) continue;
        // the shift that makes crests pointed and troughs wide: -i k/|k| h
        const float x = kSharpen * w.kx / w.k, z = kSharpen * w.kz / w.k;
        put(shifts_, w.index, im * x, -re * x, im * z, -re * z);
        put(shifts_, w.mirror, im * x, re * x, im * z, re * z);
    }
    transform(heights_);
    if (pointed) transform(shifts_);

    const float texel = kMeters[tile] / (float)kN;
    for (int row = 0; row < kN; ++row)
        for (int col = 0; col < kN; ++col) {
            const size_t i = (size_t)row * kN + (size_t)col;
            if (!pointed) {
                sharp_[i] = heights_.re[i];
                level_[i * 4 + 3] = heights_.im[i];
                continue;
            }
            const float x = (float)col + shifts_.re[i] / texel + (float)(4 * kN), z = (float)row + shifts_.im[i] / texel + (float)(4 * kN);
            const int x0 = (int)x, z0 = (int)z;
            const float fx = x - (float)x0, fz = z - (float)z0;
            const size_t a = (size_t)(z0 & (kN - 1)) * kN, b = (size_t)((z0 + 1) & (kN - 1)) * kN;
            const size_t l = (size_t)(x0 & (kN - 1)), r = (size_t)((x0 + 1) & (kN - 1));
            auto moved = [&](const std::vector<float>& h) {
                return (h[a + l] * (1 - fx) + h[a + r] * fx) * (1 - fz) + (h[b + l] * (1 - fx) + h[b + r] * fx) * fz;
            };
            sharp_[i] = moved(heights_.re);
            level_[i * 4 + 3] = moved(heights_.im); // (the squeeze moves with its crest)
        }
    const float across = 0.5f / texel;
    for (int row = 0; row < kN; ++row)
        for (int col = 0; col < kN; ++col) {
            const size_t i = (size_t)row * kN + (size_t)col, line = (size_t)row * kN;
            float* to = level_.data() + i * 4;
            to[0] = sharp_[i];
            to[1] = across * (sharp_[line + (size_t)((col + 1) & (kN - 1))] - sharp_[line + (size_t)((col - 1) & (kN - 1))]);
            to[2] = across * (sharp_[(size_t)((row + 1) & (kN - 1)) * kN + (size_t)col] - sharp_[(size_t)((row - 1) & (kN - 1)) * kN + (size_t)col]);
        }
}

std::span<const std::byte> SeaWaves::at(double time, float wind) {
    if (time != time_ || wind != wind_) {
        time_ = time;
        if (wind != wind_) blow(wind);
        for (int tile = 0; tile < kTiles; ++tile) {
            fill(tile, time);
            uint16_t* out = texels_.data() + offset(tile, 0) / sizeof(uint16_t);
            for (int l = 0; l < kLevels; ++l) {
                const int n = kN >> l;
                halfFloats(level_.data(), out, (size_t)(n * n * 4));
                out += n * n * 4;
                halve(level_.data(), next_.data(), n);
                std::swap(level_, next_);
            }
        }
    }
    return std::as_bytes(std::span(texels_));
}
