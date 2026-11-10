#pragma once

#include <chrono>

// Hochauflösende Zeitmessung (steady_clock: QueryPerformanceCounter bzw. CLOCK_MONOTONIC)
class Clock {
public:
    Clock() : last_(std::chrono::steady_clock::now()) {}

    // Sekunden seit dem letzten Aufruf
    float tick() {
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        return (float)dt;
    }

private:
    std::chrono::steady_clock::time_point last_;
};
