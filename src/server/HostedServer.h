#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "server/Server.h"
#include "server/WorldStore.h"

// Server, der im Spiel selbst läuft ("Spiel hosten"): derselbe Server wie best3dgame_server, nur in einem
// eigenen Thread. Der Host verbindet sich wie jeder andere Spieler über 127.0.0.1 – es gibt also keinen
// Sonderweg, und alles, was mit dem dedizierten Server geht, geht auch hier.
class HostedServer {
public:
    HostedServer() = default;
    HostedServer(const HostedServer&) = delete;
    HostedServer& operator=(const HostedServer&) = delete;
    ~HostedServer() { stop(); }

    // Öffnet die Welt (legt sie mit seed und settings an, falls neu), erzeugt das Gelände und öffnet den Port –
    // blockiert dafür kurz. Erst dann läuft der Server im Hintergrund. false + Fehlertext, z. B. wenn der Port belegt
    // ist.
    // project: Projekt für eine neue Welt (leer = das Beispiel); eine vorhandene Welt behält ihres
    bool start(const std::filesystem::path& worldDir, uint32_t seed, const WorldSettings& settings,
               const ServerConfig& config, std::string& error, const std::string& project = {});

    // Speichert, meldet alle Spieler ab und wartet auf das Ende des Threads
    void stop();

    bool     isRunning() const { return thread_.joinable(); }
    // Konsolenbefehl an den Server (thread-sicher), z. B. "ki an"
    void     consoleLine(std::string line) {
        if (server_) server_->queueConsoleLine(std::move(line));
    }
    uint16_t port() const { return port_; }
    // Ordnername der gehosteten Welt (UTF-8), leer, wenn nichts läuft
    std::string worldName() const { return isRunning() ? pathToUtf8(store_.dir().filename()) : std::string(); }

private:
    WorldStore              store_;
    std::unique_ptr<Server> server_;
    std::thread             thread_;
    uint16_t                port_ = 0;
};
