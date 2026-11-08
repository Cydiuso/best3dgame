#pragma once

#include <cmath>

// Mittelt die Bildrate über ein festes Intervall, damit die Anzeige ruhig bleibt.
class FpsCounter {
public:
    explicit FpsCounter(float intervalSeconds = 0.5f) : interval_(intervalSeconds) {}

    void addFrame(float seconds) {
        ++frames_;
        time_ += seconds;
        if (time_ >= interval_) {
            fps_ = (int)std::lround(frames_ / time_);
            frames_ = 0;
            time_ = 0;
        }
    }

    int fps() const { return fps_; }

private:
    float interval_;
    int   frames_ = 0;
    float time_ = 0;
    int   fps_ = 0;
};
