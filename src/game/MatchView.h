#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <span>
#include <vector>

#include "game/Bindings.h"
#include "models/MonsterModel.h"
#include "net/Protocol.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"

class World;

// A match on the client: what the server sends about it (MatchMsg), its structures (StructuresMsg, rules/
// Structure.h) and the enemies (MonstersMsg), prepared for the picture. Enemies are shown slightly in the past like the other players and interpolated between two
// known states; the client recognizes blow, hit and death from counters and health.
class MatchView {
public:
    struct Shown {
        uint16_t    id;
        MonsterKind kind;
        Vec3        feet;
        float       yaw;
        int         health, maxHealth;
        float       hurt = -1, death = -1; // s since the last hit and since it was defeated (-1 = not); a map in 2D
        float       attack = -1;           // s since its blow began (the wind-up; -1 = none); a map in 2D
        bool        moving = false;        // it walks (the server says so)
        bool        alive() const { return health > 0; }
    };
    // Events for sound and effects since the last takeEvents
    struct Event {
        enum class Kind { Hurt, Died, Swing } kind;
        uint16_t id;
        Vec3     at;
        int      damage = 0;
    };

    void clear();
    bool active() const { return hasState_; } // a match is running (MatchMsg received)

    // (What a phase means, the project says in its own words: its runes "Message to everyone", its screen rune)
    void onMatch(const MatchMsg& msg);
    // A part of the structures of the match (they arrive in parts with a revision). true: a new state is complete and
    // taken over – positions of those in the grid and the full health come from the templates and the terrain
    bool onStructures(const StructuresMsg& msg, std::span<const StructureDef> defs, const class Terrain& terrain);
    void onMonsters(const MonstersMsg& msg);
    // renderTick: server tick currently shown (estimated server time minus delay)
    // ahead: s later than the usual moment shown (100 ms in the past): a map in 2D shows the enemies where the server
    // has them by now as seen from the own predicted figure (the delay plus half the ping), moved on along their last
    // motion - whoever jumps on one must see it where the server checks it
    void update(float dt, std::optional<double> serverSeconds, float ahead = 0);
    static float delaySeconds(); // how far in the past enemies are shown (without ahead)

    const MatchState&       state() const { return state_; }
    const std::vector<StructureView>& structures() const { return structures_; }
    bool                      hasStructures() const { return structuresRevision_ != 0; } // a state arrived
    // The structure this player starts at (StructureDef::spawn, e.g. their bed); nullptr without
    const StructureView*      spawnOf(uint8_t owner, std::span<const StructureDef> defs) const;
    float                     secondsLeft() const { return secondsLeft_; } // keeps running between the messages
    const std::vector<Shown>& shown() const { return shown_; }
    const Shown*              find(uint16_t id) const;
    // The own axe hits this creature (predicted, at the moment of impact): flash and flinch. The server's answer
    // shortly after does not trigger either again
    void                      predictHit(uint16_t id);
    std::vector<Event>        takeEvents() { return std::exchange(events_, {}); }

    // Structures, enemies and (during the attack) the enemy village into mesh. Of the structures only those whose
    // picture can change (a crystal, a bed with the blanket in its owner's color – roster –, a model of the project):
    // the building pieces are in the fixed mesh of the game (structureIsStatic, Game::uploadBuildingMesh).
    // defs: enemy kinds of the project (index = MonsterKind) – the look per enemy comes from them; structureDefs: the
    // same for the structures. bedModel: the bed from its file is loaded (otherwise the fallback model), figures:
    // models from files. eye: camera – what is farther away than kFigureRange (game/SceneObjects.h) is not built
    // (guards stand spread over the whole map)
    void appendMeshes(MeshData& mesh, bool bedModel, const World& world, uint32_t seed, float time,
                      const std::vector<PlayerInfo>& roster, std::span<const MonsterDef> defs,
                      std::vector<ModelInstance>& figures, const Vec3& eye, std::span<const StructureDef> structureDefs);

private:
    struct Sample {
        uint32_t tick;
        Vec3     feet;
        float    yaw;
    };
    struct Monster {
        std::deque<Sample> samples;
        MonsterKind        kind = MonsterKind::Treant;
        MonsterPose        pose;
        int                health = 0, maxHealth = 1;
        uint8_t            swings = 0;
        bool               moving = false;
        bool               seen = true; // contained in the last MonstersMsg
        float              flash = 0;   // s: still glows this long after a hit
        float              predicted = 0; // s: a predicted hit applies this long (server hit without visuals)
        Vec3               lastFeet;
    };

    MatchState                state_;
    std::vector<StructureView>  structures_;
    std::vector<StructureView>  structuresIncoming_;  // parts of a new revision until all are here
    uint32_t                    structuresRevision_ = 0, incomingRevision_ = 0, incomingParts_ = 0;
    bool                        hasState_ = false;
    float                       secondsLeft_ = -1;
    std::map<uint16_t, Monster> monsters_;
    uint32_t                    latestTick_ = 0;
    double                      renderTick_ = 0;
    std::vector<Shown>          shown_;
    std::vector<Event>          events_;
    float                       time_ = 0;
    // Village: built once while it stands at the same spot
    MeshData                    village_;
    float                       villageX_ = 1e9f, villageZ_ = 1e9f;
};
