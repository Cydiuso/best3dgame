#include "audio/SoundBank.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <future>
#include <mutex>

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
    {"engine", 1},   {"skid", 1},     {"strike_stone", 4}, {"dig_earth", 4}, {"rain", 1},
};
static_assert(std::size(kSounds) == (size_t)Sound::Count, "kSounds must match enum Sound");

} // namespace

struct SoundBank::Set {
    enum : uint8_t { NotAsked, Making, Ready };
    std::filesystem::path dir; // WAV files that replace generated sounds, if files
    bool                  files = false;
    std::array<std::vector<SoundBuffer>, (size_t)Sound::Count> sounds; // a list is written once, before its state is Ready
    std::array<std::atomic<uint8_t>, (size_t)Sound::Count>     state{};
    std::mutex                     mutex;
    std::vector<std::future<void>> jobs; // last member: its destructor waits for the threads before the sounds go

    void make(Sound sound) {
        const SoundDef& def = soundDef(sound);
        std::vector<SoundBuffer>& list = sounds[(size_t)sound];
        list.resize((size_t)def.variants);
        std::error_code ec;
        for (int v = 0; v < def.variants; ++v) {
            SoundBuffer&        buffer = list[(size_t)v];
            std::vector<float>  out;
            if (files) {
                const std::string name = def.variants > 1 ? std::format("{}_{}.wav", def.file, v + 1)
                                                          : std::format("{}.wav", def.file);
                const std::filesystem::path file = dir / name;
                if (std::filesystem::exists(file, ec)) {
                    if (loadWavMono(file, AudioDevice::kSampleRate, out)) {
                        buffer.set(out);
                        continue;
                    }
                    logInfo("Sound: {} not readable (PCM/float WAV expected)", name);
                }
            }
            buffer.set(synthesizeSound(sound, v));
        }
        state[(size_t)sound].store(Ready, std::memory_order_release);
    }

    void want(std::span<const Sound> wanted) {
        std::vector<Sound> todo;
        for (Sound sound : wanted) {
            uint8_t expected = NotAsked;
            if (state[(size_t)sound].compare_exchange_strong(expected, Making)) todo.push_back(sound);
        }
        if (todo.empty()) return;
        std::lock_guard lock(mutex);
        jobs.push_back(std::async(std::launch::async, [this, todo = std::move(todo)] {
            Clock clock;
            size_t samples = 0;
            for (Sound sound : todo) {
                make(sound);
                for (const SoundBuffer& b : sounds[(size_t)sound]) samples += b.samples.size();
            }
            logInfo("Sound: {} made in {:.0f} ms ({:.1f} MB)",
                    todo.size() == 1 ? std::string(soundDef(todo[0]).file) : std::format("{} sounds", todo.size()),
                    clock.tick() * 1000.0f, (double)(samples * sizeof(int16_t)) / (1024.0 * 1024.0));
        }));
    }
};

namespace {

// The generated sounds of this process (no WAV files)
const std::shared_ptr<SoundBank::Set>& generatedSet() {
    static const std::shared_ptr<SoundBank::Set> set = std::make_shared<SoundBank::Set>();
    return set;
}

std::vector<Sound> allSounds() {
    std::vector<Sound> all;
    for (size_t i = 0; i < (size_t)Sound::Count; ++i) all.push_back((Sound)i);
    return all;
}

} // namespace

const SoundDef& soundDef(Sound sound) { return kSounds[(size_t)sound]; }

void SoundBank::precompute() { generatedSet()->want(allSounds()); }

void SoundBank::load(const std::filesystem::path& overrideDir) {
    std::error_code ec;
    const bool files = std::filesystem::is_directory(overrideDir, ec) &&
                       std::filesystem::directory_iterator(overrideDir, ec) != std::filesystem::directory_iterator();
    if (!files) {
        set_ = generatedSet();
        return;
    }
    set_ = std::make_shared<Set>();
    set_->dir = overrideDir;
    set_->files = true;
}

bool SoundBank::ready(Sound sound) const {
    return set_ && set_->state[(size_t)sound].load(std::memory_order_acquire) == Set::Ready;
}

void SoundBank::want(std::span<const Sound> sounds) const {
    if (set_) set_->want(sounds);
}

void SoundBank::wantAll() const { want(allSounds()); }

const SoundBuffer* SoundBank::get(Sound sound, int variant) const {
    if (!set_) return nullptr;
    if (!ready(sound)) {
        const Sound one[] = {sound};
        set_->want(one);
        return nullptr;
    }
    const std::vector<SoundBuffer>& list = set_->sounds[(size_t)sound];
    if (list.empty()) return nullptr;
    return &list[(size_t)std::clamp(variant, 0, (int)list.size() - 1)];
}
