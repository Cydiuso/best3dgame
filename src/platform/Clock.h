#pragma once

#include <chrono>

// High-resolution timing (steady_clock: QueryPerformanceCounter or CLOCK_MONOTONIC)
class Clock {
public:
    Clock() : last_(std::chrono::steady_clock::now()) {}

    // Seconds since the last call
    float tick() {
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        return (float)dt;
    }

private:
    std::chrono::steady_clock::time_point last_;
};
