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

// A match on the client: what the server sends about it (DefenseMsg), its structures (StructuresMsg, rules/
// Structure.h) and the enemies (MonstersMsg), prepared for the picture. Enemies are shown slightly in the past like the other players and interpolated between two
// known states; the client recognizes blow, hit and death from counters and health.
class DefenseView {
public:
    struct Shown {
        uint16_t    id;
        MonsterKind kind;
        Vec3        feet;
        float       yaw;
        int         health, maxHealth;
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
    bool active() const { return hasState_; } // a defense match is running (DefenseMsg received)

    // (What a phase means, the project says in its own words: its runes "Message to everyone", its HUD rune)
    void onDefense(const DefenseMsg& msg);
    void onStructures(const StructuresMsg& msg) { structures_ = msg.structures; }
    void onMonsters(const MonstersMsg& msg);
    // renderTick: server tick currently shown (estimated server time minus delay)
    void update(float dt, std::optional<double> serverSeconds);

    const DefenseState&       state() const { return state_; }
    const std::vector<BedView>& beds() const { return beds_; }
    const std::vector<StructureView>& structures() const { return structures_; }
    const BedView*            bedOf(uint8_t owner) const; // bed of this player, nullptr without
    float                     secondsLeft() const { return secondsLeft_; } // keeps running between the messages
    const std::vector<Shown>& shown() const { return shown_; }
    const Shown*              find(uint16_t id) const;
    // The own axe hits this creature (predicted, at the moment of impact): flash and flinch. The server's answer
    // shortly after does not trigger either again
    void                      predictHit(uint16_t id);
    std::vector<Event>        takeEvents() { return std::exchange(events_, {}); }

    // Structures, enemies and (during the attack) the enemy village into mesh. Beds (blanket in the owner's color, roster)
    // as the model from the file into models – if the model is not loaded (models = nullptr), as the fallback model
    // into mesh
    // defs: enemy kinds of the project (index = MonsterKind) – the look per enemy comes from them; structureDefs: the
    // same for the structures. models: beds from the file (empty = fallback model), figures: enemies and structures
    // with their own model. eye: camera – enemies farther away than
    // kFigureRange (game/SceneObjects.h) are not built (guards stand spread over the whole map)
    void appendMeshes(MeshData& mesh, std::vector<ModelInstance>* models, const World& world, uint32_t seed, float time,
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

    DefenseState                state_;
    std::vector<BedView>        beds_;
    std::vector<StructureView>  structures_;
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
