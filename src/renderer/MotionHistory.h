#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "math/Math.h"

// The mathematics of motion vectors (passes/MotionVectors.h), without Vulkan: from where in the picture before what a pixel
// shows has come. Tests: tools/test_motion.cpp

// before * inverse(now): from the clip space of this picture into that of the one before. Worked out with doubles: both
// carry places of the world, what matters is their small difference. The unit matrix if now cannot be undone
inline Mat4 clipToBefore(const Mat4& before, const Mat4& now) {
    Mat4 unit;
    for (int i = 0; i < 4; ++i) unit.m[i * 5] = 1;
    // Gauss-Jordan over [now | unit], rows first
    double a[4][8] = {};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) a[r][c] = now.m[c * 4 + r], a[r][4 + c] = r == c;
    for (int c = 0; c < 4; ++c) {
        int best = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::abs(a[r][c]) > std::abs(a[best][c])) best = r;
        if (std::abs(a[best][c]) < 1e-30) return unit;
        std::swap(a[c], a[best]);
        const double by = 1 / a[c][c];
        for (double& v : a[c]) v *= by;
        for (int r = 0; r < 4; ++r) {
            const double k = a[r][c];
            if (r == c || k == 0) continue;
            for (int i = 0; i < 8; ++i) a[r][i] -= k * a[c][i];
        }
    }
    Mat4 out;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) sum += (double)before.m[k * 4 + r] * a[k][4 + c];
            out.m[c * 4 + r] = (float)sum;
        }
    return out;
}

// The same picture moved by a share of itself (x, y in clip space: 2 = its whole width)
inline Mat4 shiftedClip(const Mat4& viewProj, float x, float y) {
    Mat4 out = viewProj;
    for (int c = 0; c < 4; ++c) {
        out.m[c * 4] += x * viewProj.m[c * 4 + 3];
        out.m[c * 4 + 1] += y * viewProj.m[c * 4 + 3];
    }
    return out;
}

// The offsets inside a pixel (-0.5..0.5) by which an upscaler wants the pictures moved, one after the other: the Halton
// sequence of the bases 2 and 3, from the start again after `phases` pictures (FSR: 8 * (output / render size)^2)
struct PixelOffset {
    float x = 0, y = 0;
};
inline PixelOffset upscalerJitter(uint32_t picture, uint32_t phases) {
    const auto halton = [](uint32_t i, uint32_t base) {
        float value = 0, part = 1;
        for (; i > 0; i /= base) part /= (float)base, value += part * (float)(i % base);
        return value;
    };
    const uint32_t i = picture % std::max(phases, 1u) + 1;
    return {halton(i, 2) - 0.5f, halton(i, 3) - 0.5f};
}

// Where the things of the picture before stood. Who draws them only hands over lists that are made anew for every picture:
// things have no number of their own, so the one before is looked for among those with the same mesh (kind) - at the same
// place of the list first, then a few places beside it (one in front of it came or went), the nearest one
class MotionHistory {
public:
    static constexpr int   kSearch = 8;     // places of the list to each side
    static constexpr float kFarthest = 4.0f; // m in one picture; who is farther away is another one

    void begin() { // a new picture: what was tracked since the last call is the one before
        std::swap(before_, now_);
        std::erase_if(before_, [](const auto& e) { return e.second.places.empty(); });
        for (auto& [kind, list] : now_) list.places.clear();
        for (auto& [kind, list] : before_) list.taken.assign(list.places.size(), false), list.shift = 0;
    }
    void clear() { before_.clear(), now_.clear(); }

    // place: from the model into the world (affine). Returns where it was, nothing if it is new
    std::optional<Mat4> track(uint64_t kind, const Mat4& place) {
        std::vector<Mat4>& list = now_[kind].places;
        const int number = (int)list.size();
        list.push_back(place);
        const auto known = before_.find(kind);
        if (known == before_.end()) return std::nullopt;
        List& past = known->second;
        int   best = -1;
        float least = kFarthest;
        for (int step = 0; step <= 2 * kSearch; ++step) { // 0, 1, -1, 2, -2 ...
            const int beside = step % 2 ? (step + 1) / 2 : -step / 2, i = number + past.shift + beside;
            if (i < 0 || i >= (int)past.places.size() || past.taken[(size_t)i]) continue;
            const Mat4& old = past.places[(size_t)i];
            const bool  same = std::equal(std::begin(old.m), std::end(old.m), std::begin(place.m));
            // (a place beside it in the list has to be clearly nearer)
            const float away = same ? -1.0f
                                    : length(Vec3{old.m[12] - place.m[12], old.m[13] - place.m[13], old.m[14] - place.m[14]}) +
                                          0.25f * (float)std::abs(beside);
            if (away < least) best = i, least = away;
            if (same) break;
        }
        if (best < 0) return std::nullopt;
        past.taken[(size_t)best] = true;
        past.shift = best - number;
        return past.places[(size_t)best];
    }

private:
    struct List {
        std::vector<Mat4> places;
        std::vector<bool> taken;
        int               shift = 0; // what has come or gone in front of it in the list
    };
    std::unordered_map<uint64_t, List> before_, now_;
};
