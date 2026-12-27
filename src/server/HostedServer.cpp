#include "server/HostedServer.h"

#include "core/Log.h"

bool HostedServer::start(const std::filesystem::path& worldDir, uint32_t seed, const WorldSettings& settings,
                         const ServerConfig& config, std::string& error, const std::string& project) {
    SlowPart part("own server: the files of the world");
    stop();
    if (!store_.open(worldDir, seed, settings, error, project)) {
        store_.close();
        return false;
    }
    part.next("own server: project and map");
    server_ = std::make_unique<Server>(config, store_);
    if (!server_->open(error)) {
        server_.reset();
        store_.close();
        return false;
    }
    port_ = config.port;
    thread_ = std::thread([server = server_.get()] { server->run(); });
    return true;
}

void HostedServer::stop() {
    if (thread_.joinable()) {
        server_->requestStop();
        server_->setPaused(false); // leaving directly from the pause menu must wake the thread
        thread_.join();
    }
    server_.reset();
    store_.close();
    port_ = 0;
}
