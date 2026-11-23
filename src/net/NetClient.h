#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "net/Protocol.h"
#include "net/Socket.h"

// Connection of the game to a dedicated server.
// Takes care of connecting (with retries), timeouts and ping; all messages from the server are passed on to the game.
// If the world has content (net/Content.h: map, templates), it downloads it in chunks after the welcome and passes the
// welcome on only once everything is here – until then the status stays Connecting (loadProgress reports the progress).
class NetClient {
public:
    enum class Status { Idle, Connecting, Connected, Failed };

    // Starts connecting. false if the address is already wrong (error text in error()).
    // playerKey: 32 hex digits under which the server stores the save state
    // race: requested race in case the player is new in this world (otherwise the saved one applies)
    // faction: chosen faction (applies on every join)
    bool connect(std::string_view address, std::string_view playerName, std::string_view playerKey, Race race,
                 Faction faction, double now);
    // Developer option: requested start point (sent along with the connect)
    void requestSpawn(float x, float z, float yaw);
    // Signs off from the server
    void disconnect();

    // Receive packets, retry connecting, check for timeouts
    void update(double now, std::vector<ServerMessage>& messages);

    // Sends all commands and inventory actions not yet acknowledged (older ones as repetition in case packets were
    // lost)
    void sendInput(const std::deque<PlayerCommand>& pending, const std::deque<InventoryAction>& actions, double now);

    // Send a chat line (the caller repeats it until the server acknowledges it)
    void sendChat(const ChatSendMsg& msg) const {
        if (status_ == Status::Connected) send(msg);
    }

    Status             status() const { return status_; }
    const std::string& error() const { return error_; }
    const std::string& addressText() const { return addressText_; }
    uint8_t            playerId() const { return playerId_; }
    int                pingMs() const { return (int)(pingMs_ + 0.5f); }
    // Content of the world (packed, see unpackContent) – valid from the welcome on; empty if the world has none
    std::span<const uint8_t> content() const { return content_; }
    double                   contentSeconds() const { return contentSeconds_; } // this is how long loading took
    // Share of the downloaded content 0..1, < 0 = nothing is being downloaded
    float loadProgress() const {
        return loading_ ? (float)chunksReceived_ / (float)std::max<size_t>(chunkHave_.size(), 1) : -1.0f;
    }

private:
    void fail(std::string reason);
    void send(const ClientMessage& message) const;
    void requestContent(double now); // request missing chunks (at most one window in flight)

    UdpSocket   socket_;
    NetAddress  server_;
    Status      status_ = Status::Idle;
    std::string error_;
    std::string addressText_;
    ConnectMsg  connectMsg_;
    double      connectStarted_ = 0;
    double      lastConnectSent_ = 0;
    double      lastReceived_ = 0;
    uint8_t     playerId_ = 0;
    float       pingMs_ = 0;
    bool        hasPing_ = false;
    // Content download
    bool                 loading_ = false;
    WelcomeMsg           pendingWelcome_;  // waits until the content is here
    std::vector<uint8_t> content_;
    std::vector<uint8_t> chunkHave_;       // per chunk: 1 = arrived
    std::vector<double>  chunkAskedAt_;    // per chunk: when last requested
    size_t               chunksReceived_ = 0, firstMissing_ = 0;
    double               contentStarted_ = 0, contentSeconds_ = 0;
};
