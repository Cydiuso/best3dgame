#pragma once

#include <array>
#include <memory>
#include <cstdint>
#include <filesystem>
#include <span>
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
    StrikeStone, // a blow on stone: a hard clack, a short ring, grit falling
    DigEarth,    // a blow into earth: a dull thud, crumbs
    Rain,        // loop: rain falling around, volume by its strength
    Count
};

struct SoundDef {
    const char* file;     // file name without extension for custom WAVs ("<file>_<n>.wav" or "<file>.wav")
    int         variants; // this many variations so repetitions do not sound mechanical
};
const SoundDef& soundDef(Sound sound);

// Keeps the sounds in memory (mono, 48 kHz, float; all of them together 16 MB, more than half of it the wind loops).
// A sound is made when it is first asked for, on another thread: generated procedurally (SoundSynth.cpp), or read from
// a WAV file with a matching name in the folder sounds/ next to the program (e.g. sounds/axt_holz_2.wav replaces that
// variation). A game pays only for the sounds it plays - one of screens has two clicks, not wind and axes.
class SoundBank {
public:
    void load(const std::filesystem::path& overrideDir); // makes nothing yet

    // Variation variant (clamped to the available count), or nullptr while the sound is not made: asking starts
    // making it, so the first time it is played it may be missed - ask early with want() where that matters
    const SoundBuffer* get(Sound sound, int variant = 0) const;
    bool               ready(Sound sound) const;
    void               want(std::span<const Sound> sounds) const; // start making these (no waiting)
    void               wantAll() const;                           // what a world can play
    int                variants(Sound sound) const { return soundDef(sound).variants; }

    // Starts generating every sound beside the start of the program, for a game that is going to show a world
    static void precompute();

    struct Set; // the sounds made so far (SoundBank.cpp)

private:
    // Shared: the generated sounds are made once per process (a game played in the editor starts many times). With WAV
    // files in the folder every load() has a set of its own - they may have changed
    std::shared_ptr<Set> set_;
};

// Procedural sound (SoundSynth.cpp); variant picks the variation (deterministic)
std::vector<float> synthesizeSound(Sound sound, int variant);
