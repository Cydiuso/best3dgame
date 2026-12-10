#pragma once

#include <array>
#include <memory>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "audio/Mixer.h"

// All sounds of the game
enum class Sound : uint8_t {
    AxeWood,   // axe hits wood
    Swing,     // weapon swings through the air
    TreeCreak, // trunk creaks and breaks, tree starts to fall
    TreeCrash, // tree hits the ground
    Step,      // footstep in grass
    Jump,
    Land,
    Hit,       // hit on a figure
    Death,     // figure collapses
    UiClick,
    UiHover,
    Bird,      // bird call (ambience)
    WaterLap,  // splashing at the pond
    Wind,      // loop (ambience), volume by wind strength
    Storm,     // loop: howling in strong wind
    Rustle,    // loop: rustling leaves of the surrounding trees in the wind
    Crickets,  // loop: crickets chirping (at night), volume by time of day
    Owl,       // owl call from the trees (at night)
    Frog,      // frog croaking at the water (at night)
    // Footsteps per ground type (world/GroundSurface.h; Step = grass)
    StepLeaves, StepDirt, StepGravel, StepRock, StepSnow, StepMud, StepWater, StepWood,
    Engine,    // loop: engine of a vehicle, the game sets pitch and volume by its speed
    Skid,      // loop: tires sliding sideways
    Count
};

struct SoundDef {
    const char* file;     // file name without extension for custom WAVs ("<file>_<n>.wav" or "<file>.wav")
    int         variants; // this many variations so repetitions do not sound mechanical
};
const SoundDef& soundDef(Sound sound);

// Keeps all sounds in memory (mono, 48 kHz, float; together a good 9 MB, more than half of it the wind loops). Default:
// generated procedurally at startup (SoundSynth.cpp). If the folder sounds/ next to the program holds a WAV file with a
// matching name, it replaces that variation (e.g. sounds/axt_holz_2.wav).
class SoundBank {
public:
    void load(const std::filesystem::path& overrideDir);
    // Starts generating the sounds on another thread. Call it first thing in the program: load() then finds them
    // done (the window and the GPU take longer to set up) instead of generating for 0.3 s itself.
    static void precompute();

    // Variation variant (clamped to the available count)
    const SoundBuffer* get(Sound sound, int variant = 0) const;
    int                variants(Sound sound) const { return sounds_ ? (int)(*sounds_)[(size_t)sound].size() : 0; }

private:
    using Sounds = std::array<std::vector<SoundBuffer>, (size_t)Sound::Count>;
    // Shared: the generated sounds are made once per process (a game played in the editor starts many times)
    std::shared_ptr<const Sounds> sounds_;
};

// Procedural sound (SoundSynth.cpp); variant picks the variation (deterministic)
std::vector<float> synthesizeSound(Sound sound, int variant);
