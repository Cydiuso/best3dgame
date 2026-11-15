#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

// Leistungsanzeige: mittelt Bildrate und Zeiten über ein festes Intervall, damit die Anzeige ruhig bleibt.
// Dazu "1 % Low": die Bildrate der langsamsten 1 % der Frames der letzten kHistory Frames (Mittel ihrer Frame-Zeiten) –
// zeigt Ruckler, die im Durchschnitt untergehen.
class FpsCounter {
public:
    static constexpr int kHistory = 1000; // Frames (bei 120 FPS gut 8 s)

    explicit FpsCounter(float intervalSeconds = 0.5f) : interval_(intervalSeconds) {}

    // seconds = ganze Frame-Zeit, cpuSeconds = davon CPU-Arbeit (ohne Warten auf GPU/Anzeige),
    // gpuMs = GPU-Zeit (< 0: unbekannt)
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

    int   fps() const { return fps_; }
    int   lowFps() const { return lowFps_; }       // 1 % Low
    float frameMs() const { return frameMs_; }     // mittlere Frame-Zeit
    float cpuMs() const { return cpuMs_; }
    float gpuMs() const { return gpuMs_; }         // < 0: nicht messbar
    // Anteil der Frame-Zeit, in dem die GPU an unseren Frames arbeitet (0..100 %; nahe 100 = GPU begrenzt)
    int   gpuLoad() const { return gpuMs_ < 0 || frameMs_ <= 0 ? -1 : (int)std::lround(std::min(gpuMs_ / frameMs_, 1.0f) * 100.0f); }

private:
    int computeLow() {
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
