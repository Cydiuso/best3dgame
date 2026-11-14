#pragma once

#include <functional>
#include <vector>

#ifdef _WIN32
#include <atomic>
#include <thread>
#else
struct SDL_AudioStream;
#endif

// Tonausgabe über das Standardgerät des Systems: 48 kHz, Stereo, 32-Bit-Float, verschränkt (L, R, L, R, ...).
// Den Ton liefert ein Rückruf, den das System aus einem eigenen Thread aufruft, sobald es Nachschub braucht
// (alle ~10 ms). Windows: WASAPI im geteilten Modus (AudioDevice.cpp). Linux: SDL3 (AudioDeviceSdl.cpp).
// Fehlt ein Gerät oder geht etwas schief, liefert open() false – das Spiel läuft dann einfach stumm.
class AudioDevice {
public:
    static constexpr int kSampleRate = 48000; // Hz
    static constexpr int kChannels = 2;

    // Füllt frames Stereo-Frames (also 2 * frames Werte) ab out. Läuft im Audio-Thread: nicht blockieren,
    // nichts Großes anlegen.
    using Render = std::function<void(float* out, int frames)>;

    AudioDevice() = default;
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;
    ~AudioDevice() { close(); }

    bool open(Render render);
    void close(); // wartet, bis der Rückruf nicht mehr läuft
    bool isOpen() const { return open_; }

private:
    Render render_;
    bool   open_ = false;
#ifdef _WIN32
    void              run(void* startedPromise); // eigener Thread: COM, WASAPI-Schleife
    std::thread       thread_;
    std::atomic<bool> running_{false};
#else
    static void       callback(void* user, SDL_AudioStream* stream, int additionalBytes, int totalBytes);
    SDL_AudioStream*  stream_ = nullptr;
    std::vector<float> scratch_; // wächst nur beim ersten Mal (Größe bestimmt SDL)
#endif
};
