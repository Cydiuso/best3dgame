#include "audio/SoundBank.h"

#include <algorithm>
#include <format>

#include "audio/WavFile.h"
#include "core/Log.h"
#include "platform/AudioDevice.h"
#include "platform/Clock.h"

namespace {

constexpr SoundDef kSounds[] = {
    {"axt_holz", 4}, {"schwung", 3},  {"baum_knarzen", 2}, {"baum_aufprall", 2}, {"schritt", 6},
    {"sprung", 2},   {"landung", 2},  {"treffer", 4},      {"tod", 2},           {"ui_klick", 1},
    {"ui_hover", 1}, {"vogel", 6},    {"wasser", 5},       {"wind", 1},
    {"sturm", 1},    {"laubrauschen", 1}, {"grillen", 1}, {"eule", 3}, {"frosch", 4},
    {"schritt_laub", 6}, {"schritt_erde", 6}, {"schritt_geroell", 6}, {"schritt_fels", 6}, {"schritt_schnee", 6},
    {"schritt_schlamm", 4}, {"schritt_wasser", 5}, {"schritt_holz", 5},
};
static_assert(std::size(kSounds) == (size_t)Sound::Count, "kSounds muss zu enum Sound passen");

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
                if (std::filesystem::exists(file, ec)) logInfo("Ton: {} nicht lesbar (PCM/Float-WAV erwartet)", name);
                out = synthesizeSound(sound, v);
            }
            samples += out.size();
        }
    }
    logInfo("Ton: Klaenge erzeugt in {:.0f} ms ({:.1f} MB){}", clock.tick() * 1000.0f,
            (double)(samples * sizeof(float)) / (1024.0 * 1024.0),
            fromFiles ? std::format(", {} aus WAV-Dateien", fromFiles) : std::string());
}

const SoundBuffer* SoundBank::get(Sound sound, int variant) const {
    const std::vector<SoundBuffer>& list = sounds_[(size_t)sound];
    if (list.empty()) return nullptr;
    return &list[(size_t)std::clamp(variant, 0, (int)list.size() - 1)];
}
