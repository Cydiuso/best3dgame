#include "platform/AudioDevice.h"

#include <SDL3/SDL.h>

#include "core/Log.h"

bool AudioDevice::open(Render render) {
    close();
    render_ = std::move(render);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        logInfo("Sound: SDL audio not available ({}) - no sound", SDL_GetError());
        return false;
    }
    // Small blocks: blows and footsteps should be heard without noticeable delay (512 frames ~ 11 ms)
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    const SDL_AudioSpec spec{.format = SDL_AUDIO_F32, .channels = kChannels, .freq = kSampleRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &AudioDevice::callback, this);
    if (!stream_) {
        logInfo("Sound: no output device ({}) - no sound", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream_);
    open_ = true;
    logInfo("Sound: {}", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "SDL");
    return true;
}

void AudioDevice::close() {
    if (!open_) return;
    SDL_DestroyAudioStream(stream_); // stops the device and waits for a running callback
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
