#pragma once

#include <windows.h>

// Hochauflösende Zeitmessung (QueryPerformanceCounter)
class Clock {
public:
    Clock() {
        QueryPerformanceFrequency(&freq_);
        QueryPerformanceCounter(&last_);
    }

    // Sekunden seit dem letzten Aufruf
    float tick() {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double dt = (double)(now.QuadPart - last_.QuadPart) / (double)freq_.QuadPart;
        last_ = now;
        return (float)dt;
    }

private:
    LARGE_INTEGER freq_{}, last_{};
};
