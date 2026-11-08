#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "game/PlayerMovement.h"
#include "game/World.h"
#include "math/Random.h"
#include "net/Protocol.h"
#include "net/Socket.h"

struct ServerConfig {
    uint16_t    port = kDefaultPort;
    uint32_t    seed = 1337;
    int         maxPlayers = 16;
    std::string name = "best3dgame Server";
};

// Dedizierter Server: nimmt Verbindungen an, simuliert alle Spieler autoritativ mit 60 Hz
// und verteilt Snapshots an alle Clients.
class Server {
public:
    explicit Server(const ServerConfig& config);

    // Läuft, bis requestStop() aufgerufen oder "quit" eingegeben wird. Liefert den Exit-Code.
    int run();

    // Thread-sicher (z. B. aus dem Strg+C-Handler)
    void requestStop() { stop_ = true; }

    // Thread-sicher: Zeile von der Konsole, wird im nächsten Tick ausgeführt
    void queueConsoleLine(std::string line);

private:
    struct Client {
        bool        active = false;
        NetAddress  address;
        uint32_t    nonce = 0;
        std::string name;
        uint8_t     color = 0;
        PlayerState state;
        uint32_t    lastSequence = 0;   // zuletzt simulierter Befehl
        float       credit = 0;         // wie viele Befehle gerade simuliert werden dürfen (gegen Speedhacks)
        uint32_t    lastClientTimeMs = 0;
        double      lastClientTimeAt = 0;
        double      lastHeard = 0;      // Zeitpunkt des letzten Pakets
        double      joinedAt = 0;
    };

    void receivePackets(double now);
    void handleConnect(const NetAddress& from, const ConnectMsg& msg, double now);
    void handleInput(Client& client, const InputMsg& msg, double now);
    void tick(double now);
    void sendSnapshots(double now);
    void sendPlayerList();
    void dropClient(Client& client, const std::string& reason, bool notify);
    void executeConsoleCommands();

    Client*     findClient(const NetAddress& address);
    int         activeCount() const;
    std::string uniqueName(std::string wanted) const;
    uint8_t     freeColor() const;
    WelcomeMsg  welcomeFor(const Client& client, uint8_t id) const;

    void send(const NetAddress& to, const ServerMessage& message) const;
    void sendToAll(const ServerMessage& message) const;

    ServerConfig        config_;
    World               world_;
    UdpSocket           socket_;
    std::vector<Client> clients_; // Index = Spieler-ID
    uint32_t            tick_ = 0;
    bool                playerListDirty_ = false;
    Random              rng_;

    std::atomic<bool>        stop_{false};
    std::mutex               consoleMutex_;
    std::vector<std::string> consoleLines_;
};
