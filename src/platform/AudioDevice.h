#pragma once

#include <functional>
#include <vector>

#ifdef _WIN32
#include <atomic>
#include <thread>
#else
struct SDL_AudioStream;
#endif

// Sound output through the system's default device: 48 kHz, stereo, 32-bit float, interleaved (L, R, L, R, ...). The
// sound comes from a callback that the system calls from its own thread whenever it needs more (every ~10 ms). Windows:
// WASAPI in shared mode (AudioDevice.cpp). Linux: SDL3 (AudioDeviceSdl.cpp). If there is no device or something goes
// wrong, open() returns false – the game then simply runs silent.
class AudioDevice {
public:
    static constexpr int kSampleRate = 48000; // Hz
    static constexpr int kChannels = 2;

    // Fills frames stereo frames (i.e. 2 * frames values) starting at out. Runs in the audio thread: do not block, do
    // not allocate anything big.
    using Render = std::function<void(float* out, int frames)>;

    AudioDevice() = default;
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;
    ~AudioDevice() { close(); }

    bool open(Render render);
    void close(); // waits until the callback no longer runs
    bool isOpen() const { return open_; }

private:
    Render render_;
    bool   open_ = false;
#ifdef _WIN32
    void              run(void* startedPromise); // own thread: COM, WASAPI loop
    std::thread       thread_;
    std::atomic<bool> running_{false};
#else
    static void       callback(void* user, SDL_AudioStream* stream, int additionalBytes, int totalBytes);
    SDL_AudioStream*  stream_ = nullptr;
    std::vector<float> scratch_; // grows only the first time (SDL decides the size)
#endif
};
