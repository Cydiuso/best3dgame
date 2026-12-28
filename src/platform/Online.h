#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "net/Discovery.h"
#include "net/Socket.h"
#include "platform/OnlinePlugin.h"

// Playing with friends over a service like Steam: loads the plugin a project names (OnlinePlugin.h) and joins it to the
// rest of the game. Its packets go through the ordinary sockets (PacketRelay in net/Socket.h), so server and client do
// not know whether a player sits in the own network or comes over the service.
//
// Without a plugin everything here is empty and does nothing. One service per run of the program: it knows the program
// under one number and does not let it change. Main thread only (apart from the packets).
class Online final : public PacketRelay {
public:
    Online() = default;
    ~Online(); // no socket may be open any more
    Online(const Online&) = delete;
    Online& operator=(const Online&) = delete;

    // plugin: name of the library in plugins/, app: number of the game there. Only the first call counts
    void start(const std::string& plugin, const std::string& app);
    bool running() const { return plugin_ != nullptr; }
    void update(double now);

    // Hosting: with the match (net/Discovery.h) in every picture as long as others are or may be in it, otherwise nullopt
    void offer(const std::optional<GameAnnouncement>& match, bool open);

    struct Friend {
        uint64_t    id = 0;
        std::string name;
        bool        playing = false; // has this game open
        bool        invited = false; // to the match offered now
    };
    // Those online, first who plays this game, then by name. Asked anew at most once a second
    const std::vector<Friend>& friends();
    bool canInvite() const { return plugin_ && plugin_->offered() != 0; }
    void invite(uint64_t friendId);

    struct Game {
        std::string      address; // for join
        GameAnnouncement match;
    };
    const std::vector<Game>& games(); // open matches of friends, of any project and version

    // "lobby:NUMBER", as in games() and as the service gives it on the command line
    static std::string lobbyAddress(uint64_t lobby);
    static uint64_t    parseLobby(std::string_view text); // 0 = no such address

    void     join(uint64_t lobby);
    bool     joining() const { return joining_; }
    uint64_t takeRequested(); // the player took an invitation in the service: the lobby, 0 = none
    // Once, when joining is over: the address of the host for NetClient::connect, or why it did not work (packed text)
    struct Joined {
        std::string address, problem;
    };
    std::optional<Joined> takeJoined(std::string_view project);
    void                  leave(); // out of the match joined

    // PacketRelay (any thread)
    void send(uint64_t peer, bool toServer, std::span<const uint8_t> data) override;
    int  receive(bool asServer, uint64_t& peer, std::span<uint8_t> buffer) override;

private:
    OnlinePlugin*                plugin_ = nullptr;
    void*                        library_ = nullptr;
    bool                         started_ = false, offering_ = false, joining_ = false, joined_ = false;
    double                       now_ = 0, friendsAt_ = -100, gamesAt_ = -100, joinStarted_ = 0;
    std::vector<Friend>          friends_;
    std::vector<Game>            games_;
    std::unordered_set<uint64_t> invited_;
};
