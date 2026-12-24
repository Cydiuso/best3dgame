#pragma once

#include "effects/TorchFire.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "models/PlayerModel.h"
#include "net/Protocol.h"
#include "renderer/MeshData.h"
#include "rules/PlayStyle.h"
#include "rules/SideScroller.h" // kNoFigure

// The other players on the server as this client sees them.
// Snapshots arrive at ~30 Hz and irregularly. Drawing therefore happens slightly in the past (kInterpolationDelay),
// interpolated between two known states – this looks smooth even if single packets are missing.
// Vehicles are the exception: the own vehicle collides with the others where they are on the server by now, and at
// speed that is meters ahead of where they were. So a vehicle is moved on from the interpolated state by its motion
// and its turning over that time (update: lead) and shown there – the model is what one collides with.
class RemotePlayers {
public:
    // The characters of the match: the most health and the pace of the blows of each player (must stay valid)
    void setStyles(const PlayStyles* styles) { styles_ = styles; }
    struct Shown {
        uint8_t     id;
        std::string name;
        uint32_t    color; // sRGB 0xRRGGBB
        Vec3        feet;  // interpolated position (a vehicle: moved on to where it is by now)
        Faction     faction;
        Race        race;
        int         health, maxHealth; // health points (from the server), 0 = dead
        bool        lying = false;     // lies in bed (head towards yaw)
        float       yaw = 0;
        bool        vehicle = false;   // looks like a vehicle (figure car or kart): no footsteps
        uint8_t     character = 0;     // number of the character played (PlayStyles)
        uint8_t     figure = kNoFigure; // PlayerState::figure: the look (a kart is smaller than the car: vehicleRules)
        uint8_t     pick = kNoPick;     // PlayerState::pick: the figure chosen (its picture in 2D)
        Vec3        velocity;          // motion in the world at the shown moment (m/s)
        float       flash = 0;         // s it still glows after a hit
        float       hurt = -1;         // s since the last hit (-1 = none yet): a map in 2D shows it as for the own figure
        bool        onGround = true;   // stands on something (from the snapshot)
        bool        crouched = false;  // crouches in the side view (from the snapshot)
        bool        burst = false;     // defeated by falling apart (kSideBurst)
        float       swing = -1;        // s since its last blow began (from the counter of blows), -1 = none
        std::optional<bool> footfall;   // rig: a boot touched down this frame, otherwise use distance
    };

    // Another player wound up for a blow (for the sound)
    struct Swing {
        uint8_t id;
        float   seconds; // duration of the blow (speed of the equipment)
    };

    void clear();
    void setLocalId(uint8_t id) { localId_ = id; }

    void onSnapshot(const SnapshotMsg& snapshot);
    // Estimated server time in s (from the server tick); the same on all clients. nullopt before the first snapshot
    std::optional<double> serverSeconds() const {
        return timeSynced_ ? std::optional<double>(serverTime_ / kTickRate) : std::nullopt;
    }
    // Hit: the figure flinches back briefly (visuals only)
    void startHurt(uint8_t id);
    // Displayed (interpolated) position of a player; nullptr if they cannot be seen right now
    const Shown* find(uint8_t id) const;
    // The whole interpolated state of a shown player (motion, powers); nullptr if unknown
    const PlayerState* stateOf(uint8_t id) const {
        const auto it = remotes_.find(id);
        return it != remotes_.end() && !it->second.samples.empty() ? &it->second.current : nullptr;
    }
    // Returns joins/leaves as message texts
    void onPlayerList(const PlayerListMsg& list, std::vector<std::string>& events);

    // Advance time, interpolate states, animation. ground: height under the wheels or feet of a figure,
    // empty = they stand level. lead: how many seconds a figure in this state is
    // moved on from the interpolated past (0 = shown as interpolated; empty = nobody is moved on)
    void update(float frameTime, const std::function<float(const Vec3&)>& ground = {},
                const std::function<float(const PlayerState&)>& lead = {}, const PlayerRigs* rigs = nullptr);

    // Figures of the living players (the dead disappear until revival)
    // Figures into mesh; whoever carries a torch ends up in torches with the position of the flame (if given)
    // toon: side view – there everyone shows the chosen figure (PlayerState::figure); the sprout goes into this mesh
    // (cel shading). nullptr = race as saved. hide: who is left out of the picture (e.g. off the stage of the choice)
    // held: tools with a model file of their own go there (models/PlayerModel.h appendPlayerModel)
    // muzzles: where the barrel of the gun in the hand of each one ends (by player id)
    void appendMeshes(MeshData& mesh, std::vector<TorchFlame>* torches = nullptr, MeshData* toon = nullptr,
                      const std::function<bool(const Shown&)>& hide = {}, std::vector<ModelInstance>* held = nullptr,
                      std::map<uint8_t, Vec3>* muzzles = nullptr, const PlayerRigs* rigs = nullptr) const;

    void recoil(uint8_t id) {
        if (auto it = remotes_.find(id); it != remotes_.end()) it->second.animation.fire();
    }
    const std::vector<Shown>&      shown() const { return shown_; }
    // Blows begun since the last call (clears the list)
    std::vector<Swing>             takeSwings() { return std::exchange(swings_, {}); }
    const std::vector<PlayerInfo>& roster() const { return roster_; } // all including the own player

private:
    struct Sample {
        uint32_t    tick;
        PlayerState state;
    };
    struct Remote {
        std::deque<Sample> samples;
        PlayerState        current;
        PlayerAnimation    animation;
        CarLook            car;       // a vehicle: how it leans, steers and rolls
        float              turnRate = 0; // rad/s: how its heading turns (smoothed; for moving it on)
        float              lead = 0;     // s: how far it is moved on now (follows the wish of the game softly)
        bool               valid = false;
        uint8_t            chops = 0; // last seen blow counter (new value -> play the blow)
        uint8_t            lives = 0; // revivals: new value -> jump to the camp instead of gliding
        int                health = 0;
        float              flash = 0; // s: still glows this long after a hit
        float              hurt = -1; // s since the last hit (-1 = none)
    };

    const VitalRules& vitalsOf(uint8_t character) const {
        return styles_ ? styles_->character(character).vitals : kPlainVitals;
    }

    const PlayStyles*         styles_ = nullptr;
    uint8_t                   localId_ = 255;
    std::map<uint8_t, Remote> remotes_;
    std::vector<PlayerInfo>   roster_;
    bool                      hasRoster_ = false;
    double                    serverTime_ = 0; // estimated current server tick
    double                    clockError_ = 0; // ticks the clock is behind the snapshots (averaged), still to make up
    bool                      timeSynced_ = false;
    uint32_t                  latestTick_ = 0;
    std::vector<Shown>        shown_;
    std::vector<Swing>        swings_;
};
