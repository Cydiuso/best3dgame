#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include "math/Math.h"

// A finished sound: mono, 48 kHz (AudioDevice::kSampleRate), values about -1..1. Kept as 16-bit numbers, half the
// memory of float, and turned into float while mixing
struct SoundBuffer {
    std::vector<int16_t> samples;
    float                scale = 1.0f / 32768; // value of one step; larger for a sound that goes beyond -1..1

    float at(size_t i) const { return (float)samples[i] * scale; }
    // Takes these values, rounded to the nearest step (a 16-bit file at 48 kHz comes through exactly)
    void set(std::span<const float> values);
};

// Mixes all currently playing voices to stereo.
// The game calls play()/setGain()/... from the game thread, render() runs in the audio thread. Requests go into a queue
// under a mutex that render() holds only briefly to collect them – mixing happens without a lock.
//
// Positional sound: quieter with distance (from minDistance on the volume halves with every doubling of the distance,
// down to 0 at maxDistance), left/right by the direction to the listener, somewhat duller in the distance (low-pass).
// Gains are followed smoothly so nothing clicks.
//
// Performance: per voice and frame one linear interpolation and one low-pass; 48 voices cost well under 1 % of a CPU in
// the audio thread.
class Mixer {
public:
    using VoiceId = uint32_t; // 0 = no voice
    static constexpr int kMaxVoices = 48;

    struct Play {
        float gain = 1.0f;
        float pitch = 1.0f;        // 2 = one octave higher and twice as fast
        bool  loop = false;        // plays until stop()
        bool  positional = false;  // otherwise centered, without distance (e.g. UI, own footsteps)
        float side = 0;            // without a place: -1 left .. 1 right
        Vec3  position;            // world coordinates (m)
        float minDistance = 2.0f;  // m, full volume up to here
        float maxDistance = 45.0f; // m, inaudible from here on
    };

    Mixer();

    // sound must live as long as the mixer (the sounds live in the SoundBank)
    VoiceId play(const SoundBuffer* sound, const Play& params);
    // Project sounds can outlive their project while a command waits or a voice fades out.
    VoiceId play(const std::shared_ptr<const SoundBuffer>& sound, const Play& params);
    void    setGain(VoiceId voice, float gain);
    void    setPitch(VoiceId voice, float pitch); // of a running voice (an engine by its speed)
    void    setPosition(VoiceId voice, const Vec3& position);
    void    stop(VoiceId voice); // fades out briefly
    // Listener = camera; yaw as Camera::yaw (radians, 0 = looking along -Z)
    void    setListener(const Vec3& position, float yaw);
    void    setMasterVolume(float volume); // 0..1

    // Audio thread: frames stereo frames into out (interleaved)
    void render(float* out, int frames);

private:
    enum class CommandType : uint8_t { Play, Gain, Pitch, Position, Stop, Listener, Master };
    struct Command {
        CommandType        type;
        VoiceId            voice = 0;
        const SoundBuffer* sound = nullptr;
        std::shared_ptr<const SoundBuffer> owner;
        Play               params;
        float              value = 0;
    };
    struct Voice {
        VoiceId            id = 0; // 0 = free
        const SoundBuffer* sound = nullptr;
        std::shared_ptr<const SoundBuffer> owner;
        Play               params;
        double             cursor = 0;     // position in the sound (samples, fractional because of pitch)
        float              gainL = 0, gainR = 0; // current (smoothly followed) gains
        float              lowpassState = 0;
        bool               stopping = false;
        bool               fresh = true;   // first block: set the gain immediately instead of fading in
    };

    VoiceId enqueuePlay(Command command);
    void apply(const Command& c);
    void targetGains(const Voice& v, float& left, float& right, float& lowpass) const;

    std::mutex           mutex_;
    std::vector<Command> pending_;   // written by the game thread (under mutex_)
    std::vector<Command> taken_;     // processed by the audio thread (capacity stays, no allocation per block)
    VoiceId              nextId_ = 1;

    // audio thread only
    Voice                voices_[kMaxVoices];
    Vec3                 listener_;
    float                listenerYaw_ = 0;
    float                master_ = 0.7f;
};
