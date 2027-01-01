#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <span>
#include <map>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "net/Discovery.h"
#include "logic/LogicNodes.h"
#include "logic/Project.h"
#include "core/Text.h"
#include "rules/Combat.h"
#include "rules/CharacterGraph.h"
#include "rules/Crafting.h"
#include "rules/Pathing.h"
#include "rules/Match.h"
#include "rules/Resources.h"
#include "rules/Equipment.h"
#include "rules/Faction.h"
#include "rules/DriveAi.h"
#include "rules/NpcAi.h"
#include "rules/PlayerMovement.h"
#include "world/LogPhysics.h"
#include "net/GroundSync.h"
#include "world/GroundPhysics.h"
#include "world/World.h"
#include "math/Random.h"
#include "net/Protocol.h"
#include "net/Socket.h"
#include "scene/LiveObjects.h"
#include "scene/Scene.h"
#include "server/AiRunner.h"
#include "server/WorldStore.h"

struct ServerConfig {
    uint16_t    port = kDefaultPort;
    int         maxPlayers = 16;
    std::string name = "best3dgame Server";
    std::string hostName;       // the player who hosts it in the game (empty: a server of its own)
    bool        joinable = true; // others can join from the start (a world started alone: once the rules allow it)
    // Reason the players see when the server is shut down
    std::string shutdownMessage = trKey("The server was shut down.");
    bool        consoleHelp = true; // show console commands at startup (not when hosted in the game)
    bool        ai = false;         // AI in the chat: start Claude Code itself on "/ki" (AiRunner); console "ai on|off"
    std::optional<uint64_t> random;  // tests (--random N): the same random numbers in every run, else different ones
    std::string tryScene;           // a scene of the project the match is to try (the editor's "Play" in a scene its
                                    // templates name, --try-scene): the rules ask for it (node "Scene is tried out")
    bool        exitWhenEmpty = false; // end (saving) when the last player has left (--exit-when-empty: the editor's
                                       // online test, so no server is left behind)
};

// Dedicated server: accepts connections, simulates all players authoritatively at 60 Hz and distributes snapshots to
// all clients. The world (seed) and the save states come from the WorldStore; saving happens when a player leaves,
// every minute and on shutdown.
// Computer players (Client::bot) take free player slots: the rules ask for them (node "Set computer players"), a
// project with "opponents N" keeps N of them while humans are there. For the clients they are players like any other,
// only without a connection and save state.
class Server : private LogicHost {
public:
    Server(const ServerConfig& config, WorldStore& store);

    // Opens the UDP port. Optionally before run(), to learn about errors (port taken) right away.
    bool open(std::string& error);

    // Runs until requestStop() is called or "quit" is entered. Returns the exit code.
    // Opens the port itself if open() has not been called yet.
    int run();

    // Thread-safe (e.g. from the Ctrl+C handler)
    void requestStop() { stop_ = true; }

    // A private host can suspend its whole simulation, including packet processing.
    void setPaused(bool paused) {
        paused_ = paused;
        if (!paused) paused_.notify_one();
    }

    // Thread-safe: nobody else is here and nobody may join - the player of a hosted server is alone
    bool alone() const { return alone_; }

    // Thread-safe: what this match tells those who look for a game, and whether they can join now (platform/Online.h)
    struct Announced {
        GameAnnouncement match;
        bool             open = false;
    };
    Announced announced() const {
        std::lock_guard lock(announcedMutex_);
        return announced_;
    }

    // Thread-safe: line from the console, executed in the next tick
    void queueConsoleLine(std::string line);
    // Thread-safe: values of templates for the running match (changeTemplates), taken over before the next tick
    void queueTemplates(std::span<const TemplateChange> changes);

private:
    struct Client {
        bool        active = false;
        // Computer player of a match (setBots): no connection and no save state either, but a player like the humans
        // for the rules – it has values, is in volumes, picks things up, triggers the actions of its character
        bool        bot = false;
        uint32_t    pieceAnswersAt = 0;    // the tick in which it got so many answers about loose pieces of the ground
        size_t      pieceAnswers = 0;
        bool        chosen = false; // confirmed the figure choice of the character (action ChooseFigure; a bot: always)
        DriveBrain  driver;             // bot at the wheel (rules/DriveAi.h)
        NpcBrain    brain;              // bot on foot that goes for the players it may hurt (rules/NpcAi.h)
        // ... what it knows of the others (by player ID): when it last saw or heard each (s) and where it was then.
        // It goes only for those it knows about, else it roams the map (roamGoal: a spawn point, until roamUntil)
        struct Sense {
            double at = -100;
            Vec3   feet;
        };
        std::vector<Sense> senses;
        NpcTraits   traits;             // how it perceives and fights (node "Behavior of a computer player")
        Vec3        roamGoal;
        double      roamUntil = -1;
        float       roamNearest = 0;    // m: the closest it came to roamGoal so far
        double      roamCloserAt = 0;   // when it last came closer by a bit (stuck in a corner: another goal)
        double      lastNoiseAt = -100; // s: its last shot or blow - computer players near it hear it
        FlowField   way;                // ... its way there around the structures in the grid (Server::fightAsBot)
        Vec3        wayGoal;
        double      wayAt = -1;         // when the way was built (-1 = not yet / the structures changed)
        std::array<double, kMaxCharacterActions> botPressAt{}; // bot: per action of its character, from when on again
        std::vector<Vec3> walk;         // bot on foot: its way over the map (Server::walkGrid_), corner points
        size_t      walkAt = 0;         // ... the next of them
        Vec3        walkGoal;           // ... where it leads
        double      walkPlannedAt = -1; // ... when it was planned (-1 = not yet)
        bool connected() const { return active && !bot; } // a human: packets go there, a save state exists
        NetAddress  address;
        NetAddress  localAddress;       // own address the client writes to (sender of the answers)
        uint32_t    nonce = 0;
        std::string name;
        uint8_t     color = 0;
        Race        race = Race::First; // from the save state, otherwise as requested (ConnectMsg)
        Faction     faction = Faction::First; // its side (the save state, a wish or the smallest side)
        int         team = 0; // who it fights, set by the rules (node "Set team of the player"): 0 = its faction, -1 = alone
        PlayerState state;
        Vec3        knock;              // computer player only: knockback after a hit (m/s, decays)
        uint32_t    lastSequence = 0;   // last simulated command
        float       credit = 0;         // how many commands may be simulated right now (against speed hacks)
        uint32_t    lastClientTimeMs = 0;
        double      lastClientTimeAt = 0;
        double      lastHeard = 0;      // time of the last packet
        bool        playing = false;    // its first input has arrived: until then it makes the world and says nothing
        double      joinedAt = 0;
        Inventory   inventory;
        uint32_t    lastAction = 0;     // last processed action
        uint32_t    lastChatSeq = 0;    // last arrived chat line
        uint32_t    inventoryRevision = 0;
        uint32_t    inventoryGrants = 0; // changes by the server (what a plant gave)
        bool        inventoryDirty = false; // send the inventory message in the next tick
        float       swingCredit = 2;    // blows (tree or enemy) in stock, against striking too fast
        double      sideSwingReady = 0; // s: side view - the next blow ahead counts from then on
        uint8_t     chops = 0;          // counts the blows, goes out with the snapshot (animation)
        // Combat (see Combat.h)
        Vitality    life;
        float       restRegen = 0;      // health per s of the structure the figure lies in (state.lying)
        // Save state
        std::string key;                // player key (file name of the save state)
        bool        returning = false;  // save state was loaded
        double      earlierPlaySeconds = 0;
        std::string firstSeen;
        // Side view (ServerMatch.cpp updateSideGame): report events only once; expiry of the powers
        bool        fell = false;
        float       sideFeetY = 0;      // m: the height of the feet at the last check - a fast fall crosses the top of an
                                        // enemy between two checks
        // Character and camera (numbers among styles_; the logic switches them). Copied into state every tick, so
        // spawning anew (state = ...) keeps them (applyStyle)
        uint8_t     character = 0, camera = 0;
        // Signals of the rules to the runes of this client (SignalMsg): each goes out with several snapshots
        struct Signal {
            SignalMsg::Signal signal;
            int               sendsLeft = 0;
        };
        std::vector<Signal> signals;
        uint16_t    nextSignal = 1;
        uint64_t    inVolumes = 0;      // volumes of the map the player stands in (bit = index in volumes_)
        uint64_t    touching = 0;       // live objects of the map the player touches (bit = index in live_)
        // Values the rules keep per player under a name (nodes "Value of the player": resources, score, cooldowns).
        // They go to the screen rune of this client (ScreenMsg)
        std::vector<std::pair<std::string, double>> values;
        bool        screenDirty = true;
        double      screenSentAt = -100, screenFullAt = -100; // the last update, the last one with all values
        double      screenQuickAt = -100; // the last look in between, for what had just changed
        double      screenShownAt = -100; // when anything went out at last
        int         screenUpdates = 0; // how many it got
        uint32_t    templatesKnown = 0;  // the changes of templates it has (TemplatesKnownMsg)
        double      templatesSentAt = -100;
        uint16_t    screenUpdate = 0;  // number of the last one
        double      powerUntil[kPowerCount] = {}; // per power: > 0 = then it expires (PlayerState::powers)
    };

    // An enemy (no connection, no player slot). Moves with simulatePlayer, decides with thinkNpc (target: players
    // nearby, otherwise what its order says)
    struct Monster {
        uint16_t    id = 0;
        MonsterKind kind = MonsterKind{};
        PlayerState state;
        Vitality    life;
        int         maxHealth = 1, damage = 1, structureDamage = 1;
        float       speed = 1;      // factor on the walking speed (Wave::speed)
        float       stuckFor = 0;   // s without progress towards the target (then attack the next structure in the way)
        float       progressRef = 1e9f; // distance or path cost to the target at the last progress
        NpcBrain    brain;
        uint8_t     swings = 0;     // counts the blows (animation at the clients)
        double      removeAt = 0;   // defeated: then disappear (death animation at the clients)
        bool        moving = false;
        Vec3        knock;          // knockback after a hit (m/s, decays)
        // Current blow (kMonsterStrikeAt): target and direction are fixed when winding up, the hit lands at the end
        float       strikeIn = -1;  // s until the hit, < 0: no blow
        float       strikeYaw = 0;  // radians, direction of the blow
        int         strikePlayer = -1;
        uint16_t    strikeBlocker = 0;   // Structure::id of one in its way, 0 = none
        uint16_t    strikeStructure = 0; // Structure::id, 0 = none
        bool        missed = false; // last blow missed (clients: arm swings through)
        // Guard (rules/Match.h): put at a spot by the map (it does not count towards the wave)
        bool        guard = false;
        uint32_t    entity = 0;     // its object in the scene (save state: defeated guards)
        Vec3        home;           // its spot: where it appeared – what every enemy without an order guards
        float       homeYaw = 0;    // radians, view at its spot
        // Side view: patrols
        float       patrolDir = -1; // -1 to the left, +1 to the right
        int         turnWait = 0;   // ticks in which it does not turn around again
        double      pushedUntil = 0; // s (server clock): a blow pushed it back, it does not patrol until then
        // Behavior from the logic (ServerRunes.cpp): an order applies until the next one; None = as usual (it guards
        // its spot). Attack: march to a structure (around the others in the grid or through them) and strike it. The
        // movement itself stays here in C++
        enum class Order : uint8_t { None, GoTo, Pursue, Flee, Attack, Hold };
        Order       order = Order::None;
        uint16_t    orderStructure = 0; // Attack: Structure::id
        Vec3        orderPlace;         // GoTo: there; Flee: away from there; Hold: its spot
        float       orderDistance = 0;  // Flee: this far away is far enough
        int         orderPlayer = -1;   // Pursue
        bool        orderDone = false;  // "Enemy arrives" already reported
        bool        sees = false;       // a player within its attention (events "notices" / "loses")
        float       thinkIn = 0;        // s until the next event "Enemy thinks"
        float       speedFactor = 1;    // set by the logic, on the speed of its template
        struct Memory {                 // what the logic lets it remember (name = number among the texts)
            int    name = -1;
            double value = 0;
        } memory[4];
    };
    void finishStrike(Monster& m, double now); // blow hits (or misses)
    const MonsterDef& defOf(const Monster& m) const { // values of its template
        return monsterDefs_[std::min((size_t)m.kind, monsterDefs_.size() - 1)];
    }
    static constexpr float kMonsterGap = 0.35f; // m of air between two enemies (in addition to the body radius)
    bool nearBox(const Vec3& p, float distance) const;

    // --- Logic of the game mode (ServerLogic.cpp): the flow of the match comes as a graph from the project ---
    // Values with which enemies currently appear (node "Welle starten"; otherwise those of the template)
    struct WaveValues {
        uint8_t kind = 0;        // template
        int     health = 55, damage = 7, structureDamage = 3;
        float   speed = 0.45f;   // factor on the walking speed of the players
        float   interval = 1.5f; // s between two enemies of the wave
    };
    void spawnMonsterAt(float x, float z, const WaveValues& values, double now);
    // A started wave that has not sent all its enemies yet; several run side by side
    struct Wave {
        WaveValues values;
        int        toSpawn = 0;
        double     nextAt = 0;   // server time of its next enemy
        float      x = 0, z = 0; // the enemy spawn point it comes from
    };
    static constexpr size_t kMaxWaves = 8; // at once; one more takes the place of the oldest
    int enemiesToCome() const {
        int sum = 0;
        for (const Wave& w : waves_) sum += w.toSpawn;
        return sum;
    }
    struct PendingEvent {
        LogicEvent event = LogicEvent::Count;
        uint8_t    count = 0;
        double     args[4] = {};
        std::optional<ActionBits> actions{}; // command that triggered a PlayerAction
        std::string letters{}; // TextSubmitted only, copied with the pending event
        // Who hears it (LogicScope): -1 = everyone. only: just this program (the timer of an object rune);
        // templateKind: an event of an enemy of this template; object: an event of this live object
        int        only = -1, templateKind = -1, object = -1;
    };
    struct LogicTimer {
        int    name = 0;     // index of the name in LogicProgram::texts
        double at = 0;       // server time at which it expires
        float  interval = 0; // > 0: repeats
        int    owner = -1;   // program of an object rune that started it (only it hears it); -1 = all
    };
    // Which events a program hears beyond those for everyone: the rune of one object of the map only hears the
    // events of that object, the behavior rune of templates only those of their enemies
    struct LogicScope {
        int      object = -1;   // live object it belongs to (index in live_), -1 = none
        uint64_t templates = 0; // templates whose behavior it is (bit = MonsterKind), 0 = none
    };
    void        loadProject();                 // load the project of the world and compile its graph
    WaveValues  templateWave(int kind) const;  // values of a template
    void        fireLogic(LogicEvent event, std::initializer_list<double> args = {}); // queue an event
    void        fireEnemyLogic(LogicEvent event, const Monster& m, std::initializer_list<double> args); // of an enemy
    void        fireObjectLogic(LogicEvent event, int object, std::initializer_list<double> args);     // of a live object
    double      logicTextOf(std::string_view text) const; // number of a text among the programs, -2 = no node names it
    bool        logicWants(LogicEvent event) const;       // some program has a rule for it
    void        logicCallMore(LogicFn fn, const double* in, double* out, std::span<const std::string> texts);

    // --- What runes do beyond the rules of the match (ServerRunes.cpp) ---
    // Live objects of the map: the logic moves, turns, hides them (scene/LiveObjects.h)
    struct ObjectMotion {
        Vec3   from, to;                   // offset (m)
        double start = 0, end = 0;         // server time; end <= start: no movement
        float  turnFrom = 0, turnTo = 0;   // degrees
        double turnStart = 0, turnEnd = 0;
    };
    void        loadObjects();                      // after the scene and the project: live objects and their runes
    void        updateObjects(double now);          // one tick: move, who touches what
    void        objectsChanged();                   // colliders, volumes; send
    void        sendObjects();
    int         objectByText(double text) const;    // live object named by a text pin ("" = that of the running rune)
    int  modelNumber(const std::string& file); // for LiveObjects::set: 0 = the own model of the object
    std::set<std::string> missingModels_;      // (told once each)
    void        handleUseObject(Client& client, int object);
    // A button of the screen rune (number of its name among screenButtonNames) -> event "Player pressed a button"
    void        handleButton(Client& client, const PlayerAction& action);
    void        mergeBoxes();                       // boxes_ = structures in the grid + blocks of the map + live blocks; furniture_
    LiveObjects               live_;
    std::vector<ObjectMotion> motions_;            // per live object
    WalkGrid                   walkGrid_;         // where computer players on foot walk on the map (its fixed shapes and blocks)
    // A map without a ground (Scene::noGround): whoever falls below this height (m; 10 m below the lowest thing of the
    // map) has fallen off - the event "Player fell off", and defeated (updateFalls). -1e9: a map with a ground
    float                      fallDepth_ = -1e9f;
    void                       updateFalls(double now);
    // "Player was defeated" with who did it: the player who hurt them last, if another player (a frag)
    void                       firePlayerDefeated(size_t id);
    void                       hurtPlayer(Client& c, double damage, const Client* by, double now);
    std::vector<ShapeCollider> fixedShapes_;       // shapes of the map that never move (shapes_ = these + live ones)
    std::vector<RoadSegment>   roads_;              // roads of the map (driving off them is slower)
    PropPhysics                props_;              // loose objects of the map (cones, crates) with Jolt
    std::vector<PropMover>     propMovers_;         // buffer: who shoves them in this tick
    std::vector<BoxCollider>   crateTops_;          // a map in 2D: the tops of the crates after the last step (platforms)
    std::vector<uint8_t>       propsMoving_;        // per object: moved when last sent (one more message at rest)
    void                       updateProps();
    bool                      objectsDirty_ = false;
    bool                      objectsMoving_ = false;
    // Projectiles ("Shoot projectile", "Enemy shoots"): fly straight, hurt the first they meet
    struct Projectile {
        uint16_t id = 0;
        Vec3     position, velocity;
        float    left = 0;       // m of its range
        int      damage = 0;
        int      player = -1;    // who shot (hurts enemies); -1: an enemy shot (hurts players)
        int      name = -2;      // number of its name among the texts (event "Projectile lands")
        bool     grounded = false; // shot by a vehicle: it follows the ground and the roads at this height above them
        ProjectileLook look = ProjectileLook::Fire;
        Vec3     origin;         // where it started
        bool     noted = false;  // its shot is among shotNotes_
    };
    void        shoot(const Vec3& from, const Vec3& direction, float speed, int damage, float range, int player, int name);
    void        noteShot(Projectile& p);
    // Shots fired and projectiles ended, for the next kNoteSends messages (ProjectilesMsg)
    struct ShotNote { ProjectilesMsg::Shot shot; int sends = 0; };
    struct EndNote  { ProjectilesMsg::End end; int sends = 0; };
    std::vector<ShotNote>     shotNotes_;
    std::vector<EndNote>      endNotes_;
    void        updateProjectiles(double now);
    void        sendProjectiles();
    std::vector<Projectile>   projectiles_;
    uint16_t                  nextProjectile_ = 1;
    bool                      projectilesShown_ = false;
    // Hurt an enemy (blow, projectile, logic): events "Enemy is hit" / "Enemy was defeated". player: -1 = nobody
    bool        damageMonster(Monster& m, int damage, int player, double now);
    Monster*    monsterById(double id);
    // Values of a player by name, and what goes to the screen rune of a client
    double*     playerValue(Client& c, const std::string& name, bool create);
    void        noteShownValues(double now);
    void        resetVariables();
    WorldStore::KeptValues keptValues();
    // A moment of the match (nodes "Keep this moment" ...): the ground of pixels with what was dug, the saved variables of
    // the rules (LogicVm::storedValues, per program) and the random numbers. While one is shown the present waits, with
    // the variables kept for new worlds too; a save writes the present
    struct Moment {
        PixelGround                      ground;
        std::vector<std::vector<double>> values;
        Random                           random{0};
        bool                             written = false; // in the folder of the world as it is
    };
    Moment      momentNow(bool withKept) const;
    void        returnTo(const Moment& moment, bool withKept);
    void        keepMoment(int place);
    // Saves the world and keeps a copy of it beside it, which stays as it is (WorldInfo::copy). Empty + error if it cannot
    std::string saveCopy(std::string& error);
    bool        showMoment(int place);
    bool        leaveMoment();
    void        forgetMoments();
    void        loadMoments();
    void        saveMoments();
    // Grounds kept beyond the match (nodes "Keep the ground" ...): places 0 .. -15 in memory, 1 .. kKeptGrounds a file of the
    // project (WorldStore::saveKeptGround). A place that does not exist: false
    bool        keepGround(double place);
    bool        showGround(double place);
    void        forgetGround(double place);
    bool        hasGround(double place);
    // The ground is so many pixels high and as the map has it: true if it had another height. Every player hears of it
    bool        fitGround(int height);
    void        resetGround(double metres); // as the map has it, so high (node "Restore pixel ground"; 0: as high as the map)
    int         removePicture(double x, double y); // -> its frame, 0: none there
    std::array<std::optional<PixelGround>, kGroundsInMemory> groundsInMemory_; // place 0, -1 ...
    std::array<std::optional<bool>, kKeptGrounds> groundKept_; // whether the file of a place fits, once it was looked at
    // Every saved or kept value of a program of the match as it is in the present: fn(variable, name, value)
    void        forEachStored(size_t program, const std::function<void(const LogicProgram::Variable&, std::string, double)>& fn) const;
    std::array<std::optional<Moment>, kMoments> moments_;
    std::optional<Moment>                       present_;
    void        keepVariables();
    void        sendScreenValues(Client& c, double now, bool quick);
    // The variables of the rules shown "for a screen rune" as they are, and since when (sendScreenValues)
    struct ShownVariable {
        std::string        name;
        std::vector<float> entries;
        double             changedAt = -100;
    };
    std::vector<ShownVariable> shown_;
    WorldStore::KeptValues     kept_; // what the rules keep for new worlds, as it was last read or written
    // Who may join (node "Let others join") and what the rules tell those who look for a game (net/Discovery.h)
    bool                       joinable_ = true;
    std::atomic<bool>          alone_ = false;
    GameAnnouncement           announcement_;
    Announced                  announced_; // copied from it in every tick
    mutable std::mutex         announcedMutex_;
    int                        answersLeft_ = 0; // to those who look, per second
    void        answerGameQuery(const NetAddress& from, const NetAddress& local, uint32_t nonce);
    double                     shownChangedAt_ = -100;
    // What changed goes out with every update for this long (s), in case one is lost; then only with the full ones
    static constexpr double    kScreenRepeatSeconds = 0.35;
    static constexpr double    kScreenQuickSeconds = 0.03; // between two updates at least (two ticks)
    void        sendSound(Client& c, std::string_view name, float loudness, const Vec3* at);
    bool                      wasNight_ = false;   // events "Day begins" / "Night begins"
    CharacterGraphs           characterGraphs_;    // graphs of the character runes (rules/CharacterGraph.h)
    std::vector<LogicScope>   logicScopes_;        // per program
    std::vector<int>          logicCallers_;       // programs that wait for a script they called (beginScript)
    int                       logicRunning_ = -1;  // program that runs right now (nodes "this object", timers)
    void noteWatched(size_t program);              // for an editor that watches the match (logic/LogicWatch.h)
    bool                      wantsThink_ = false, wantsTouch_ = false; // a rule asks for these frequent events
    bool                      wantsProjectileHit_ = false; // a rule asks whom the projectiles of players hit
    void        runLogic(double now);          // execute queued events (never inside the loop over enemies)
    void        logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override;
    LogicVm*    beginScript(std::string_view path) override; // a rune calls a function of a script of this match
    void        endScript() override;
    void        enterPhase(int phase, float seconds, bool announce); // announce: event "Phase beginnt", save
    std::string skipPhase(double now);         // debug/API: as if the time of the phase were up; name of the new phase
    void        updateLogicTimers(double now);
    // Content for the clients (net/Content.h): templates of the project and the map, packed once
    void        buildContent();
    void        sendContent(const Client& client, const ContentRequestMsg& request) const;
    // Values of templates that changed while the match runs (editor, server API "template"). false + problem: nothing of
    // it, or not all of it. The rules, the characters and every client have them from then on; what a rune or script
    // has computed or remembered stays (event "Templates changed"). The content stays as it was: whoever joins gets
    // the changes behind it (sendTemplates)
    bool        changeTemplates(std::span<const TemplateChange> changes, std::string& problem);
    void        takeCatalogs();          // what the engine computes with, from the templates of project_
    void        sendTemplates(double now);
    struct ChangedValue {
        uint32_t    revision = 0;
        uint16_t    index = 0;           // of the template; the value stands in project_
        std::string property;
    };
    std::vector<ChangedValue> templateChanges_; // by revision; a value that changed again only once, with its newest
    uint32_t                  templateRevision_ = 0;
    std::vector<std::string>  contentFiles_;    // the files of the project the clients of this match have
    std::vector<uint8_t>      content_;
    uint32_t                  contentHash_ = 0;
    Project                   project_;
    // Programs of the match (logic/Project.h Rune): the runes of the project in their order, then the rune of the map
    // (Scene::rune). All have the same texts (numbers of timer and volume names); every event goes to all of them
    std::vector<LogicVm>      logics_;
    std::vector<std::string>  logicRunes_;     // path of the rune of each program
    std::vector<std::string>  logicTexts_;     // the texts all of them share
    std::string               mapRune_;        // rune of the map (empty = none, or it did not compile)
    std::vector<MonsterDef>   monsterDefs_;    // per template (index = MonsterKind)
    std::vector<PendingEvent> logicQueue_;
    const PendingEvent* currentEvent_ = nullptr; // points to the local copy while its rules run
    std::vector<LogicTimer>   timers_;
    double                    logicNow_ = 0;   // time of the current tick (for the nodes)
    int                       phaseIndex_ = 0; // phase of the project (ModePhase)
    int                       resumePhase_ = 0; // it continues with this after loading (a fight is not saved)
    float                     resumeSeconds_ = -1;
    bool                      timeUpFired_ = false; // "time up" already reported
    bool                      waveActive_ = false;  // a wave is running ("all enemies defeated" is still pending)
    bool                      matchSave_ = false; // save after the rules

    // Chat and AI (ServerChat.cpp): lines of the players to everyone; "/ki TEXT" additionally goes into aiQueue_, which
    // the host's MCP server (tools/mcp) fetches via admin packets. Admin packets start with "B3DAI " and are only
    // accepted from this machine (127.0.0.1 or ::1) – so other players cannot send commands
    struct AiRequest {
        uint32_t    id;
        uint8_t     player;
        std::string name, text;
    };
    void handleChat(Client& client, const ChatSendMsg& msg, double now);
    void addChatLine(ChatLine::Kind kind, std::string from, std::string text, double now);
    void sendChat(double now);
    bool handleAdminPacket(const NetAddress& from, const NetAddress& local, std::span<const uint8_t> packet, double now);
    std::string adminCommand(const std::string& command, std::string args, double now);
    struct AdminCommand; // server API (ServerChat.cpp): name, arguments, description, execution
    static const std::vector<AdminCommand>& adminCommands();
    std::string aiSay(std::string text, bool goesOn, double now);
    std::string playerJson(const Client& c, double now) const;
    std::string adminStateJson() const;
    Client*     clientById(int id);
    std::vector<ChatLine>  chat_;              // the last lines
    uint32_t               nextChatId_ = 1;
    double                 chatActiveUntil_ = 0; // the chat is sent repeatedly until then
    bool                   chatDirty_ = false;
    std::deque<AiRequest>  aiQueue_;
    uint32_t               nextAiId_ = 1;
    double                 aiThinkingUntil_ = 0; // the AI is working on a request ("AI is thinking" in the chat)
    bool                   aiThinkingSent_ = false;
    double                 aiPolledAt_ = -100;
    void                   updateAi(double now); // start Claude Code when requests are waiting (AiRunner)
    AiRunner               aiRunner_;
    bool                   aiAuto_ = false;      // ServerConfig::ai, switchable with "ai on|off"
    bool                   aiWasRunning_ = false;
    double                 aiStartedAt_ = -100, aiRetryAt_ = 0;  // the MCP server asked last at this time (otherwise: hint in the chat) // a building piece closer than distance (horizontally)
    Vec3 spreadOut(const Monster& m, const Vec3& next, double now) const; // spread the group (adjust the path target)

    void receivePackets(double now);
    void handleConnect(const NetAddress& from, const NetAddress& local, const ConnectMsg& msg, double now);
    void handleInput(Client& client, const InputMsg& msg, double now);
    void handlePlayerActions(Client& client, const std::vector<PlayerAction>& actions, double now);
    void handlePickBillet(Client& client, int tree, int index);
    void handleChop(Client& client, int tree, double now);
    void handleAttack(Client& attacker, int target, double now);
    void updateLife(Client& client, double now); // healing and revival
    NpcAction fightAsBot(Client& c, const MoveObstacles& obstacles, double now); // a computer player on foot
    // The actions its character marks for computer players (CharacterAction::bot) that it presses in this step; one
    // pressed because an opponent is near turns the command's view to them (a shot flies where one looks)
    ActionBits pressBotActions(Client& c, const CharacterStyle& style, const MoveObstacles& obstacles, double now,
                             bool sooner, PlayerCommand& cmd);
    void      senseAsBot(Client& c, const MoveObstacles& obstacles, double now); // whom it sees or hears
    void      newBotLife(Client& c); // its distance and aim for this life (from its traits)
    void      keepOffEdges(const Client& c, PlayerCommand& cmd) const; // no step of a computer player into an abyss
    // Computer players of a match (Client::bot; node "Set computer players", server API `bots`)
    static constexpr int kMaxBots = 12;
    bool opponentsJoined_ = false; // the computer opponents of the project joined with the first human
    // Add or remove until there are this many. strength: how fast they drive (1 = nearly all their vehicle has)
    void setBots(int count, std::string_view character, double now, float strength = 1.0f);
    int  botCount() const;
    void updateBots(double now);                  // one tick: each decides its keys and moves like a player
    // One command of a player or computer player: the rules hear of the actions whose key went down, then the step
    void stepClient(Client& client, PlayerCommand command, const MoveObstacles& obstacles);
    // Obstacles for the movement of self: the other living figures and the lying trunks
    MoveObstacles obstaclesFor(const Client& self);
    void applyVehicleHits(std::vector<VehicleBody>& bodies);
    // Start point in the camp of the faction (randomly spread, so not everyone stands on top of each other)
    PlayerState campSpawn(Faction faction);
    Faction     smallestFaction() const; // the side of the project with the fewest players (a new one joins it)
    bool        setFaction(Client& c, int index); // to this faction of the project (0 = the first) and its camp
    bool        setRace(Client& c, Race race);    // only a race the project has (its templates "race")
    // The player plays with this figure template (FigureCatalog place) - only one its character offers
    bool        setFigure(Client& c, uint8_t pick);
    int         figurePlace(const Client& c) const; // place of its figure among those offered, from 1 (0 = none)
    void sendFelling(double now);
    void loadFelled(double now);
    bool saveFelled(double now);
    bool saveClock();
    void tick(double now);
    void sendSnapshots(double now);
    void sendPlayerList();
    void sendInventory(Client& client);
    void dropClient(Client& client, const std::string& reason, bool notify);
    bool savePlayer(const Client& client, double now);
    int  saveAll(double now); // returns the number of saved players
    void executeConsoleCommands();

    // --- A match (ServerMatch.cpp) ---
    void        loadMatch();
    void        saveMatch();
    void        resetMatch(double now);        // new match: everything as at the start
    void        updateMatch(double now);       // one tick: voting, phases, enemies
    void        updateMonsters(double now);
    void        spawnMonster(const Wave& wave, double now);
    void        placeGuards();                   // place the guards of the map (all except the defeated ones)
    void        restGuard(Monster& m);           // guard rests at its spot (nothing to simulate)
    void        defeatMonster(Monster& m, double now); // defeated: still lies there for kCorpseSeconds; remember guards
    int         waveMonsters() const;            // living enemies without the guards (what counts towards the wave)
    int         guardCount() const;              // living guards
    // --- Characters and cameras (rules/PlayStyle.h): the default of the match and every rune of these kinds ---
    PlayStyles  styles_;
    // What the templates of the project say besides enemies and structures (logic/Project.h): its items – the
    // catalog this server computes with (rules/Equipment.h useItems: set while loading and at the start of run, for
    // the thread the server runs on) –, its recipes and its kinds of gathering spots (index = number of the template)
    std::shared_ptr<const ItemCatalog> items_;
    std::shared_ptr<const RaceCatalog> races_; // its races (rules/Race.h useRaces; none: nullptr), like items_
    std::shared_ptr<const FigureCatalog> figures_; // its figures to choose (rules/SideScroller.h useFigures), like items_
    std::shared_ptr<const FactionCatalog> factions_; // its factions (rules/Faction.h useFactions), like items_
    std::vector<Recipe>     recipes_;
    std::vector<GatherDef>  gatherDefs_;
    // --- Structures (ServerStructures.cpp; rules/Structure.h): what the rules, the map and the players place ---
    struct Structure : StructureView { // (owner is filled in for the clients: structureViews)
        std::string name;            // how the rules know it (empty: a player built it)
        std::string ownerKey;        // player key of who it belongs to (its template limits it per player), empty = nobody
        bool        built = false;   // a player placed it: it stays over a new match
        uint32_t    entity = 0;      // its object in the scene if the map placed it
    };
    Structure*  structureById(uint16_t id);
    Structure*  structureNamed(std::string_view name);
    Structure*  structureByText(double text);    // named by a text pin of a node
    const StructureDef& defOf(const Structure& s) const {
        return structureDefs_[std::min((size_t)s.kind, structureDefs_.size() - 1)];
    }
    // Puts a structure of this template there under this name – or moves the one that has the name. Returns nullptr
    // and the reason (English) if it cannot stand there. One of a template in the grid snaps into it
    Structure*  placeStructure(int kind, float x, float z, std::string_view name, std::string& problem, float yaw = 0);
    // A player places one (build mode, node "Player places a structure"): only a template players place, near them,
    // paid from their bag; more than they may have replaces their oldest. Event "Player places a structure"
    Structure*  buildStructure(Client& client, const StructureView& spot, std::string& problem);
    Structure&  addStructure(const StructureView& spot, std::string_view name); // (unchecked; full health)
    void        handlePlaceStructure(Client& client, int kind, int posX, int posZ, int direction);
    void        handleRemoveStructure(Client& client, int id); // tear down: a share of the cost back (StructureDef::refund)
    void        handleLieDown(Client& client, int id);          // lie down in one (getting up: movement, simulatePlayer)
    void        wakeUp(Client& client);          // lies in one: get up (hit, it moved or is gone)
    const Structure* spawnStructure(const Client& client) const; // the one this player starts at (StructureDef::spawn)
    PlayerState ownSpawn(const Client& client);  // next to it, without one as startSpawn
    int         ownedStructures(const Client& client, int kind) const; // how many of this template belong to the player (-1: of any)
    int         lookTemplate(std::string_view lookKey) const; // the first structure template with this look, -1 = none
    void        removeStructure(uint16_t id);
    void        setStructureHealth(Structure& s, int health);
    // Events "is hit", "is destroyed" (enemy: the id of the enemy that struck, 0 = a computer player); true: destroyed
    bool        hitStructure(Structure& s, int damage, uint16_t enemy);
    void        sweepStructures();               // after the rules: what has no health left is gone
    void        placeMapStructures();            // those the map places (new match)
    void        structuresChanged();             // send, save, paths anew
    void        sendStructures();
    std::vector<StructureView> structureViews() const; // as the clients get them, in the order they were placed
    std::vector<Structure>     structures_;
    std::vector<StructureDef>  structureDefs_;   // per template (index as monsterDefs_)
    std::vector<TurnedBox>     furniture_;       // collision of those that stand free (only for players)
    uint16_t                   nextStructureId_ = 1;
    uint32_t                   structuresRevision_ = 1;
    bool                       structuresDirty_ = true;
    // Where players start who have no other place (no spawn point on the map, no structure of their own they start
    // at): "Set start place"
    Vec3                       start_;
    // Paths of the enemies to a structure under attack (around the others in the grid): one field per structure some
    // enemy has the order to attack, built when the first one needs it
    struct Flow {
        uint16_t  structure = 0;
        FlowField field;
    };
    std::vector<Flow>          flows_;
    const FlowField&           flowTo(const Structure& s);
    // What is wrong with the project (missing, cannot be loaded, runes with errors that do not run): English texts
    // without values. Nothing replaces a broken project – every player who joins is told instead (chat)
    std::vector<std::string> projectProblems_;
    // What the materials of the model files of the content are called, and how many files name each (buildContent;
    // those the project has as a material travel with their images: API "materials")
    std::vector<std::pair<std::string, int>> modelMaterials_;
    // The settings of the project (Project::settings, same index) with the number this world has for each: what was
    // chosen when it was created or set since (world.txt), otherwise the standard of the project. The rules read
    // them (node "Setting of the world"); resolveSettings fills it when the project loads
    std::vector<double> settingValues_;
    // Another scene of the project the rules read (nodes "Object of a scene", "Ground of another scene"), kept once it
    // was read; nullptr: there is none (logged once)
    const Scene* planScene(const std::string& name);
    std::unordered_map<std::string, std::unique_ptr<const Scene>> planScenes_;
    void                resolveSettings();
    bool                setSetting(std::string_view name, double value); // false: the project has none of that name
    // Side view of the match (jump and run of the default character, rules/SideScroller.h, otherwise nullptr): spawn
    // points, patrolling enemies. Every player moves by their own character (sideOf)
    const SideRules* sideRules() const { return styles_.character(0).sideRules(); }
    const SideRules* sideOf(const Client& c) const { return styles_.character(c.character).sideRules(); }
    void        applyStyle(Client& c);           // character and camera into the state; a fixed figure too
    bool        hasChosen(const Client& c) const; // nothing left to choose (node "Player has chosen a figure")
    // The logic: give a player another character or camera (by the name of the rune; false = no such one)
    bool        setCharacter(Client& c, std::string_view name);
    bool        setCamera(Client& c, std::string_view name);
    void        sendSignal(Client& c, std::string_view name, float number); // to the camera graph of this client
    void        updateSideGame(double now);      // fall, goal, touching enemies
    void        updatePickups(double now);       // pickups of the map: who touches one, when they come back
    void        updatePowers(double now);        // powers with a time limit expire
    void        givePower(Client& c, int power, double seconds, double now); // power 1..kPowerCount; 0 s = until taken
    void        takePower(Client& c, int power); // 0 = all
    void        updateVolumes();                 // volumes of the map: who walked in or out (events of the logic)
    bool        inVolume(const Client& c, const SceneVolume& v) const;
    void        updateSideMonster(Monster& m, double now); // patrol, and the blow of one that strikes
    bool        sideStrikeStart(Monster& m) const;           // a player ahead within reach: wind up now
    void        sideStrikeLand(Monster& m, double now);      // end of the wind-up: hit who is still ahead
    void        sideHitPlayer(Client& c, size_t id, const Monster& m, double now); // damage and knockback
    bool        sideBlowBlocked(const Monster& m, const Client& c, float tall) const; // a wall between them
    // Top edge of the blocks at x in the play plane z (default: that of the match) – for start, enemies, goal
    float       sideStandHeight(float x, float maxY, const SideRules* side = nullptr) const;
    void        handleHitMonster(Client& client, int id, double now);
    void        handleSideSwing(Client& client, double now); // side view: a blow ahead
    // The ground of pixels (ServerMatch.cpp): dig a circle away (m; the chunks go to all at the end of the tick and
    // are saved); returns how many pixels went
    PixelGround::Loosened loosenGround(float depth, float area); // uses up groundAnchors_
    PixelGround::Moved    moveGroundPiece(double piece, double dx, double dy);
    bool        endGroundPiece(double piece, bool keep);
    int         carveGround(float x, float y, float radius); // a round hole; pixels that went
    int         digGround(float x0, float y0, float x1, float y1, float radius); // along a line (PixelGround::dig)
    void        writeReport(const std::filesystem::path& folder, double now); // console: report FOLDER
    void        sendGround();                                     // changed chunks, every 2 s all revisions
    void        sendGroundRevisions(const Client* to);
    void        sendGroundChunks(std::span<const int> chunks, const Client* to); // to: one client, else all
    void        handleDebugMatch(Client& client, int what, double now);
    void        sendMatch();
    void        sendMonsters();
    // Start and revival without a structure of one's own to start at: at a spawn point of the map, otherwise around
    // the start place; who: the player's own character decides (jump and run: in its plane on the blocks), without
    // one the default of the match
    PlayerState startSpawn(const Client* who = nullptr);
    // Health, stamina and blows of a player: what its character says (rules/Combat.h)
    const VitalRules& vitalsOf(const Client& c) const { return styles_.character(c.character).vitals; }
    size_t      farSpawn(const std::vector<MapPlaces::Spawn>& spawns, const Client* who);
    bool        mayHurt(const Client& a, const Client& b) const;
    int         teamOf(const Client& c) const;
    void        handleGather(Client& client, int node, bool mine, double now); // hand or pickaxe
    void        handleCraft(Client& client, int recipe);
    void        sendResources(double now);

    Client*     findClient(const NetAddress& address);
    int         activeCount() const;
    std::string uniqueName(std::string wanted) const;
    uint8_t     freeColor() const;
    WelcomeMsg  welcomeFor(const Client& client, uint8_t id) const;

    void send(const NetAddress& to, const NetAddress& local, const ServerMessage& message) const;
    void send(const Client& client, const ServerMessage& message) const;
    void sendToAll(const ServerMessage& message) const;
    void sendLogs(bool all, double now); // poses of the trunks: moving ones or all lying ones (LogsMsg)

    ServerConfig        config_;
    WorldStore&         store_;
    // Map of the world: the scene the project of the world names (Project::map, a match only); empty = the
    // landscape of the project from the seed. Comes before world_, which is built from it
    std::optional<Scene> scene_;
    World               world_;
    UdpSocket           socket_;
    std::vector<Client> clients_; // index = player ID
    uint32_t            tick_ = 0;
    uint32_t            botWayTick_ = ~0u; // the tick a computer player last planned its way (one per tick)
    bool                playerListDirty_ = false;
    Felling              felling_;
    bool                fellingDirty_ = true;
    Random              rng_;
    bool                npcsPaused_ = false; // debug switch: computer players on foot stand still (F9, --stop-npcs)
    WorldClock          clock_;             // time of day and moon phase (saved in sky.txt)
    std::vector<LogCollider> logs_;          // lying trunks, once per tick from felling_ (plus the rocks)
    std::vector<LogCollider> rocks_;         // rocks and ore veins (capsules), once per tick
    LogPhysics          logPhysics_;         // physics of felled trunks (Jolt)
    std::vector<uint16_t> knocked_;          // only cleared: knocked-over trees go out as a fall in the FellingMsg
    std::vector<uint16_t> logScratch_;
    std::vector<Vec3>   otherPlayers_;       // buffer for obstaclesFor
    std::vector<VehicleBody> otherVehicles_; // buffer for obstaclesFor: the other vehicles (movement Drive)
    std::vector<VehicleHit>  vehicleHits_;   // shoves of one simulation step (applyVehicleHits)
    uint64_t                 vehicleBumps_ = 0; // shoves so far (log at the end)
    // A match
    MatchState         match_;
    bool                 matchDirty_ = true;
    bool                 restartRequested_ = false; // node "Start a new match": resetMatch after the rules ran
    std::vector<Monster> monsters_;
    uint16_t             nextMonsterId_ = 1;
    std::vector<Wave>    waves_;
    std::optional<Vec3>  placedSpawn_;       // the spawn point of the node "Place enemy spawn point"
    int                  wavesStarted_ = 0;  // of this match: without a placed one the map's spawn points in turn
    WaveValues           wave_{};             // of the last started wave (what the API spawns)
    bool                 monstersShown_ = false; // last sent MonstersMsg was not empty
    bool                 structuresEver_ = false; // a structure existed since the start: their list is sent
    bool                 monstersQuiet_ = false; // all enemies are resting guards: MonstersMsg only twice per s
    std::vector<PlacedEnemy> mapGuards_;         // enemies the map places (at most kMaxGuards)
    std::set<uint32_t>   guardsDefeated_;        // of them defeated (object numbers), saved in match.txt
    std::vector<BoxCollider> blockBoxes_;        // blocks of the map (fixed; are part of boxes_)
    PixelGround              ground_;            // the ground of pixels of a map in 2D, with what was carved away
    GroundPhysics            groundPhysics_;     // Jolt scratch space for bodies stepped by the rules
    std::vector<int>         groundChanged_;     // its chunks that changed in this tick (they go to all at once)
    std::vector<GroundStamp> sentPrints_;
    GroundPieceSender        pieceSender_;       // its loose pieces, to the players
    uint32_t                 groundCheckAt_ = 0; // tick: the revisions go to all once more after a change (0: not)
    uint16_t                 groundState_ = 0;    // counts how often it began anew with another height (GroundMsg::state)
    uint16_t                 sentGroundState_ = 0;
    bool                     groundSave_ = false; // something was dug since the last save (ground.txt)
    std::vector<PixelGround::Anchor> groundAnchors_; // what holds the ground at the next match.loosen_ground
    std::vector<PixelGround::OutlinePoint> groundOutline_; // what the rules draw at the moment (match.outline_point)
    std::vector<ShapeCollider> shapes_;          // shapes of the map with collision (fixed; only for players)
    std::vector<ScenePickup> pickups_;           // pickups of the map
    std::vector<SceneVolume> volumes_;           // volumes of the map (invisible boxes the logic asks about)
    std::vector<double>  pickupBackAt_;          // per number: 0 = lies there, otherwise the time it comes back
    std::vector<ResourceNode> resources_;        // gathering spots (from the world)
    ResourceField        resourceField_;
    bool                 resourcesDirty_ = true;
    std::vector<BoxCollider> boxes_;             // boxes of the structures in the grid, the blocks of the map, live blocks

    double simulationSeconds() const;
    double                   pausedSeconds_ = 0; // owned by the server thread
    std::atomic<bool>        paused_{false};
    std::atomic<bool>        stop_{false};
    std::mutex               consoleMutex_;
    std::vector<std::string> consoleLines_;
    std::vector<TemplateChange> queuedTemplates_;
};
