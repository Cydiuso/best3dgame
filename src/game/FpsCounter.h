#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

// Performance display: averages frame rate and times over a fixed interval so the display stays calm.
// Plus "1 % low": the frame rate of the slowest 1 % of the frames of the last kHistory frames (mean of their frame
// times) – shows stutters that get lost in the average.
class FpsCounter {
public:
    static constexpr int kHistory = 1000; // frames (a good 8 s at 120 FPS)

    explicit FpsCounter(float intervalSeconds = 0.5f) : interval_(intervalSeconds) {}

    // seconds = whole frame time, cpuSeconds = CPU work of it (without waiting for GPU/display), gpuMs = GPU time (< 0:
    // unknown)
    void addFrame(float seconds, float cpuSeconds = 0, float gpuMs = -1) {
        history_[next_] = seconds;
        next_ = (next_ + 1) % kHistory;
        filled_ = std::min(filled_ + 1, kHistory);

        ++frames_;
        time_ += seconds;
        cpu_ += cpuSeconds;
        if (gpuMs >= 0) {
            gpu_ += gpuMs;
            ++gpuFrames_;
        }
        if (time_ >= interval_) {
            fps_ = (int)std::lround(frames_ / time_);
            frameMs_ = time_ * 1000.0f / (float)frames_;
            cpuMs_ = cpu_ * 1000.0f / (float)frames_;
            gpuMs_ = gpuFrames_ ? gpu_ / (float)gpuFrames_ : -1.0f;
            lowFps_ = computeLow();
            frames_ = gpuFrames_ = 0;
            time_ = cpu_ = gpu_ = 0;
        }
    }

    // The "1 % low" starts anew: what came before was a loading screen, not the game
    void forgetHistory() { next_ = filled_ = 0; }

    int   fps() const { return fps_; }
    int   lowFps() const { return lowFps_; }       // 1 % Low
    float frameMs() const { return frameMs_; }     // mean frame time
    float cpuMs() const { return cpuMs_; }
    float gpuMs() const { return gpuMs_; }         // < 0: not measurable
    // Share of the frame time in which the GPU works on our frames (0..100 %; close to 100 = GPU bound)
    int   gpuLoad() const { return gpuMs_ < 0 || frameMs_ <= 0 ? -1 : (int)std::lround(std::min(gpuMs_ / frameMs_, 1.0f) * 100.0f); }

private:
    int computeLow() {
        if (filled_ == 0) return fps_;
        sorted_.assign(history_.begin(), history_.begin() + filled_);
        const size_t worst = std::max<size_t>(1, sorted_.size() / 100);
        std::partial_sort(sorted_.begin(), sorted_.begin() + (long)worst, sorted_.end(), std::greater<float>());
        float sum = 0;
        for (size_t i = 0; i < worst; ++i) sum += sorted_[i];
        return sum > 0 ? (int)std::lround((float)worst / sum) : 0;
    }

    float interval_;
    int   frames_ = 0, gpuFrames_ = 0;
    float time_ = 0, cpu_ = 0, gpu_ = 0;
    int   fps_ = 0, lowFps_ = 0;
    float frameMs_ = 0, cpuMs_ = 0, gpuMs_ = -1;
    std::array<float, kHistory> history_{};
    int   next_ = 0, filled_ = 0;
    std::vector<float> sorted_;
};
