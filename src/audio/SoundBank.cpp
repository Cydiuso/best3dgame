#include "audio/SoundBank.h"

#include <algorithm>
#include <format>

#include "audio/WavFile.h"
#include "core/Log.h"
#include "platform/AudioDevice.h"
#include "platform/Clock.h"

namespace {

constexpr SoundDef kSounds[] = {
    {"axe_wood", 4}, {"swing", 3},  {"tree_creak", 2}, {"tree_impact", 2}, {"step", 6},
    {"jump", 2},   {"landing", 2},  {"hit", 4},      {"death", 2},           {"ui_click", 1},
    {"ui_hover", 1}, {"bird", 6},    {"water", 5},       {"wind", 1},
    {"storm", 1},    {"leaves_rustle", 1}, {"crickets", 1}, {"owl", 3}, {"frog", 4},
    {"step_leaves", 6}, {"step_dirt", 6}, {"step_gravel", 6}, {"step_rock", 6}, {"step_snow", 6},
    {"step_mud", 4}, {"step_water", 5}, {"step_wood", 5},
    {"engine", 1},   {"skid", 1},
};
static_assert(std::size(kSounds) == (size_t)Sound::Count, "kSounds must match enum Sound");

} // namespace

const SoundDef& soundDef(Sound sound) { return kSounds[(size_t)sound]; }

void SoundBank::load(const std::filesystem::path& overrideDir) {
    Clock clock;
    int fromFiles = 0;
    size_t samples = 0;
    for (size_t i = 0; i < (size_t)Sound::Count; ++i) {
        const Sound sound = (Sound)i;
        const SoundDef& def = soundDef(sound);
        sounds_[i].resize((size_t)def.variants);
        for (int v = 0; v < def.variants; ++v) {
            std::vector<float>& out = sounds_[i][(size_t)v].samples;
            const std::string name = def.variants > 1 ? std::format("{}_{}.wav", def.file, v + 1)
                                                      : std::format("{}.wav", def.file);
            std::error_code ec;
            const std::filesystem::path file = overrideDir / name;
            if (std::filesystem::exists(file, ec) && loadWavMono(file, AudioDevice::kSampleRate, out)) {
                ++fromFiles;
            } else {
                if (std::filesystem::exists(file, ec)) logInfo("Sound: {} not readable (PCM/float WAV expected)", name);
                out = synthesizeSound(sound, v);
            }
            samples += out.size();
        }
    }
    logInfo("Sound: sounds generated in {:.0f} ms ({:.1f} MB){}", clock.tick() * 1000.0f,
            (double)(samples * sizeof(float)) / (1024.0 * 1024.0),
            fromFiles ? std::format(", {} from WAV files", fromFiles) : std::string());
}

const SoundBuffer* SoundBank::get(Sound sound, int variant) const {
    const std::vector<SoundBuffer>& list = sounds_[(size_t)sound];
    if (list.empty()) return nullptr;
    return &list[(size_t)std::clamp(variant, 0, (int)list.size() - 1)];
}
