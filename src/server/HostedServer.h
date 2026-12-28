#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "server/Server.h"
#include "server/WorldStore.h"

// Server that runs inside the game itself ("host game"): the same server as best3dgame_server, only in its own thread.
// The host connects via 127.0.0.1 like any other player – so there is no special path, and everything that works with
// the dedicated server works here too.
class HostedServer {
public:
    HostedServer() = default;
    HostedServer(const HostedServer&) = delete;
    HostedServer& operator=(const HostedServer&) = delete;
    ~HostedServer() { stop(); }

    // Opens the world (creates it with seed and settings if new), generates the terrain and opens the port – blocks
    // briefly for that. Only then does the server run in the background. false + error text, e.g. if the port is taken.
    // project: project for a new world (empty = the example); an existing world keeps its own
    bool start(const std::filesystem::path& worldDir, uint32_t seed, const WorldSettings& settings,
               const ServerConfig& config, std::string& error, const std::string& project = {});

    // Saves, signs off all players and waits for the thread to end
    void stop();

    bool     isRunning() const { return thread_.joinable(); }
    void setPaused(bool paused) {
        if (server_) server_->setPaused(paused);
    }
    // Console command to the server (thread-safe), e.g. "ai on"
    void     consoleLine(std::string line) {
        if (server_) server_->queueConsoleLine(std::move(line));
    }
    // Values of templates for the running match (thread-safe, Server::changeTemplates)
    void     changeTemplates(std::span<const TemplateChange> changes) {
        if (server_) server_->queueTemplates(changes);
    }
    uint16_t port() const { return port_; }
    bool     alone() const { return server_ && server_->alone(); } // nobody else is there or may join
    Server::Announced announced() const { return server_ ? server_->announced() : Server::Announced{}; }
    // Folder name of the hosted world (UTF-8), empty if nothing runs
    std::string worldName() const { return isRunning() ? pathToUtf8(store_.dir().filename()) : std::string(); }

private:
    WorldStore              store_;
    std::unique_ptr<Server> server_;
    std::thread             thread_;
    uint16_t                port_ = 0;
};
