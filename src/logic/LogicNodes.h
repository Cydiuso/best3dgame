#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Visual logic: catalog of the nodes from which game rules are put together in the editor.
//
// Guidelines (so the logic costs nothing in the game):
// - A graph is compiled into flat bytecode when loading (LogicProgram.h) – at runtime there are no nodes, no names and
// no memory allocations anymore.
// - The rules of a match only run when something happens (event nodes), never per frame, and only where the rules are
// decided (on the server; the single-player game has its server inside the game).
// - One exception runs per frame, on the client: the graph of a camera rune (NodeDomain::Camera, game/CameraGraph.h) –
// one small program for the own camera, a few dozen instructions (microseconds). It only reads what the client knows
// anyway and only sets the camera; it decides nothing about the game.
// - Nodes are large, finished building blocks ("start wave", "heal all players"). What runs per tick over many things
// (enemy AI, pathfinding, movement, combat) stays C++ and is only triggered and configured by the graph.
//
// New nodes: an entry in LogicNodes.cpp; if it needs the game world, add a LogicFn or LogicEvent and its implementation
// in server/ServerLogic.cpp.
// Type of a pin. Only equal types can be connected.
enum class PinType : uint8_t {
    Exec,     // control flow: in which order actions run
    Number,   // number
    Bool,     // truth (true/false)
    Text,     // text (only fixed in the node, e.g. the name of a timer or a message)
    Player,   // a player
    Enemy,    // an enemy
    Template, // template (asset with properties, Project.h)
    Phase,    // phase of the match
    Item,     // item
    Place,    // place on the map (x, z in m)
    Vector,   // point or direction in space (x, y, z in m; y = up)
};
const char* pinTypeName(PinType type);
// Registers per value (place: x and z)
constexpr int pinSlots(PinType type) {
    return type == PinType::Exec ? 0 : type == PinType::Place ? 2 : type == PinType::Vector ? 3 : 1;
}
// The value is stored as text in the node (name), the number for it only results when compiling
constexpr bool pinIsNamed(PinType type) {
    return type == PinType::Text || type == PinType::Template || type == PinType::Phase || type == PinType::Item;
}
// These types cannot be entered as fixed values: the pin must be connected
constexpr bool pinNeedsLink(PinType type) {
    return type == PinType::Player || type == PinType::Enemy || type == PinType::Place || type == PinType::Vector;
}
// Where a node works: in the rules of a match (server), in the graph of a camera rune (client, per frame) or in both
// (math, flow, variables). The compiler refuses nodes of the other side
enum class NodeDomain : uint8_t { Match, Camera, Both };

enum class NodeKind : uint8_t {
    Event,          // start of a rule: "when this happens" (inputs are filters, outputs the details)
    CustomEvent,    // custom event (name in the node), triggered by the node "Eigenes Ereignis auslösen"
    Action,         // does something, then continues at the exec output
    Pure,           // only computes (no flow): evaluated when an action needs the value
    Branch,         // branch: true / false
    Sequence,       // sequence: then 1, then 2, then 3 one after the other
    ForEachPlayer,  // loop over all players
    Repeat,         // loop N times
    Trigger,        // trigger a custom event
    GetVariable,    // read a variable (LogicNode::param = name)
    SetVariable,    // set a variable
    ChangeVariable, // change a number variable by an amount
};

// Steps of the bytecode. From Add on: pure computation steps (evalLogicOp) that the compiler also computes when all
// inputs are fixed (constant folding).
enum class LogicOp : uint8_t {
    Return,
    Jump,           // target
    JumpIfNot,      // register, target
    JumpIfNegative, // register, target
    Call,           // target (until Return)
    Native,         // function of the game world (LogicFn)
    Move,
    Add, Sub, Mul, Div, Pow, Min, Max, Round, Floor, Ceil, Clamp,
    Greater, Less, GreaterEqual, LessEqual, Equal, NotEqual, And, Or, Not, Select,
    Distance, // places: ax, az, bx, bz
    Offset,   // place, direction (degrees, 0 = north), distance -> place
    MakePlace, PlaceX, PlaceZ,
    // Numbers (angles in degrees)
    Sin, Cos, Abs, Mod, Lerp,
    Noise,    // x, seed -> smooth random curve -1..1 (the same x gives the same value)
    Approach, // current, target, rate (1/s), seconds -> nearer to the target, independent of the frame rate
    // Vectors (three values each)
    MakeVector, VectorX, VectorY, VectorZ, VectorAdd, VectorSub, VectorScale, VectorLength, VectorLerp,
    VectorOffset, // point, yaw, pitch, forward, right, up -> point moved along the axes of this view direction
    Direction,    // yaw, pitch -> unit vector
    Angles,       // from, to -> yaw, pitch, distance (the direction in which "to" lies)
};
constexpr int kLogicOpInputs = 8, kLogicOpOutputs = 4; // most values a computation step reads and writes
// Computes a pure step (LogicOp from Add on): in = inputs (kLogicOpInputs), out = result (kLogicOpOutputs)
void evalLogicOp(LogicOp op, const double* in, double* out);
int  logicOpOutputs(LogicOp op); // values it writes (place: 2, vector: 3)

// Events of the game world. Order of the details = outputs of the event node
enum class LogicEvent : uint8_t {
    MatchStart,     // new match (new world or restarted)
    PhaseBegin,     // phase
    PhaseTimeUp,    // phase
    AllReady,       // all players voted "ready"
    PlayerJoined,   // player
    PlayerDefeated, // player
    EnemyDefeated,  // enemy, player (who defeated it), template
    WaveDefeated,   // no enemy is alive anymore and none is still coming
    NexusHit,       // health afterwards
    NexusDestroyed,
    Timer,          // name
    PlayerFell,     // player (side view: fell below the abyss)
    GoalReached,    // player (side view: arrived at the nexus)
    PickedUp,       // player, type (touched a pickup of the map)
    VolumeEntered,  // player, volume (name of a volume of the map, scene/Scene.h SceneVolume)
    VolumeLeft,     // player, volume
    // Graph of a camera rune (client):
    CameraFrame,    // seconds since the last frame, time (s)
    CameraSignal,   // name, number (sent by the rules of the match: node "Signal to the camera")
    Count,
};

// Functions of the game world (server/ServerLogic.cpp). Inputs and results as the pins of the node
enum class LogicFn : uint16_t {
    NextPlayer, // (previous or -1) -> next player or -1
    StartTimer, StopTimer,
    SetPhase, CurrentPhase, PhaseSecondsLeft,
    Announce, LogLine,
    SettingRounds, SettingDifficulty, SettingPrepareSeconds,
    PlayerCount, HealAllPlayers, AllPlayersToBeds, HealPlayer, GiveItem, GiveItemToAll, PlayerHealth, PlayerPlace,
    StartWave, PlaceVillage, SpawnEnemy, RemoveAllEnemies, EnemyCount, EnemyPlace, GuardCount, ResetGuards,
    SendPlayerToStart, GivePower, TakePowers, HurtPlayer,
    TemplateProperty,
    NexusHealth, SetNexusHealth, SetNexusMovable, NexusPlace,
    Random,
    PlayerInVolume, DefeatPlayer,
    SetCharacter, SetCamera,
    SendCameraSignal, // player, name, number -> event CameraSignal in the camera graph of that player
    // Graph of a camera rune (game/CameraGraph.cpp):
    CameraOfView,     // -> position, yaw, pitch, view angle: the camera the form of the rune gives
    FigurePosition,   // -> feet, eyes
    FigureView,       // -> yaw, pitch (where the player looks)
    FigureMotion,     // -> velocity, speed, on the ground
    FigureHealth,     // -> health, share 0..1
    SetCameraPose,    // position, yaw, pitch, roll, view angle
    Count,
};

struct PinDef {
    const char* key;            // in the file (unique within the node)
    const char* name;           // displayed
    PinType     type;
    double      value = 0;      // default (number, truth)
    const char* text = "";      // default (text, template, phase, item)
};

struct NodeDef {
    const char*         key;      // in the file, e.g. "enemy.start_wave"
    const char*         name;     // displayed
    const char*         category; // tab in the node list
    NodeKind            kind;
    uint16_t            code;     // LogicOp (Pure/Action with a computation step), LogicFn or LogicEvent
    bool                native;   // code is a LogicFn
    std::vector<PinDef> in, out;  // without exec pins (they follow from kind)
    const char*         help;
    NodeDomain          domain = NodeDomain::Match;
};
// The node can be used in a graph of this side (Match or Camera)
constexpr bool nodeFits(const NodeDef& def, NodeDomain side) {
    return def.domain == NodeDomain::Both || def.domain == side;
}

std::span<const NodeDef> nodeCatalog();
const NodeDef*           findNodeDef(std::string_view key);

// Exec pins by the kind of the node
constexpr bool nodeHasExecIn(NodeKind kind) {
    return kind != NodeKind::Event && kind != NodeKind::CustomEvent && kind != NodeKind::Pure &&
           kind != NodeKind::GetVariable;
}
std::span<const char* const> nodeExecOutputs(NodeKind kind);    // displayed names
std::span<const char* const> nodeExecOutputKeys(NodeKind kind); // the same in the file
// Inputs of this node cannot be connected (filter of an event, name of a custom event)
constexpr bool nodeInputsFixed(NodeKind kind) {
    return kind == NodeKind::Event || kind == NodeKind::CustomEvent || kind == NodeKind::Trigger;
}
