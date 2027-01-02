#pragma once

#include <array>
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
#include "world/GroundStamp.h"
#include "rules/Equipment.h"
#include "rules/Faction.h"
#include "world/Felling.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"

// Network protocol between best3dgame (client) and best3dgame_server over UDP.
//
// Flow:    Client --Connect--> Server --Welcome--> Client
//          Client --Input (commands, ~60/s)--> Server --Snapshot (~30/s)--> all clients
//          (a world without a landscape: Input when keys or actions change, else 4/s; Snapshot 4/s)
//          Server --PlayerList (1/s and on changes, with worn equipment)--> all clients
//          Server --Inventory (1/s and after every change)--> only the owner
//          Server --Felling (1/s and after every change: felled and damaged trees)--> all clients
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
constexpr uint16_t kProtocolVersion = 123; // 123: up to 255 lists and 128 values for a screen, in up to 16 packets; 122: skins of a ground of pixels and the wall behind it; 121: a picture in the ground may reach over its edge; 120: loose pieces of the ground, up to 128 lists for a screen; 119: a ground of pixels says how high it is, its revisions take the bytes they need; 118: a project names the actions of its characters, a screen says that it fits itself to the window; 117: a character has up to 32 actions; 116: up to 80 pictures in the ground; the number of a button has 32 bits, so that it can say a place on the map; 115: who joins says which version of the project they have; 114: the content brings the scenes a screen shows; 113: templates that stand on maps and name scenes; 112: values of templates changed in the running match; 111: up to 96 values and 96 lists for a screen; 110: more pictures in the ground (40) and lists for a screen (64); 109: a character has up to 24 actions (32 bits); 108: a project says texts in its own words; 107: the welcome carries sunrise and sunset; 106: races and figures look as the templates of the project say; 105: the templates sent include those of packages
constexpr int      kMaxPacketSize = 1400;       // below the usual MTU
constexpr int      kMaxPlayers = 32;
constexpr int32_t  kMaxButtonNumber = 1'000'000'000; // numbers of buttons of a screen rune: -this .. this
constexpr int      kMaxFieldLetters = 32;      // short editable lines in the HUD, one Latin-1 code per letter
constexpr bool isFieldLetter(char32_t c) {
    return (c >= 32 && c <= 126) || (c >= 161 && c <= 255 && c != 173);
}
constexpr int      kMaxNameBytes = 20;          // UTF-8
constexpr int      kMaxCommandsPerPacket = 32;
constexpr int      kSnapshotInterval = 2;       // server ticks between snapshots (60/2 = 30 Hz)
constexpr int      kMaxPlayerActions = 8;    // unacknowledged actions per client
constexpr int      kMaxPlants = 65535;     // tree numbers are uint16
constexpr int      kFelledPerMsg = 340;   // felled trees per FellingMsg (more: spread over several messages)
constexpr int      kDamagedPerMsg = 40, kFallsPerMsg = 40, kPilesPerMsg = 40;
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
constexpr int      kGroundRevisionsPerMsg = 160; // first revision page also carries picture placements
constexpr int      kGroundChunkBytes = 1100;     // the chunks of a GroundMsg take at most this (one always fits)
constexpr int      kGroundPieceBytes = 1000;     // the parts of a GroundPiecesMsg take at most this; so many bytes has one
constexpr int      kGroundRequestParts = 100;    // parts a GroundRequestMsg asks for at most
constexpr int      kGroundRequestChunks = 32;    // chunks a GroundRequestMsg asks for at most

enum class MessageType : uint8_t {
    // Client -> Server
    Connect = 1,
    Input = 2,
    ClientDisconnect = 3,
    ChatSend = 4,
    ContentRequest = 5,
    GroundRequest = 6,
    TemplatesKnown = 7,
    // Server -> Client
    Welcome = 10,
    Reject = 11,
    Snapshot = 12,
    PlayerList = 13,
    ServerDisconnect = 14,
    Inventory = 15,
    Felling = 16,
    Match = 17,
    Monsters = 18,
    Resources = 19,
    Ground = 20, // (once the building pieces)
    Chat = 21,
    Logs = 22,
    Content = 23,
    Signal = 24,
    Objects = 25,
    Projectiles = 26,
    Screen = 27,
    Props = 28,
    Structures = 29,
    Templates = 30,
    GroundPieces = 31,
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
    float       spawnY = -1e9f;     // --pos X Z Y: the feet start no lower (a floor of a map)
    std::string race; // name of the race wished for in case the player is new in this world (its project may have others)
    Faction     faction = kNoFactionWish; // the side wished for (--faction N; a project with factions: else the smallest)
    std::string gameVersion;     // of a finished game (logic/FinishedGame.h): for people, and
    uint32_t    content = 0;     // which files it has; 0 = the engine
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
//   DebugRain, DebugMist: fix the rain (0 dry .. 254 downpour) or the mist (0 clear .. 254 thick), 255 = with the weather
//   HitMonster: blow against the enemy index (MonsterView::id)
//   DebugMatch: debug, to = 1 next phase immediately, 2 defeat all enemies, 3 restart the match, 4 give resources,
//                 7 halve own health (tests; 5, 6 and 8 once walled in and brought enemies: now the server API)
//   Gather: pick up the gathering spot index by hand (branch, stone); Mine: pickaxe blow against the spot index
//   PickBillet: pick up billet target of the chopped trunk index
//   Craft: craft recipe to (its place among the recipes of the project)
//   PlaceStructure: place a structure of the template to (one players place, rules/Structure.h) – in the grid at the
//                   cell or edge posX/posZ with the direction target, free at posX/posZ (dm) facing target (1/256 turn)
//   RemoveStructure: tear down the structure index
//   LieDown: lie down in the structure index (within reach; getting up via movement, see PlayerState::lying)
//   ChooseFigure: figure choice – play with the figure at place to among the figures of the project (PlayerState::pick)
//   UseObject: "use" (E) at the live object index of the map (scene/LiveObjects.h; the logic decides what happens)
//   Button: a click on a button of the screen rune - index = the number of its name (screenButtonNames), number
//           = the number of the button (within kMaxButtonNumber); the rules get the event "Player pressed a button"
//   Swing: side view - a blow ahead (SideRules::attackDamage); the server hits the enemies within reach
//   ChooseRace: to = the race (place among the templates "race" of the project); ChooseSide: to = the faction (a project
//           with sides) - a screen rune asks for them (nodes "Choose a race", "Choose a side")
struct PlayerAction {
    enum class Kind : uint8_t {
        Move = 0, Chop = 1, Attack = 2, DebugNpcs = 3, DebugTime = 4, DebugMoon = 5, DebugClockStop = 6,
        DebugClouds = 7, DebugCirrus = 8, DebugWind = 9, /* 10: free (once a vote) */ HitMonster = 11, DebugMatch = 12,
        /* 13, 14: free */ Gather = 15, Mine = 16, Craft = 17, PlaceStructure = 18,
        RemoveStructure = 19,
        PickBillet = 20, LieDown = 21, ChooseFigure = 22, UseObject = 23,
        Button = 24, Swing = 25, ChooseRace = 26, ChooseSide = 27, DebugRain = 28, DebugMist = 29, SubmitText = 30
    };
    static constexpr uint8_t kLastKind = 30;
    uint32_t sequence = 0; // sequential per connection, from 1
    Kind     kind = Kind::Move;
    uint8_t  from = 0, to = 0;
    uint16_t index = 0; // which tree, enemy, spot, structure or object (per kind, see above)
    uint8_t  target = 0;
    std::string letters{}; // SubmitText: same index and number as Button, printable Latin-1 only
    int32_t  number = 0;           // Button, SubmitText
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

// Which changes of templates this client has (TemplatesMsg::revision): the server repeats them until then
struct TemplatesKnownMsg {
    uint32_t revision = 0;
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
    Race        race = Race::First; // race in this world (when returning the saved one, not the requested one)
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
    uint8_t     back = 0;     // defeated: tenths of a second until it comes back (at most 255), 0 = alive
};

struct SnapshotMsg {
    uint32_t                    serverTick = 0;
    uint32_t                    ackSequence = 0;     // last processed command of this client
    uint32_t                    echoClientTimeMs = 0;
    // Time of day, moon phase, stopped (the server runs the clock). When the sun rises and sets by the clock says the
    // welcome alone (WorldSettings::sunrise): the client puts it back in
    WorldClock                  clock;
    std::vector<SnapshotPlayer> players;
};

struct PlayerInfo {
    uint8_t      id = 0;
    uint8_t      color = 0; // index into kPlayerColors
    Race         race = Race::First;
    Faction      faction = Faction::First;
    bool         npc = false; // computer-controlled enemy (see NpcAi.h)
    bool         chosen = false; // its figure is chosen (by the player, or set by the rules or the server API)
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
    uint32_t  grants = 0;    // counts changes that did not come from the player (what a felled plant gave) – not predictable
    Inventory inventory;
};

// State of the plants (the same for everyone), for those from first..end-1 (complete: what is not named as felled there is standing). If many trees
// are felled, the server spreads them over several messages with adjoining ranges.
struct FellingMsg {
    uint32_t                    revision = 0;
    uint16_t                    treeCount = 0;   // trees of the world (as a check)
    uint16_t                    first = 0, end = 0;
    std::vector<uint16_t>       felled;  // felled trees in the range, ascending
    std::vector<Felling::Damage> damaged; // damaged trees with number of blows
    std::vector<Felling::Fall>   falls;   // lying trees with fall direction and age (animation and collision)
    std::vector<Felling::BilletPile> billets; // chopped trunks with the billets that are still lying around
};

// Pose of lying trunks (physics, world/LogPhysics.h): moving ones 20/s, all lying ones 2/s. The client glides there
// (Felling::approachLogPoses). base = center of the cut face relative to the foot point of the tree in cm, turn =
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
// felled plants – if many are taken, the server spreads the state over several messages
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
        uint8_t model = 0; // LiveObject::model
    };
    std::vector<Object> objects;
};

// Projectiles of the logic ("Shoot projectile", "Enemy shoots"): all that fly right now, with every snapshot while
// there are any (and once more when the last one is gone). The client moves them on with their velocity
constexpr int kMaxProjectiles = 32;
// How a projectile of the logic looks ("Shoot projectile", its input "Look")
enum class ProjectileLook : uint8_t { Fire, Bullet, Count }; // a ball of fire that lights its surroundings; a bullet
// Projectiles of the logic in flight, and what happened since the last message: shots fired (the clients show the
// muzzle flash and draw a bullet from the muzzle of the shooter's gun, its real way starts at the eyes) and projectiles
// that ended (where: a bullet hits there). Every shot and end is in kNoteSends messages in a row - one lost packet does
// not lose it (the clients know them by their id)
constexpr uint8_t kNoShooter = 255; // a shot of an enemy (no player)
constexpr int     kMaxShotNotes = 8, kNoteSends = 3;
// End byte: 0/1 also work with older peers (any nonzero value was a hit). Only the two
// stationary kinds receive marks. A plain Hit includes actors and moving or destructible objects.
enum class ProjectileImpact : uint8_t { None, Hit, Static, Terrain };
struct ProjectilesMsg {
    struct Projectile {
        uint16_t       id = 0;
        Vec3           position, velocity;
        ProjectileLook look = ProjectileLook::Fire;
    };
    struct Shot {
        uint16_t       id = 0;
        uint8_t        shooter = kNoShooter; // the player who shot
        ProjectileLook look = ProjectileLook::Fire;
        Vec3           origin, velocity;      // where its real way starts (m), m/s
    };
    struct End {
        uint16_t id = 0;
        Vec3     position; // m
        ProjectileImpact impact = ProjectileImpact::None; // None: its range was over
    };
    std::vector<Shot>       shots; // at most kMaxShotNotes each
    std::vector<End>        ends;
    std::vector<Projectile> projectiles;
};

// Values for the screen rune of this client: its own values of the rules ("Set value of the player") and the variables
// of the rules shown "for a screen rune", by name. On every change (at most 10/s) what changed lately, every 2 s all
// A list of the rules (a board) travels as a block: its name once, then its entries - one byte each if they all are
// whole numbers 0..255 (the fields of a board), two for whole numbers up to +-32767, otherwise four. What does not fit
// into one packet (kMaxScreenBytes) goes in several: the parts of one update carry the same number, and the client
// shows an update only once it has all of its parts (so what belongs together never tears). A list too long for the
// rest of a packet is split: "first" says where its entries go. (Their number is one byte: 255 is the end.)
constexpr int kMaxScreenValues = 128, kMaxScreenNameBytes = 24, kMaxScreenLists = 255, kMaxScreenListEntries = 1024;
constexpr int kMaxScreenBytes = kMaxPacketSize - 32, kMaxScreenParts = 16;
struct ScreenMsg {
    struct Value {
        std::string name;
        float       value = 0;
    };
    struct List {
        std::string        name;
        std::vector<float> entries;   // entry 1 first (or the entry first + 1: a piece of a list)
        uint16_t           first = 0; // entries of the list before these
        uint16_t           size = 0;  // entries of the whole list (0 = these are all of them)
        int  entryBytes() const; // on the wire: 1, 2 or 4 (see above)
        int  bytes() const;      // on the wire
        static int headBytes(std::string_view name) { return 1 + (int)std::min<size_t>(name.size(), kMaxScreenNameBytes) + 7; }
    };
    uint16_t           update = 0;           // number of the update this belongs to
    uint8_t            part = 0, parts = 1;  // which of its packets this is
    bool               full = false;         // all values there are: what it does not name is gone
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

// A ground of pixels of a map in 2D (world/PixelGround.h): what was dug away, in chunks of 64 x 64 pixels. A chunk that
// changed goes to all at once; every 2 s the revisions of all chunks (in parts of kGroundRevisionsPerMsg), and a client
// asks for those whose revision differs from its own (GroundRequestMsg) - so a lost packet or a client that joins later
// gets the same ground. count: the chunks of the ground (a check: another map, the client ignores it)
// The rules may give the ground another height ("Restore pixel ground"): then all of it begins anew, with the chunks as the
// map has them and revision 0, and `state` counts one further - what belongs to an older state says nothing any more
// Its skins and the wall behind it travel the same way, as the chunks count .. 2 * count - 1, once the rules have given it any
struct GroundMsg {
    struct Chunk {
        uint16_t index = 0;
        uint32_t revision = 0;
        std::array<uint64_t, 64> rows{};   // carved pixels: bit c of row r (only the rows that are not 0 travel)
        std::array<uint64_t, 64> cracks{}; // cracked pixels (a material of 2 hits after the first) the same way
        std::vector<uint8_t>     skins;    // a chunk of skins (PixelGround::packSkins) has only these
    };
    uint16_t              count = 0;
    uint16_t              height = 0;    // pixels
    uint16_t              state = 0;
    uint32_t              pieces = 0;    // the state of its loose pieces this belongs to (GroundPiecesMsg::state)
    bool                  noPieces = true; // ... in which there is none, nor anything left of one
    bool                  skinned = false; // it has skins or a wall behind: then there are chunks count .. 2 * count - 1 too
    uint16_t              first = 0;     // the revisions are those of the chunks first, first + 1 ...
    std::vector<uint32_t> revisions;
    std::vector<Chunk>    chunks;
    std::vector<GroundStamp> prints; // full list on the first revision page, including empty
};
// Bytes a chunk takes in a GroundMsg (the server fills a message up to kGroundChunkBytes); count: GroundMsg::count, for those of skins
size_t groundChunkBytes(const GroundMsg::Chunk& chunk, int count = 1 << 30);

// Values of templates that are other ones than in the content the clients downloaded: changed while the match runs
// (Server::changeTemplates). Every client gets all changes since the start in their order, so one that joins later has
// them too; repeated until it says that it has them (TemplatesKnownMsg). None as long as nobody changes a template
constexpr int kMaxTemplatesBytes = 1300, kMaxPropertyBytes = 64;
struct TemplatesMsg {
    struct Value {
        uint16_t    index = 0; // of the template, as in the content
        std::string property;
        double      value = 0;
        std::string text;      // at most kMaxChangedText (logic/Project.h)
        int bytes() const { return 2 + 1 + (int)property.size() + 8 + 2 + (int)text.size(); }
    };
    uint32_t           revision = 0; // the client has everything up to this one with it
    std::vector<Value> values;       // together at most kMaxTemplatesBytes
};

// The loose pieces of that ground (world/GroundPieces.h, net/GroundSync.h). `state` counts how often one came or went. What
// they are made of are packed blocks in parts: the table of this state (which pieces there are, number 0) and the masks of
// their layers, each with a number of its own. All of them go to everyone when they are new; a player that misses a part asks
// for it. The places go out 30 times a second while something moves
struct GroundPiecesMsg {
    struct Place {
        uint32_t number = 0;
        int32_t  right = 0, down = 0; // GroundPiece::right, down
    };
    struct Part {
        uint32_t number = 0;
        uint16_t index = 0, count = 0; // which part, of how many
        std::vector<uint8_t> bytes;
    };
    uint16_t           ground = 0; // GroundMsg::state
    uint32_t           state = 0;
    bool               none = false; // no pieces, and nothing left of one: there is no table
    uint32_t           tick = 0;   // of the server: when the pieces were there
    std::vector<Place> places;     // at most kMaxGroundPieces
    std::vector<Part>  parts;      // together at most kGroundPieceBytes
};
constexpr int kMaxGroundPieces = 24; // PixelGround::kMaxPieces
constexpr size_t groundPartBytes(size_t bytes) { return 10 + bytes; } // it takes in the message

struct GroundRequestMsg {
    std::vector<uint16_t> chunks; // at most kGroundRequestChunks; none and no parts: asks for the revisions of all chunks
    struct Part {
        uint32_t number = 0;
        uint16_t index = kAll; // of a block of GroundPiecesMsg
        static constexpr uint16_t kAll = 0xFFFF;
    };
    std::vector<Part> parts; // at most kGroundRequestParts
};

// Chunk index of the content (kContentChunk bytes, the last one shorter)
struct ContentMsg {
    uint32_t             index = 0;
    std::vector<uint8_t> bytes;
};

using ClientMessage = std::variant<ConnectMsg, InputMsg, ClientDisconnectMsg, ChatSendMsg, ContentRequestMsg,
                                   GroundRequestMsg, TemplatesKnownMsg>;
using ServerMessage = std::variant<WelcomeMsg, RejectMsg, SnapshotMsg, PlayerListMsg, ServerDisconnectMsg, InventoryMsg,
                                   FellingMsg, MatchMsg, MonstersMsg, ResourcesMsg, ChatMsg, LogsMsg,
                                   ContentMsg, SignalMsg, ObjectsMsg, ProjectilesMsg, ScreenMsg, PropsMsg, StructuresMsg,
                                   GroundMsg, TemplatesMsg, GroundPiecesMsg>;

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
