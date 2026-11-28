#include "audio/Mixer.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kSmoothing = 0.004f;  // fraction per sample by which gains are followed (~5 ms)

// Soft limiter: quiet levels stay almost unchanged, loud ones run smoothly towards ±1 instead of being clipped hard
float softClip(float x) {
    x = std::clamp(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

} // namespace

Mixer::Mixer() {
    pending_.reserve(256);
    taken_.reserve(256);
}

Mixer::VoiceId Mixer::play(const SoundBuffer* sound, const Play& params) {
    if (!sound || sound->samples.empty()) return 0;
    std::lock_guard lock(mutex_);
    const VoiceId id = nextId_++;
    if (nextId_ == 0) nextId_ = 1;
    pending_.push_back({.type = CommandType::Play, .voice = id, .sound = sound, .params = params});
    return id;
}

void Mixer::setGain(VoiceId voice, float gain) {
    if (!voice) return;
    std::lock_guard lock(mutex_);
    pending_.push_back({.type = CommandType::Gain, .voice = voice, .value = gain});
}

void Mixer::setPitch(VoiceId voice, float pitch) {
    if (!voice) return;
    std::lock_guard lock(mutex_);
    pending_.push_back({.type = CommandType::Pitch, .voice = voice, .value = pitch});
}

void Mixer::setPosition(VoiceId voice, const Vec3& position) {
    if (!voice) return;
    std::lock_guard lock(mutex_);
    pending_.push_back({.type = CommandType::Position, .voice = voice, .params = {.position = position}});
}

void Mixer::stop(VoiceId voice) {
    if (!voice) return;
    std::lock_guard lock(mutex_);
    pending_.push_back({.type = CommandType::Stop, .voice = voice});
}

void Mixer::setListener(const Vec3& position, float yaw) {
    std::lock_guard lock(mutex_);
    pending_.push_back({.type = CommandType::Listener, .params = {.position = position}, .value = yaw});
}

void Mixer::setMasterVolume(float volume) {
    std::lock_guard lock(mutex_);
    pending_.push_back({.type = CommandType::Master, .value = std::clamp(volume, 0.0f, 1.0f)});
}

void Mixer::apply(const Command& c) {
    auto find = [&](VoiceId id) -> Voice* {
        for (Voice& v : voices_)
            if (v.id == id) return &v;
        return nullptr;
    };
    switch (c.type) {
    case CommandType::Play: {
        // A free voice, otherwise evict the most advanced non-looping one (it has usually almost faded out)
        Voice* slot = nullptr;
        for (Voice& v : voices_)
            if (v.id == 0) {
                slot = &v;
                break;
            }
        if (!slot) {
            float best = -1;
            for (Voice& v : voices_) {
                if (v.params.loop) continue;
                const float progress = (float)(v.cursor / (double)v.sound->samples.size());
                if (progress > best) {
                    best = progress;
                    slot = &v;
                }
            }
        }
        if (!slot) return; // all loops – practically never happens
        *slot = Voice{.id = c.voice, .sound = c.sound, .params = c.params};
        break;
    }
    case CommandType::Gain:
        if (Voice* v = find(c.voice)) v->params.gain = c.value;
        break;
    case CommandType::Pitch:
        if (Voice* v = find(c.voice)) v->params.pitch = std::clamp(c.value, 0.1f, 4.0f);
        break;
    case CommandType::Position:
        if (Voice* v = find(c.voice)) v->params.position = c.params.position;
        break;
    case CommandType::Stop:
        if (Voice* v = find(c.voice)) v->stopping = true;
        break;
    case CommandType::Listener:
        listener_ = c.params.position;
        listenerYaw_ = c.value;
        break;
    case CommandType::Master:
        master_ = c.value;
        break;
    }
}

void Mixer::targetGains(const Voice& v, float& left, float& right, float& lowpass) const {
    const float gain = v.params.gain * master_;
    if (!v.params.positional) {
        left = right = gain * 0.7071f; // centered, same power as a sound panned fully to one side
        lowpass = 1.0f;
        return;
    }
    const Vec3  d = v.params.position - listener_;
    const float distance = length(d);
    const float minD = v.params.minDistance, maxD = v.params.maxDistance;
    float attenuation = minD / std::max(minD, distance);
    attenuation *= 1.0f - std::clamp((distance - 0.6f * maxD) / (0.4f * maxD), 0.0f, 1.0f); // smoothly to 0
    // Direction: right = (cos yaw, 0, sin yaw) as in fpsView. Very close by, the direction blurs.
    const float horizontal = std::sqrt(d.x * d.x + d.z * d.z);
    float pan = horizontal > 1e-3f ? (d.x * std::cos(listenerYaw_) + d.z * std::sin(listenerYaw_)) / horizontal : 0;
    pan *= 0.85f * std::clamp(distance / minD, 0.0f, 1.0f); // never fully one-sided: sounds more natural
    const float angle = (pan + 1.0f) * 0.25f * kPi;     // constant power when panning
    left = gain * attenuation * std::cos(angle);
    right = gain * attenuation * std::sin(angle);
    // Air damps high frequencies: duller in the distance (share of the new sample in the one-pole low-pass)
    lowpass = 1.0f - 0.8f * std::clamp(distance / maxD, 0.0f, 1.0f);
}

void Mixer::render(float* out, int frames) {
    {
        std::lock_guard lock(mutex_);
        taken_.swap(pending_); // both keep their capacity
    }
    for (const Command& c : taken_) apply(c);
    taken_.clear();

    std::fill(out, out + (size_t)frames * 2, 0.0f);
    for (Voice& v : voices_) {
        if (v.id == 0) continue;
        float targetL, targetR, lowpass;
        targetGains(v, targetL, targetR, lowpass);
        if (v.fresh) {
            v.gainL = targetL;
            v.gainR = targetR;
            v.fresh = false;
        }
        const std::vector<float>& s = v.sound->samples;
        const double length = (double)s.size();
        for (int i = 0; i < frames; ++i) {
            if (v.cursor >= length - 1) {
                if (!v.params.loop) {
                    v.id = 0;
                    break;
                }
                v.cursor -= length - 1;
            }
            if (v.stopping) {
                targetL = targetR = 0; // fade out smoothly (kSmoothing), then release
                if (v.gainL + v.gainR < 1e-4f) {
                    v.id = 0;
                    break;
                }
            }
            const size_t k = (size_t)v.cursor;
            const float  frac = (float)(v.cursor - (double)k);
            const float  sample = s[k] + (s[k + 1] - s[k]) * frac;
            v.lowpassState += (sample - v.lowpassState) * lowpass;
            v.gainL += (targetL - v.gainL) * kSmoothing;
            v.gainR += (targetR - v.gainR) * kSmoothing;
            out[2 * i] += v.lowpassState * v.gainL;
            out[2 * i + 1] += v.lowpassState * v.gainR;
            v.cursor += v.params.pitch;
        }
    }
    for (int i = 0; i < frames * 2; ++i) out[i] = softClip(out[i]);
}
