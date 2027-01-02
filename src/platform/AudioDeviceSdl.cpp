#include "platform/AudioDevice.h"

#include <algorithm>
#include <format>

#include <SDL3/SDL.h>

#include "core/Log.h"

namespace {

struct Found {
    SDL_AudioDeviceID   number; // new every time the device is plugged in
    AudioDevice::Output output;
};

// Every output there is now. SDL has no lasting identifier, so the name is it; two of the same name get a number
std::vector<Found> findOutputs() {
    std::vector<Found> all;
    int                count = 0;
    SDL_AudioDeviceID* numbers = SDL_GetAudioPlaybackDevices(&count);
    for (int i = 0; numbers && i < count; ++i) {
        const char* name = SDL_GetAudioDeviceName(numbers[i]);
        if (!name) continue;
        std::string unique = name;
        for (int k = 2; std::ranges::any_of(all, [&](const Found& f) { return f.output.id == unique; }); ++k)
            unique = std::format("{} #{}", name, k);
        all.push_back({.number = numbers[i], .output = {.id = unique, .name = unique}});
    }
    SDL_free(numbers);
    return all;
}

// The number of the wanted output; 0 = it is not there (or none is wanted)
SDL_AudioDeviceID outputNamed(const std::string& wanted) {
    if (!wanted.empty())
        for (const Found& f : findOutputs())
            if (f.output.id == wanted) return f.number;
    return 0;
}

} // namespace

bool AudioDevice::open(Render render) {
    close();
    render_ = std::move(render);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        logInfo("Sound: SDL audio not available ({}) - no sound", SDL_GetError());
        return false;
    }
    // Small blocks: blows and footsteps should be heard without noticeable delay (512 frames ~ 11 ms)
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    if (!openStream()) {
        logInfo("Sound: no output device ({}) - no sound", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    open_ = true;
    logInfo("Sound: {}, {}", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "SDL", playingOn());
    return true;
}

// SDL moves a stream on the default device by itself when the system names another one; a stream on a chosen device
// stays there, even when the device is gone - hence update(). A running stream goes only when the new one is open:
// without any device SDL keeps asking the old one for sound, so the mix runs on unheard.
bool AudioDevice::openStream() {
    const SDL_AudioSpec spec{.format = SDL_AUDIO_F32, .channels = kChannels, .freq = kSampleRate};
    auto openOn = [&](SDL_AudioDeviceID device) { // (paused at first: two callbacks at once must not be)
        return SDL_OpenAudioDeviceStream(device, &spec, &AudioDevice::callback, this);
    };
    SDL_AudioDeviceID chosen = outputNamed(wanted_);
    SDL_AudioStream*  opened = chosen && chosen != refused_ ? openOn(chosen) : nullptr;
    if (!opened) {
        refused_ = chosen;
        chosen = 0;
        if (stream_ && streamOn_ == 0) return true; // plays on the default one already
        opened = openOn(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
    }
    if (!opened) return false;
    if (stream_) SDL_DestroyAudioStream(stream_); // (waits for a running callback)
    stream_ = opened;
    streamOn_ = chosen;
    SDL_ResumeAudioStreamDevice(stream_);
    return true;
}

void AudioDevice::choose(std::string id) {
    wanted_ = std::move(id);
    nextLook_ = refused_ = 0;
}

void AudioDevice::update() {
    if (!open_ || SDL_GetTicks() < nextLook_) return;
    nextLook_ = SDL_GetTicks() + 500; // ms
    const SDL_AudioDeviceID chosen = outputNamed(wanted_), target = chosen == refused_ ? 0 : chosen;
    if (target != streamOn_ && openStream()) logInfo("Sound: goes on, {}", playingOn());
}

std::vector<AudioDevice::Output> AudioDevice::outputs() const {
    std::vector<Output> all;
    if (open_)
        for (Found& f : findOutputs()) all.push_back(std::move(f.output));
    return all;
}

std::string AudioDevice::playingOn() const {
    const char* name = stream_ ? SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(stream_)) : nullptr;
    return name ? name : "";
}

void AudioDevice::close() {
    if (!open_) return;
    if (stream_) SDL_DestroyAudioStream(stream_); // stops the device and waits for a running callback
    stream_ = nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    open_ = false;
}

void AudioDevice::callback(void* user, SDL_AudioStream* stream, int additionalBytes, int /*totalBytes*/) {
    auto* self = static_cast<AudioDevice*>(user);
    const int frames = additionalBytes / (int)(kChannels * sizeof(float));
    if (frames <= 0) return;
    if (self->scratch_.size() < (size_t)frames * kChannels) self->scratch_.resize((size_t)frames * kChannels);
    self->render_(self->scratch_.data(), frames);
    SDL_PutAudioStreamData(stream, self->scratch_.data(), frames * kChannels * (int)sizeof(float));
}
