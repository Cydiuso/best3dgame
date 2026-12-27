#pragma once

#include <cstdint>

// Small deterministic random generator (SplitMix64)
class Random {
public:
    explicit Random(uint64_t seed) : state_(seed) {}

    uint64_t next() {
        uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    // 0 <= x < 1
    float uniform() { return (float)(next() >> 40) * (1.0f / 16777216.0f); }
    float range(float lo, float hi) { return lo + (hi - lo) * uniform(); }

    // Where the row of numbers stands: Random(state()) goes on with the same ones
    uint64_t state() const { return state_; }

private:
    uint64_t state_;
};
