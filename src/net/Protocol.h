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

#include "game/PlayerMovement.h"

// Netzwerkprotokoll zwischen best3dgame (Client) und best3dgame_server über UDP.
//
// Ablauf:  Client --Connect--> Server --Welcome--> Client
//          Client --Input (Befehle, ~60/s)--> Server --Snapshot (~30/s)--> alle Clients
//          Server --PlayerList (1/s und bei Änderungen)--> alle Clients
//
// Der Server ist autoritativ: er simuliert jeden Befehl mit simulatePlayer(). Der Client sagt seine
// eigene Bewegung mit demselben Code voraus und gleicht sie mit jedem Snapshot ab.
// Unzuverlässige Nachrichten werden einfach regelmäßig wiederholt (Input enthält alle noch nicht
// bestätigten Befehle, PlayerList kommt jede Sekunde), daher braucht es keine eigene Zuverlässigkeitsschicht.

constexpr uint32_t kProtocolMagic = 0x47443342; // "B3DG"
constexpr uint16_t kProtocolVersion = 1;
constexpr int      kMaxPacketSize = 1400;       // unter der üblichen MTU
constexpr int      kMaxPlayers = 32;
constexpr int      kMaxNameBytes = 20;          // UTF-8
constexpr int      kMaxCommandsPerPacket = 32;
constexpr int      kSnapshotInterval = 2;       // Server-Ticks zwischen Snapshots (60/2 = 30 Hz)

enum class MessageType : uint8_t {
    // Client -> Server
    Connect = 1,
    Input = 2,
    ClientDisconnect = 3,
    // Server -> Client
    Welcome = 10,
    Reject = 11,
    Snapshot = 12,
    PlayerList = 13,
    ServerDisconnect = 14,
};

// ---------------------------------------------------------------------------
// Nachrichten
// ---------------------------------------------------------------------------
struct ConnectMsg {
    uint16_t    version = kProtocolVersion;
    uint32_t    nonce = 0; // zufällig pro Verbindungsversuch
    std::string name;
    bool        wantsSpawn = false; // Entwickleroption --pos/--view
    float       spawnX = 0, spawnZ = 0, spawnYaw = 0;
};

struct InputMsg {
    uint32_t                   clientTimeMs = 0; // kommt im Snapshot zurück -> Ping
    std::vector<PlayerCommand> commands;         // älteste zuerst
};

struct ClientDisconnectMsg {};

struct WelcomeMsg {
    uint8_t     playerId = 0;
    uint32_t    worldSeed = 0;
    uint32_t    serverTick = 0;
    uint8_t     maxPlayers = 0;
    std::string serverName;
    PlayerState spawn;
};

struct RejectMsg {
    std::string reason;
};

struct SnapshotPlayer {
    uint8_t     id = 0;
    PlayerState state;
};

struct SnapshotMsg {
    uint32_t                    serverTick = 0;
    uint32_t                    ackSequence = 0;     // letzter verarbeiteter Befehl dieses Clients
    uint32_t                    echoClientTimeMs = 0;
    std::vector<SnapshotPlayer> players;
};

struct PlayerInfo {
    uint8_t     id = 0;
    uint8_t     color = 0; // Index in kPlayerColors
    std::string name;
};

struct PlayerListMsg {
    std::vector<PlayerInfo> players;
};

struct ServerDisconnectMsg {
    std::string reason;
};

using ClientMessage = std::variant<ConnectMsg, InputMsg, ClientDisconnectMsg>;
using ServerMessage = std::variant<WelcomeMsg, RejectMsg, SnapshotMsg, PlayerListMsg, ServerDisconnectMsg>;

std::vector<uint8_t> encode(const ClientMessage& message);
std::vector<uint8_t> encode(const ServerMessage& message);

// nullopt bei fremden oder kaputten Paketen
std::optional<ClientMessage> decodeClientMessage(std::span<const uint8_t> packet);
std::optional<ServerMessage> decodeServerMessage(std::span<const uint8_t> packet);

// Kürzt auf maxBytes, ohne ein UTF-8-Zeichen zu zerschneiden; entfernt Steuerzeichen
std::string sanitizeName(std::string_view name, size_t maxBytes = kMaxNameBytes);

// Trikotfarben der Spieler (sRGB)
constexpr uint32_t kPlayerColors[] = {
    0xE04040, 0x3D7BE0, 0xF0C030, 0x40B860, 0xA050D0, 0xF08030,
    0x30C0C0, 0xE060A0, 0x90C030, 0x8060F0, 0xC08050, 0xF0F0F0,
};
constexpr int kPlayerColorCount = (int)std::size(kPlayerColors);
