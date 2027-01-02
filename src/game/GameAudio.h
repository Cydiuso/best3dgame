#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

#include "audio/Mixer.h"
#include "audio/SoundBank.h"
#include "rules/PlayerMovement.h"
#include "game/RemotePlayers.h"
#include "platform/AudioDevice.h"
#include "renderer/Camera.h"
#include "world/Details.h"
#include "world/Wind.h"

class World;

// Sound in the game: translates events into sounds, generates footsteps and ambience (wind, birds, pond).
// Wind: three loops (noise, howling in a storm, rustling leaves with leafy plants nearby), loud by strength and gust
// at the listener (Wind.h) – a gust you see moving through the grass is heard when it arrives.
// Pure acoustics on the client: triggered only from what every client knows anyway (snapshots, FellingMsg, own input) –
// so all players hear the same events without additional network traffic.
//
// Own sounds (footsteps, swing, own hits) sound centered, everything else positional from the place of the event.
class GameAudio {
public:
    GameAudio() = default;
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;
    ~GameAudio() { shutdown(); }

    // useDevice = false: do not open a device (test mode). recordPath not empty: generate the mix in the game thread
    // instead and save it as WAV when exiting (checking without speakers).
    void init(bool useDevice, std::filesystem::path recordPath, float volume);
    void shutdown();
    void setVolume(float volume); // 0..1
    AudioDevice& device() { return device_; } // which output plays (options page)

    // Every frame: listener (camera), delayed sounds, ambience. world = nullptr: no world loaded
    // hours: time of day by the sun (WorldClock::sunHours) for the ambience – birds during the day, crickets, owl and frogs at night
    void update(float dt, const Camera& listener, const World* world, const Wind& wind, float hours, float rain = 0);
    // Footsteps, jumps and landings of the own figure or of the others (from movement and ground contact)
    void trackOwn(const PlayerState& state, bool alive, float dt, std::optional<bool> footfall = {});
    void trackOthers(const std::vector<RemotePlayers::Shown>& others, const World& world, float dt);
    void resetTracking(); // new session: do not derive jumps from old positions
    void useLife(const LandscapeLife& life) { life_ = life; } // what lives in the landscape: only that is heard
    // Vehicles (movement Drive): each hums by its speed and its tires howl when it slides – the own one centered, the
    // others from where they are. Every frame with all vehicles to hear; one that is missing falls silent
    struct Vehicle {
        uint32_t id = 0;
        Vec3     position;
        float    rev = 0;   // speed as a share of its top speed (0 = standing, above 1 = boosted)
        float    slide = 0; // 0..1: how much it slides sideways
        bool     own = false;
    };
    void trackVehicles(const std::vector<Vehicle>& vehicles, float dt);

    // Events. at = place in the world (m); own = from the own player (centered, a bit louder)
    void swing(const Vec3& at, bool own, float swingSeconds, float delay = 0);
    void chopWood(const Vec3& at, float delay = 0);
    void treeCreak(const Vec3& at);
    void treeCrash(const Vec3& at, float treeHeight);
    void hit(const Vec3& at, bool own);
    void strikeGround(const Vec3& at, bool own, bool stone); // a blow into a ground of pixels: on stone or into earth
    void death(const Vec3& at, bool own);
    // A sound by its file name ("hit", "owl": SoundDef::file) – what the rules of a match play (node "Play sound");
    // at: from this place, otherwise right at the listener. false = no sound of that name
    // speed: 1 = as recorded; side: -1 left .. 1 right (both only for a sound without a place)
    bool named(std::string_view file, float gain, const Vec3* at = nullptr, float speed = 1, float side = 0);
    using Sounds = std::map<std::string, std::shared_ptr<const SoundBuffer>, std::less<>>; // names without ".wav"
    // The match gets the server's WAVs. The local title keeps its own music across sessions. Decoding touches nothing
    // of the audio and may run on any thread.
    static Sounds decodeSounds(const std::vector<std::pair<std::string, std::span<const uint8_t>>>& files);
    void useProjectSounds(Sounds sounds);
    void addTitleSound(const std::string& file, std::span<const uint8_t> bytes);
    // speed: 1 = as recorded, faster is higher too; a running track glides to it
    void music(std::string_view sound, float gain, bool title, float speed = 1, float seconds = 0);
    // Loops beside the music (wind, surf): between beginLoops and endLoops those of this picture; they swell and fade,
    // one that is not named any more fades out and ends
    void beginLoops();
    void loop(std::string_view sound, float gain, bool title, float speed);
    void endLoops(float seconds);
    // One spoken clip at a time, in the language of the player: call it once per picture. Another name (or none) breaks off
    // the one before, the same name lets it go on to its end
    void speech(std::string_view sound, float gain, bool title, float speed, float seconds);
    struct Speech {
        std::string name;        // as the script asked for it
        bool        playing = false;
        float       level = 0;   // how loud at this moment, as a share of its loudest one
        float       seconds = 0; // its length at this speed, 0: there is no such file
    };
    const Speech& speaking() const { return speech_; }
    void uiClick();
    void uiHover();

private:
    struct Delayed {
        float          wait; // s
        Sound          sound;
        Mixer::Play    params;
    };
    // Step counter of a figure
    struct Walker {
        Vec3  feet;
        float distance = 0;   // m since the last step
        bool  onGround = true;
        float fallSpeed = 0;  // largest fall speed in the air (m/s, positive)
        float speed = 0;      // m/s horizontal, smoothed
        float still = 0;      // s without movement
        bool  valid = false;
    };

    void play(Sound sound, Mixer::Play params, float pitchSpread = 0.06f);
    Mixer::Play at(const Vec3& position, float gain, float minDistance, float maxDistance) const;
    Sound stepSound(const Vec3& feet) const;
    void walk(Walker& w, const Vec3& feet, bool onGround, float verticalSpeed, float dt, bool own,
              std::optional<bool> footfall);
    void updateAmbience(float dt, const World* world, float hours);
    void startAmbience(); // asks for the sounds of a world and starts its loops when they are made
    void updateWind(float dt, const World* world, const Wind& wind);

    struct VehicleVoices {
        Mixer::VoiceId engine = 0, skid = 0;
        float          rev = 0, slide = 0; // smoothed
        bool           heard = false;      // in the list of this frame
    };
    std::map<uint32_t, VehicleVoices> vehicles_;
    Sounds projectSounds_, titleSounds_;
    // The sound of this name; a script of a package names its own without the mark ("beep" for "@Pack/beep")
    static Sounds::const_iterator find(const Sounds& sounds, std::string_view name);
    // Keep a last reference while the mixer releases old voices. Free large samples on the game thread.
    std::vector<std::shared_ptr<const SoundBuffer>> retiredSounds_;
    Mixer::VoiceId musicVoice_ = 0;
    const SoundBuffer* musicBuffer_ = nullptr;
    float musicGain_ = 0, musicSpeed_ = 1;
    struct Loop {
        std::shared_ptr<const SoundBuffer> sound;
        Mixer::VoiceId voice = 0;
        float gain = 0, wanted = 0, speed = 1, wantedSpeed = 1;
    };
    std::vector<Loop> loops_;
    Speech speech_;
    std::shared_ptr<const SoundBuffer> speechSound_;
    Mixer::VoiceId speechVoice_ = 0;
    float speechAt_ = 0, speechLoudest_ = 0; // s from its beginning; RMS of its loudest moment
    float speechLoudness(float at) const;    // RMS around this moment (s)

    SoundBank            bank_;
    Mixer                mixer_;
    AudioDevice          device_;
    bool                 ready_ = false;
    std::mt19937         rng_{777};
    const World*         world_ = nullptr; // from update (ground of the footsteps)
    std::vector<Delayed> delayed_;
    Vec3                 listener_;
    // Ambience
    LandscapeLife        life_; // (useLife)
    Mixer::VoiceId       windVoice_ = 0, stormVoice_ = 0, rustleVoice_ = 0, cricketVoice_ = 0, rainVoice_ = 0;
    bool                 worldSoundsAsked_ = false;
    float                night_ = 0;               // 0 day .. 1 night (from the time of day)
    float                nextOwl_ = 6, nextFrog_ = 1;
    float                windLevel_ = -1;  // smoothed strength at the listener (< 0: none yet)
    float                foliage_ = 0;     // leafy plants around 0..1
    float                nextFoliage_ = 0; // s until the next count
    float                nextBird_ = 3, nextWater_ = 0;
    // Footsteps
    Walker               own_;
    std::map<uint8_t, Walker> others_;
    // Test recording
    std::filesystem::path recordPath_;
    std::vector<float>    recorded_;
    float                 recordCarry_ = 0; // fraction of a frame still missing
};
