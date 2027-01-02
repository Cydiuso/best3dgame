#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#include <thread>
#else
struct SDL_AudioStream;
#endif

// Sound output through the system's default device or a chosen one (choose): 48 kHz, stereo, 32-bit float, interleaved (L, R, L, R, ...). The
// sound comes from a callback that the system calls from its own thread whenever it needs more (every ~10 ms). Windows:
// WASAPI in shared mode (AudioDevice.cpp). Linux: SDL3 (AudioDeviceSdl.cpp). If there is no device or something goes
// wrong, open() returns false – the game then simply runs silent. Once open the output follows the system: when another
// device becomes the default one (HDMI, headphones) or the device disappears, the sound goes on there by itself. A chosen
// device that is not there is replaced by the default one until it comes back.
class AudioDevice {
public:
    static constexpr int kSampleRate = 48000; // Hz
    static constexpr int kChannels = 2;

    // Fills frames stereo frames (i.e. 2 * frames values) starting at out. Runs in the audio thread: do not block, do
    // not allocate anything big.
    using Render = std::function<void(float* out, int frames)>;

    struct Output {
        std::string id;   // what the system calls it (Windows: an identifier that stays; SDL: its name, a second one of that name with "#2"), for the settings
        std::string name; // for the player
    };

    AudioDevice() = default;
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;
    ~AudioDevice() { close(); }

    bool open(Render render);
    void close(); // waits until the callback no longer runs
    bool isOpen() const { return open_; }

    // The player's choice, also before open(): the id of an output, empty = the default one of the system
    void choose(std::string id);
    // The outputs there are now, and the name of the one that plays (empty = none); nothing before open()
    std::vector<Output> outputs() const;
    std::string         playingOn() const;
    void update(); // once per frame: looks after a chosen device where the system does not tell (SDL)

private:
    Render render_;
    bool   open_ = false;
    std::string wanted_; // id of the chosen output, empty = default
#ifdef _WIN32
    void              run(void* startedPromise); // own thread: COM, WASAPI loop
    std::thread         thread_;
    std::atomic<bool>   running_{false};
    std::atomic<bool>   chosen_{false}; // wanted_ changed, the audio thread has not looked yet
    mutable std::mutex  mutex_;         // wanted_ and the two below: written by one thread, read by the other
    std::vector<Output> outputs_;
    std::string         playingOn_;
#else
    static void       callback(void* user, SDL_AudioStream* stream, int additionalBytes, int totalBytes);
    bool              openStream(); // on the chosen device or the default one
    SDL_AudioStream*  stream_ = nullptr;
    uint32_t          streamOn_ = 0; // SDL's number of the chosen device the stream was opened on, 0 = the default one
    uint32_t          refused_ = 0;  // a chosen device that could not be opened (a new number when plugged in again)
    uint64_t          nextLook_ = 0; // ms, update()
    std::vector<float> scratch_; // grows only the first time (SDL decides the size)
#endif
};
