#pragma once

// Finding games: those on the own network, and the short code a host tells friends.
//
// A game that looks for others sends a small question to every released port of the network (IPv4 broadcast) and of this
// computer; a server others may join answers with what it is. The question is longer than the longest answer, and only
// addresses of the own network get one - so nobody can use a server to flood somebody else.
// Shared by server and client (b3d_common).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "net/Socket.h"

constexpr int kGamePorts = 20; // the released ports kDefaultPort .. kDefaultPort + 19: where games are looked for

// What a server says about itself to those who look for games
struct GameAnnouncement {
    static constexpr int kInfos = 4;
    uint32_t    id = 0;       // random per server: the same game may be reached over several addresses
    uint16_t    protocol = 0; // kProtocolVersion of the server (another one: it cannot be joined)
    int         players = 0, maxPlayers = 0;
    bool        hosted = false; // name: that of the player who hosts it, otherwise that of the server
    std::string name, project;
    std::array<float, kInfos> info{}; // what the rules tell (node "Tell those who look for a game")
    std::string version;     // of the project, for people ("1.0")
    uint32_t    content = 0; // the files it plays, 0 = they are compared while joining (logic/FinishedGame.h sameContent)
};

// Question and answer are the same in every version of the protocol - a game that cannot be joined is shown too, with
// the reason: the answer may only grow at its end, the question never changes
std::vector<uint8_t> encodeGameQuery(uint32_t nonce);
std::optional<uint32_t> decodeGameQuery(std::span<const uint8_t> packet); // its nonce; nothing if it is none
std::vector<uint8_t> encodeGameAnnouncement(uint32_t nonce, const GameAnnouncement& game);
std::optional<GameAnnouncement> decodeGameAnnouncement(std::span<const uint8_t> packet, uint32_t nonce);

// Why this program cannot join the game: another version of the protocol or other files (packed text). Empty: it can
std::string whyNotJoin(const GameAnnouncement& game);

// The side that looks: asks every 1.5 s while update() is called, forgets games that stopped answering
class GameFinder {
public:
    struct Game : GameAnnouncement {
        NetAddress address;
        double     heardAt = 0;
    };
    void update(double now);
    void stop();
    bool running() const { return socket_.isOpen(); }
    const std::vector<Game>& games() const { return games_; } // in the order they were found

private:
    UdpSocket         socket_;
    std::vector<Game> games_;
    uint32_t          nonce_ = 0;
    double            askedAt_ = -100, failedAt_ = -100;
};

// The code of a game in the own network: "K7QM-2XRD" stands for its IPv4 address and port (one of the released ports).
// Letters and digits that look alike count as the same when it is typed. Empty / nothing if there is no such code.
std::string               joinCode(const NetAddress& address);
std::optional<NetAddress> parseJoinCode(std::string_view text);
