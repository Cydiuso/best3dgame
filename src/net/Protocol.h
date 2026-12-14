#pragma once

#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "rules/Combat.h"
#include "rules/Match.h"
#include "rules/Resources.h"
#include "world/DayCycle.h"
#include "rules/Equipment.h"
#include "rules/Faction.h"
#include "world/Forest.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"

// Network protocol between best3dgame (client) and best3dgame_server over UDP.
//
// Flow:    Client --Connect--> Server --Welcome--> Client
//          Client --Input (commands, ~60/s)--> Server --Snapshot (~30/s)--> all clients
//          (a world without a landscape: Input when keys or actions change, else 4/s; Snapshot 4/s)
//          Server --PlayerList (1/s and on changes, with worn equipment)--> all clients
//          Server --Inventory (1/s and after every change)--> only the owner
//          Server --Forest (1/s and after every change: felled and damaged trees)--> all clients
//
// The server is authoritative: it simulates every command with simulatePlayer(). The client predicts its own movement
// with the same code and reconciles it with every snapshot.
// Unreliable messages are simply repeated regularly (Input contains all commands not yet acknowledged, PlayerList comes
// every second), so no separate reliability layer is needed.
// Actions likewise: the client appends all unacknowledged actions (move item, axe blow, attack) to every Input, the
// server acknowledges them in the Inventory message (ackAction) and sends the complete inventory content with it.
// Content (net/Content.h: templates of the project, map from the editor): the welcome states size and checksum of the
// block. If it is not empty, the client downloads it before entering the world: it requests chunks (ContentRequest,
// several at once, missing ones again after a short time), the server answers each chunk with a ContentMsg – only to
// known clients and never more than requested. The NetClient passes the welcome on only once everything is here.
// Combat: only the server decides health, death and revival. The snapshot carries per player the health, a counter of
// revivals (if the figure then jumps to the camp, it is not interpolated) and who hit last – so every client recognizes
// deaths and winners from the state, without reliable events.

constexpr uint32_t kProtocolMagic = 0x47443342; // "B3DG"
constexpr uint16_t kProtocolVersion = 72; // 72: graphs in the content may have the nodes of the figure choice (screen.figures, screen.figure, screen.choose_figure, screen.show_figure, screen.draw_figure) and "Set the figure of a player" / "Figure of the player" (player.set_figure, player.figure), its pictures come with the content; 71: the figures to choose are templates of the project (base type "figure"): the player state carries the place of the one chosen (PlayerState::pick) beside its look, the action ChooseFigure names that place; 70: the map in the content may have up to three lines "backdrop" (layers, far to near) and the images of a built-in example come with it; 69: graphs in the content may have the nodes "End the phase now" (match.end_phase) and "Start a new match" (match.restart); 68: the map in the content may name pictures (lines "picture", "backdrop") and its images come with it, a character may name a picture; 67: graphs in the content may have the nodes "Lines of the game" (screen.lines) and "Player in the list" (screen.player); 66: graphs in the content may have the node "Frame of an animation" (math.animation) and the node "Draw image" has turn, mirror, columns, rows and frame; 65: a screen rune in the content has no line "builtin" (it shows the parts of the built-in HUD itself: node "Show a part of the built-in HUD" with the parts 1..11, node "Own defeat"), the welcome says whether the players have factions (bit 6 of the mode: the project says it; free play is the project "Freies Spiel" and sends content and the messages of a match like any other), graphs in the content have the node "Run an exit" and flow outputs "exit:NAME" at "Run a rune" (an older client would not read them); 64: the menu of a match is the project's (screen runes in the content have the event "Draw the menu", the nodes of the category Menu and buttons that say "Clicked"; a button without a name is none of the rules; the screen of the content carries translations "say" and is the graph of all runes it uses); 63: the values for a screen rune carry lists as blocks (ScreenMsg::lists: a board of up to 256 fields in one message), image files of a screen rune in the content; 62: the welcome says that the world has no landscape (WorldSettings::empty: a game on the screen), the action ScreenButton is named Button; 61: buttons of a screen rune (action ScreenButton: button and number), the action UseObject carries its object (was lost), lists among the variables shown for a HUD (values NAME[INDEX]); 60: the welcome names the radius of the player area in m (the project says it) instead of a level; 59: the steering of a vehicle moves to the keys over time (PlayerState::steer, rules steer_in/steer_out); 58: the welcome has no rounds, difficulty and preparation time any more (they are settings of a project, only the server knows them); 57: items, recipes and gathering spots are templates of the project (item numbers = places among its item templates, the pouch has six places, templates of the base types item, recipe, gather; the content has no line "features" any more); 56: beds and building pieces left the engine – they are structures of templates of the project (StructuresMsg in parts with owner and grid spot; no BuildingsMsg, no beds in MatchMsg; actions PlaceStructure/RemoveStructure instead of PlaceBed/Build/RemovePiece, LieDown names the structure; templates with look, grid, box, cost ...); 55: the nexus left the engine (MatchState without it, no action MoveNexus; new StructuresMsg: the structures of the project, rules/Structure.h); 54: rounds and the "ready" vote left the engine (MatchState without round, rounds, ready, voters; no action Vote; no event "All players are ready" – they are runes of a project now); 53: building blocks of the built-in game per project (content: line "features" – nexus, beds, vote, gathering, building, crafting, rounds; a match without one has none of it); 52: karts (figures kFigureKart + driver, own body and handling: vehicleRules), figure choice of vehicles; 51: vehicles collide with the outline of their body (rule body_length) instead of a circle; 50: powers of vehicles (boost, spin, hold) and roads with smooth heights change the movement; 49: loose objects with physics (PropsMsg); 48: runes for characters (PlayerCommand::actions, PlayerState::memory, ::actionsHeld), live objects (ObjectsMsg, action UseObject), projectiles (ProjectilesMsg), values for a screen rune (ScreenMsg), sounds as signals; 47: signals of the rules to the camera graph of a client (SignalMsg), camera graphs in the content; 46: characters and cameras from runes (content: play styles; PlayerState::character, ::camera); 45: shapes in the scene of the content (assets "shape.*", lines "shape" and "ghost": collision of the players); 44: volumes in the scene of the content (asset "volume", line "box"); 43: texts of the server for the players are English packed texts the client translates (core/Text.h: reject and disconnect reasons, system lines in the chat); 42: English file formats in the content (scene, templates, play rules), keys of race and faction; 41: figure choice in side view (action ChooseFigure, PlayerState::figure); 40: play style side view (PlayerState: airTicks, jumpBuffer, sideFlags, powers; content with play style; MatchState::pickupsTaken); 39: content with model files, look of the enemies in the templates (colors, size, model); 38: content from the server (welcome: size and checksum; ContentRequest, Content – map and templates of the project); 37: project of the world in the welcome (game mode as a graph, enemy templates); 36: rivers follow a coarse route around mountains (different terrain); 35: trees fell trees (Fall::hang: trunk hangs on a tree); 34: firewood billets with physics (poses in LogsMsg, 10 per tree: crown breaks apart), crooked trunks; 33: physics of felled trunks (LogsMsg, billets with origin in ForestMsg); 32: lying in bed (action LieDown = 21, PlayerState::lying); 31: firewood billets (ForestMsg::billets, action PickBillet); 30: an enemy's blow missed (MonsterView::missed); 29: chat (ChatSend, Chat); 28: material bag in the inventory (InventoryMsg); 27: building system (BuildingsMsg, actions Build/RemovePiece); 26: resources and crafting (ResourcesMsg, actions Gather/Mine/Craft, new tools); 25: beds, moving the nexus (actions with position, beds in MatchMsg); 24: defense (welcome: game mode; MatchMsg, MonstersMsg, actions Vote/HitMonster); 23: springs (spring pool, rock spring, mountain lake, waterfall); 22: rivers on slopes (fall line, pools and steps); 21: rivers flow into nearby lakes (different terrain); 20: flying (kButtonFly, kButtonDown in the command); 19: lakes, rivers, mountains in the valley (welcome); 18: day/night length in minutes (u16); 17: world settings (welcome: mountains, water, forest, ...; clock: weather type, day/night length); 16: new mountain shapes (heightmap: collision far out differs); 15: item torch (ID 28); before that 14: wind strength and cloud offset in the clock (snapshot), DebugWind
constexpr int      kMaxPacketSize = 1400;       // below the usual MTU
constexpr int      kMaxPlayers = 32;
constexpr int      kMaxNameBytes = 20;          // UTF-8
constexpr int      kMaxCommandsPerPacket = 32;
constexpr int      kSnapshotInterval = 2;       // server ticks between snapshots (60/2 = 30 Hz)
constexpr int      kMaxPlayerActions = 8;    // unacknowledged actions per client
constexpr int      kMaxForestTrees = 65535;     // tree numbers are uint16
constexpr int      kForestFelledPerMsg = 340;   // felled trees per ForestMsg (more: spread over several messages)
constexpr int      kForestDamagedPerMsg = 40, kForestFallsPerMsg = 40, kForestBilletsPerMsg = 40;
constexpr int      kLogsPerMsg = 36;            // trunks per LogsMsg (17 B per trunk)
constexpr int      kBilletsPerMsg = 40;         // billets per LogsMsg (18 B per billet)
constexpr int      kMonstersPerMsg = 64;        // enemies per MonstersMsg (there are no more anyway, kMaxMonsters)
constexpr int      kMonsterInterval = 3;        // server ticks between MonstersMsg (20 Hz)
constexpr int      kResourcesTakenPerMsg = 500, kResourcesDamagedPerMsg = 60; // per ResourcesMsg (more: split up)
constexpr int      kStructureBytesPerMsg = 1300; // structures per StructuresMsg by their size (more: split into parts)
constexpr int      kMaxChatBytes = 120;         // UTF-8 per chat line
constexpr int      kChatLinesPerMsg = 6;        // the newest lines per ChatMsg
constexpr int      kContentChunk = 1200;        // bytes per ContentMsg (content chunk)
constexpr int      kContentChunksPerRequest = 16; // a ContentRequestMsg requests at most this many chunks

enum class MessageType : uint8_t {
    // Client -> Server
    Connect = 1,
    Input = 2,
    ClientDisconnect = 3,
    ChatSend = 4,
    ContentRequest = 5,
    // Server -> Client
    Welcome = 10,
    Reject = 11,
    Snapshot = 12,
    PlayerList = 13,
    ServerDisconnect = 14,
    Inventory = 15,
    Forest = 16,
    Match = 17,
    Monsters = 18,
    Resources = 19,
    // 20: free (once the building pieces)
    Chat = 21,
    Logs = 22,
    Content = 23,
    Signal = 24,
    Objects = 25,
    Projectiles = 26,
    Screen = 27,
    Props = 28,
    Structures = 29,
};

// ---------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------
struct ConnectMsg {
    uint16_t    version = kProtocolVersion;
    uint32_t    nonce = 0; // random per connection attempt
    std::string name;
    std::string playerKey;          // 32 hex digits, recognizes the player again (save state on the server)
    bool        wantsSpawn = false; // developer option --pos/--view
    float       spawnX = 0, spawnZ = 0, spawnYaw = 0;
    Race        race = Race::Human;     // requested race in case the player is new in this world
    Faction     faction = kNoFactionWish; // the side wished for (--faction N; a project with factions: else the smallest)
};

// Player action that the server executes reliably and in order (the client repeats it until it is acknowledged,
// game/PlayerActions.h):
//   Move: drag an item from slot from to slot to (see moveItem)
//   Chop: axe blow against the tree index (index into World::trees)
//   Attack: blow against the player with ID target
//   DebugNpcs: debug switch, to = 1 stops all NPCs, 0 lets them continue (applies to all players)
//   DebugTime: set the time of day, index = share of the day-night cycle in 1/65535 (applies to all players)
//   DebugMoon: set the moon phase, to = phase in 1/255
//   DebugClockStop: to = 1 stops time, 0 lets it continue
//   DebugClouds: fix the cloud cover, to = 0..254 (0 clear .. 254 overcast), 255 = weather changes by itself
//   DebugCirrus: fix the amount of cirrus clouds, to as with DebugClouds
//   DebugWind: fix the wind strength, to = 0..254 (0 calm .. 254 storm), 255 = changes with the weather
//   HitMonster: blow against the enemy index (MonsterView::id)
//   DebugMatch: debug, to = 1 next phase immediately, 2 defeat all enemies, 3 restart the match, 4 give resources,
//                 5 wall in the first structure, 6 bring enemies closer, 7 halve own health, 8 ten enemies immediately (tests)
//   Gather: pick up the gathering spot index by hand (branch, stone); Mine: pickaxe blow against the spot index
//   PickBillet: pick up billet target of the chopped trunk index
//   Craft: craft recipe to (its place among the recipes of the project)
//   PlaceStructure: place a structure of the template to (one players place, rules/Structure.h) – in the grid at the
//                   cell or edge posX/posZ with the direction target, free at posX/posZ (dm) facing target (1/256 turn)
//   RemoveStructure: tear down the structure index
//   LieDown: lie down in the structure index (within reach; getting up via movement, see PlayerState::lying)
//   ChooseFigure: figure choice – play with the figure at place to among the figures of the project (PlayerState::pick)
//   UseObject: "use" (E) at the live object index of the map (scene/LiveObjects.h; the logic decides what happens)
//   Button: a click on a button of the screen rune - target = the number of its name (screenButtonNames), posX = the
//           number of the button; the rules get the event "Player pressed a button"
struct PlayerAction {
    enum class Kind : uint8_t {
        Move = 0, Chop = 1, Attack = 2, DebugNpcs = 3, DebugTime = 4, DebugMoon = 5, DebugClockStop = 6,
        DebugClouds = 7, DebugCirrus = 8, DebugWind = 9, /* 10: free (once a vote) */ HitMonster = 11, DebugMatch = 12,
        /* 13, 14: free (once: the bed, moving the nexus) */ Gather = 15, Mine = 16, Craft = 17, PlaceStructure = 18,
        RemoveStructure = 19,
        PickBillet = 20, LieDown = 21, ChooseFigure = 22, UseObject = 23,
        Button = 24
    };
    static constexpr uint8_t kLastKind = 24;
    uint32_t sequence = 0; // sequential per connection, from 1
    Kind     kind = Kind::Move;
    uint8_t  from = 0, to = 0;
    uint16_t index = 0; // which tree, enemy, spot, structure or object (per kind, see above)
    uint8_t  target = 0;
    int16_t  posX = 0, posZ = 0; // PlaceStructure: cell, or position in dm
};

struct InputMsg {
    uint32_t                     clientTimeMs = 0; // comes back in the snapshot -> ping
    std::vector<PlayerCommand>   commands;         // oldest first
    std::vector<PlayerAction> actions;          // unacknowledged actions, oldest first
};

struct ClientDisconnectMsg {};

// Chat: the client sends its line with a sequential number until the server acknowledges it (ChatMsg::ackSeq). "/ki
// TEXT" also goes to the host's AI (MCP server, tools/mcp) – everyone can still see it
struct ChatSendMsg {
    uint32_t    seq = 0;
    std::string text;
};

// Content download (net/Content.h): the client requests the chunks first .. first + count - 1
struct ContentRequestMsg {
    uint32_t first = 0;
    uint8_t  count = 1; // at most kContentChunksPerRequest
};

struct WelcomeMsg {
    uint8_t     playerId = 0;
    uint32_t    worldSeed = 0;
    WorldSettings world;            // with the seed: the client generates the same world from it
    uint32_t    serverTick = 0;
    uint8_t     maxPlayers = 0;
    std::string serverName;
    PlayerState spawn;
    bool        returning = false; // this player's save state was loaded
    Race        race = Race::Human; // race in this world (when returning the saved one, not the requested one)
    Faction     faction = Faction::First;
    std::string project;            // name of the world's project (logic/Project.h), for display only
    uint32_t    contentSize = 0;    // content (templates, map: net/Content.h) in bytes; 0 = nothing to download
    uint32_t    contentHash = 0;    // its checksum
};

struct RejectMsg {
    std::string reason;
};

struct SnapshotPlayer {
    uint8_t     id = 0;
    PlayerState state;
    uint8_t     chops = 0;    // counts the blows (animation for the others)
    uint16_t    health = 0;   // health points, 0 = dead
    uint8_t     lives = 0;    // counts the revivals (jump to the camp)
    uint8_t     attacker = kNoAttacker; // ID of the player who hit last
};

struct SnapshotMsg {
    uint32_t                    serverTick = 0;
    uint32_t                    ackSequence = 0;     // last processed command of this client
    uint32_t                    echoClientTimeMs = 0;
    WorldClock                  clock;   // time of day, moon phase, stopped (the server runs the clock)
    std::vector<SnapshotPlayer> players;
};

struct PlayerInfo {
    uint8_t      id = 0;
    uint8_t      color = 0; // index into kPlayerColors
    Race         race = Race::Human;
    Faction      faction = Faction::First;
    bool         npc = false; // computer-controlled enemy (see NpcAi.h)
    std::string  name;
    EquipmentIds equipment{}; // worn pieces, for the figure's look (and maximum health)
};

struct PlayerListMsg {
    std::vector<PlayerInfo> players;
    bool                    npcsPaused = false; // debug switch "stop NPCs" is on
};

struct ServerDisconnectMsg {
    std::string reason;
};

// Complete inventory of the receiving player
struct InventoryMsg {
    uint32_t  ackAction = 0; // last processed PlayerAction (rejected ones count too)
    uint32_t  revision = 0;  // counts every change on the server
    uint32_t  grants = 0;    // counts changes that did not come from the player (e.g. wood) – not predictable
    Inventory inventory;
};

// State of the forest (the same for everyone)
// State of the forest for trees first..end-1 (complete: what is not named as felled there is standing). If many trees
// are felled, the server spreads the forest over several messages with adjoining ranges.
struct ForestMsg {
    uint32_t                    revision = 0;
    uint16_t                    treeCount = 0;   // trees of the world (as a check)
    uint16_t                    first = 0, end = 0;
    std::vector<uint16_t>       felled;  // felled trees in the range, ascending
    std::vector<Forest::Damage> damaged; // damaged trees with number of blows
    std::vector<Forest::Fall>   falls;   // lying trees with fall direction and age (animation and collision)
    std::vector<Forest::BilletPile> billets; // chopped trunks with the billets that are still lying around
};

// Pose of lying trunks (physics, world/LogPhysics.h): moving ones 20/s, all lying ones 2/s. The client glides there
// (Forest::approachLogPoses). base = center of the cut face relative to the foot point of the tree in cm, turn =
// rotation (quaternion x, y, z, w times 32767)
struct LogState {
    uint16_t tree = 0;
    int16_t  base[3] = {};
    int16_t  turn[4] = {};
    bool     moving = false;
};
struct BilletState {
    uint16_t tree = 0;
    uint8_t  index = 0; // billet of the tree (0..kMaxBillets-1)
    int16_t  base[3] = {}; // center relative to the foot point of the tree in cm
    int16_t  turn[4] = {};
    bool     moving = false;
};
struct LogsMsg {
    std::vector<LogState>    logs;
    std::vector<BilletState> billets;
};

// A match: state of the match (2/s and on every change)
struct MatchMsg {
    MatchState state;
};

// All structures of the match (rules/Structure.h): on every change and every 2 s. What is missing is gone. If they do
// not fit into one packet, `parts` messages arrive with the same revision – the client takes over the state once all
// are here. One in the grid travels as its cell (the client knows the terrain), one that stands free as its position
struct StructuresMsg {
    uint32_t                   revision = 0;
    uint8_t                    part = 0, parts = 1;
    std::vector<StructureView> structures;
};
// Bytes a structure takes in a StructuresMsg
constexpr int structureWireSize(const StructureView& s) { return (s.grid ? 10 : 19) + (s.owner != 255 ? 1 : 0); }

// A match: all enemies (kMonsterInterval). Whoever is missing has been defeated or is gone
struct MonstersMsg {
    uint32_t                 serverTick = 0;
    std::vector<MonsterView> monsters;
};

// A match: state of the gathering spots first..end-1 (complete: what is not named as taken there is present). Like the
// forest – if many are taken, the server spreads the state over several messages
struct ResourcesMsg {
    uint32_t                             revision = 0;
    uint16_t                             nodeCount = 0; // as a check (the client generates the same spots)
    uint16_t                             first = 0, end = 0;
    std::vector<uint16_t>                taken;
    std::vector<ResourceField::Damage>   damaged;
};

// Chat: the newest lines (sequential id, the client shows each once) and the own line that arrived last. The server
// sends them with every new line and, while chatting is going on, repeatedly (packets get lost)
struct ChatLine {
    enum class Kind : uint8_t { Player = 0, Ai = 1, System = 2 };
    uint32_t    id = 0;
    Kind        kind = Kind::Player;
    std::string from; // player name ("KI" for the AI)
    std::string text;
};
struct ChatMsg {
    uint32_t              ackSeq = 0;
    bool                  aiThinking = false; // the AI is currently working on a "/ki" request
    std::vector<ChatLine> lines;
};

// Signals of the rules of the match to this client: to the graphs of its camera and screen runes (event "Signal
// arrives"), or a sound to play (name = the sound, number = loudness; at a place: from there). Without a reliability
// layer: the server sends each signal in several messages, the client takes every number once (numbers ascending per
// connection)
constexpr int kSignalsPerMsg = 8, kMaxSignalNameBytes = 32;
struct SignalMsg {
    enum class Kind : uint8_t { Runes = 0, Sound = 1, SoundAt = 2 };
    struct Signal {
        uint16_t    id = 0;
        std::string name;
        float       number = 0;
        Kind        kind = Kind::Runes;
        Vec3        at; // Kind::SoundAt
    };
    std::vector<Signal> signals;
};

// Live objects of the map (scene/LiveObjects.h): the state of all of them, in their order – 20/s while one moves,
// otherwise 1/s and on every change. The client glides there
constexpr int kMaxObjectsPerMsg = 64;
struct ObjectsMsg {
    struct Object {
        Vec3  offset;      // m from its place in the scene
        float turn = 0;    // degrees
        Vec3  velocity;    // m/s (the client moves on with it until the next message)
        bool  hidden = false;
    };
    std::vector<Object> objects;
};

// Projectiles of the logic ("Shoot projectile", "Enemy shoots"): all that fly right now, with every snapshot while
// there are any (and once more when the last one is gone). The client moves them on with their velocity
constexpr int kMaxProjectiles = 32;
struct ProjectilesMsg {
    struct Projectile {
        uint16_t id = 0;
        Vec3     position, velocity;
    };
    std::vector<Projectile> projectiles;
};

// Values for the screen rune of this client: its own values of the rules ("Set value of the player") and the variables
// of the rules shown "for a screen rune", by name. On every change (at most 10/s) and every 2 s
// A list of the rules (a board) travels as one block: its name once, then its entries - one byte each if they all are
// whole numbers 0..255 (the fields of a board), otherwise four. The server fills a message up to kMaxScreenBytes
constexpr int kMaxScreenValues = 32, kMaxScreenNameBytes = 24, kMaxScreenLists = 16, kMaxScreenListEntries = 256;
constexpr int kMaxScreenBytes = kMaxPacketSize - 32;
struct ScreenMsg {
    struct Value {
        std::string name;
        float       value = 0;
    };
    struct List {
        std::string        name;
        std::vector<float> entries; // entry 1 first
        bool compact() const; // all entries are whole numbers 0..255
        int  bytes() const;   // on the wire
    };
    std::vector<Value> values;
    std::vector<List>  lists;
    static int bytesOf(const Value& value) { return 1 + (int)std::min<size_t>(value.name.size(), kMaxScreenNameBytes) + 4; }
};

// Loose objects of the map (world/PropPhysics.h; index = their order in Scene::looseProps): those that move 20/s, all
// of them now and then. Rotation, velocity and spin are packed (2 bytes per number)
constexpr int kPropsPerMsg = 36;
struct PropsMsg {
    struct Prop {
        uint16_t index = 0;
        Vec3     position;        // foot point (m)
        Quat     rotation;
        Vec3     velocity, spin;  // m/s, rad/s (up to ±327)
    };
    std::vector<Prop> props;
};

// Chunk index of the content (kContentChunk bytes, the last one shorter)
struct ContentMsg {
    uint32_t             index = 0;
    std::vector<uint8_t> bytes;
};

using ClientMessage = std::variant<ConnectMsg, InputMsg, ClientDisconnectMsg, ChatSendMsg, ContentRequestMsg>;
using ServerMessage = std::variant<WelcomeMsg, RejectMsg, SnapshotMsg, PlayerListMsg, ServerDisconnectMsg, InventoryMsg,
                                   ForestMsg, MatchMsg, MonstersMsg, ResourcesMsg, ChatMsg, LogsMsg,
                                   ContentMsg, SignalMsg, ObjectsMsg, ProjectilesMsg, ScreenMsg, PropsMsg, StructuresMsg>;

std::vector<uint8_t> encode(const ClientMessage& message);
std::vector<uint8_t> encode(const ServerMessage& message);

// nullopt for foreign or broken packets
std::optional<ClientMessage> decodeClientMessage(std::span<const uint8_t> packet);
std::optional<ServerMessage> decodeServerMessage(std::span<const uint8_t> packet);

// Truncates to maxBytes without cutting a UTF-8 character; removes control characters
std::string sanitizeName(std::string_view name, size_t maxBytes = kMaxNameBytes);

// Jersey colors of the players (sRGB)
constexpr uint32_t kPlayerColors[] = {
    0xE04040, 0x3D7BE0, 0xF0C030, 0x40B860, 0xA050D0, 0xF08030,
    0x30C0C0, 0xE060A0, 0x90C030, 0x8060F0, 0xC08050, 0xF0F0F0,
};
constexpr int kPlayerColorCount = (int)std::size(kPlayerColors);
