#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

#include "math/Math.h"

// Ein fertiger Klang: Mono, 48 kHz (AudioDevice::kSampleRate), Werte etwa -1..1
struct SoundBuffer {
    std::vector<float> samples;
};

// Mischt alle gerade klingenden Stimmen zu Stereo.
// Das Spiel ruft play()/setGain()/... aus dem Spiel-Thread, render() läuft im Audio-Thread. Aufträge landen
// in einer Warteschlange unter einem Mutex, den render() nur kurz zum Abholen hält – gemischt wird ohne Sperre.
//
// Räumlicher Klang (positional): leiser mit der Entfernung (ab minDistance halbiert sich die Lautstärke bei
// doppeltem Abstand, bis maxDistance auf 0), links/rechts nach der Richtung zum Hörer, in der Ferne etwas
// dumpfer (Tiefpass). Lautstärken werden weich nachgeführt, damit nichts knackt.
//
// Leistung: pro Stimme und Frame eine lineare Interpolation und ein Tiefpass; 48 Stimmen kosten im Audio-Thread
// deutlich unter 1 % einer CPU.
class Mixer {
public:
    using VoiceId = uint32_t; // 0 = keine Stimme
    static constexpr int kMaxVoices = 48;

    struct Play {
        float gain = 1.0f;
        float pitch = 1.0f;        // 2 = eine Oktave höher und doppelt so schnell
        bool  loop = false;        // läuft bis stop()
        bool  positional = false;  // sonst mittig, ohne Entfernung (z. B. Oberfläche, eigene Schritte)
        Vec3  position;            // Weltkoordinaten (m)
        float minDistance = 2.0f;  // m, bis hierhin volle Lautstärke
        float maxDistance = 45.0f; // m, ab hier unhörbar
    };

    Mixer();

    // sound muss so lange leben wie der Mixer (die Klänge liegen in der SoundBank)
    VoiceId play(const SoundBuffer* sound, const Play& params);
    void    setGain(VoiceId voice, float gain);
    void    setPosition(VoiceId voice, const Vec3& position);
    void    stop(VoiceId voice); // blendet kurz aus
    // Hörer = Kamera; yaw wie Camera::yaw (Bogenmaß, 0 = Blick nach -Z)
    void    setListener(const Vec3& position, float yaw);
    void    setMasterVolume(float volume); // 0..1

    // Audio-Thread: frames Stereo-Frames nach out (verschränkt)
    void render(float* out, int frames);

private:
    enum class CommandType : uint8_t { Play, Gain, Position, Stop, Listener, Master };
    struct Command {
        CommandType        type;
        VoiceId            voice = 0;
        const SoundBuffer* sound = nullptr;
        Play               params;
        float              value = 0;
    };
    struct Voice {
        VoiceId            id = 0; // 0 = frei
        const SoundBuffer* sound = nullptr;
        Play               params;
        double             cursor = 0;     // Position im Klang (Samples, mit Bruchteil wegen pitch)
        float              gainL = 0, gainR = 0; // aktuelle (weich nachgeführte) Lautstärken
        float              lowpassState = 0;
        bool               stopping = false;
        bool               fresh = true;   // erster Block: Lautstärke sofort setzen statt einblenden
    };

    void apply(const Command& c);
    void targetGains(const Voice& v, float& left, float& right, float& lowpass) const;

    std::mutex           mutex_;
    std::vector<Command> pending_;   // Spiel-Thread schreibt (unter mutex_)
    std::vector<Command> taken_;     // Audio-Thread arbeitet ab (Kapazität bleibt, kein Anlegen pro Block)
    VoiceId              nextId_ = 1;

    // nur im Audio-Thread
    Voice                voices_[kMaxVoices];
    Vec3                 listener_;
    float                listenerYaw_ = 0;
    float                master_ = 0.7f;
};
