#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "rules/Combat.h"
#include "rules/Equipment.h"
#include "rules/Faction.h"
#include "rules/NpcAi.h"
#include "rules/PlayerMovement.h"
#include "world/World.h"
#include "math/Random.h"
#include "net/Protocol.h"
#include "net/Socket.h"
#include "server/WorldStore.h"

struct ServerConfig {
    uint16_t    port = kDefaultPort;
    int         maxPlayers = 16;
    std::string name = "best3dgame Server";
    // Grund, den die Spieler sehen, wenn der Server beendet wird
    std::string shutdownMessage = "Der Server wurde beendet.";
    bool        consoleHelp = true; // Konsolenbefehle beim Start anzeigen (nicht im Spiel gehostet)
};

// Dedizierter Server: nimmt Verbindungen an, simuliert alle Spieler autoritativ mit 60 Hz
// und verteilt Snapshots an alle Clients. Die Welt (Seed) und die Spielstände kommen aus dem WorldStore;
// gespeichert wird beim Verlassen eines Spielers, jede Minute und beim Beenden.
// Solange Spieler da sind, läuft ein NPC-Gegner mit: er belegt einen freien Spielerplatz (Client::npc) und ist
// für die Clients ein Spieler wie jeder andere, nur ohne Verbindung und Spielstand.
class Server {
public:
    Server(const ServerConfig& config, WorldStore& store);

    // Öffnet den UDP-Port. Optional vor run(), um Fehler (Port belegt) sofort zu erfahren.
    bool open(std::string& error);

    // Läuft, bis requestStop() aufgerufen oder "quit" eingegeben wird. Liefert den Exit-Code.
    // Öffnet den Port selbst, falls open() noch nicht aufgerufen wurde.
    int run();

    // Thread-sicher (z. B. aus dem Strg+C-Handler)
    void requestStop() { stop_ = true; }

    // Thread-sicher: Zeile von der Konsole, wird im nächsten Tick ausgeführt
    void queueConsoleLine(std::string line);

private:
    struct Client {
        bool        active = false;
        bool        npc = false;        // computergesteuert: keine Verbindung, kein Spielstand
        NpcBrain    brain;              // nur NPC
        NetAddress  address;
        NetAddress  localAddress;       // eigene Adresse, an die der Client schreibt (Absender der Antworten)
        uint32_t    nonce = 0;
        std::string name;
        uint8_t     color = 0;
        Race        race = Race::Human; // aus dem Spielstand, sonst wie gewünscht (ConnectMsg)
        Faction     faction = Faction::Grove; // wie im Menü gewählt (ConnectMsg)
        PlayerState state;
        uint32_t    lastSequence = 0;   // zuletzt simulierter Befehl
        float       credit = 0;         // wie viele Befehle gerade simuliert werden dürfen (gegen Speedhacks)
        uint32_t    lastClientTimeMs = 0;
        double      lastClientTimeAt = 0;
        double      lastHeard = 0;      // Zeitpunkt des letzten Pakets
        double      joinedAt = 0;
        Inventory   inventory;
        uint32_t    lastAction = 0;     // zuletzt verarbeitete Aktion
        uint32_t    inventoryRevision = 0;
        uint32_t    inventoryGrants = 0; // Änderungen durch den Server (Holz)
        bool        inventoryDirty = false; // Inventory-Nachricht im nächsten Tick schicken
        float       swingCredit = 2;    // Hiebe (Baum oder Gegner) auf Vorrat, gegen zu schnelles Zuschlagen
        uint8_t     chops = 0;          // zählt die Hiebe, geht mit dem Snapshot raus (Animation)
        // Kampf (siehe Combat.h)
        Vitality    life;
        // Spielstand
        std::string key;                // Spielerschlüssel (Dateiname des Spielstands)
        bool        returning = false;  // Spielstand wurde geladen
        double      earlierPlaySeconds = 0;
        std::string firstSeen;
    };

    void receivePackets(double now);
    void handleConnect(const NetAddress& from, const NetAddress& local, const ConnectMsg& msg, double now);
    void handleInput(Client& client, const InputMsg& msg, double now);
    void handleInventoryActions(Client& client, const std::vector<InventoryAction>& actions, double now);
    void handleChop(Client& client, int tree, double now);
    void handleAttack(Client& attacker, int target, double now);
    void updateLife(Client& client, double now); // Heilung und Wiederbelebung
    void updateNpc(double now);                   // NPC anlegen/entfernen und einen Tick lang steuern
    Client* spawnNpc(Faction faction, double now);
    // Hindernisse für die Bewegung von self: die anderen lebenden Figuren und die liegenden Stämme
    MoveObstacles obstaclesFor(const Client& self);
    // Startpunkt im Lager der Fraktion (zufällig verteilt, damit nicht alle aufeinander stehen)
    PlayerState campSpawn(Faction faction);
    void sendForest(double now);
    void loadForest(double now);
    bool saveForest(double now);
    bool saveClock();
    void tick(double now);
    void sendSnapshots(double now);
    void sendPlayerList();
    void sendInventory(Client& client);
    void dropClient(Client& client, const std::string& reason, bool notify);
    bool savePlayer(const Client& client, double now);
    int  saveAll(double now); // liefert die Anzahl gespeicherter Spieler
    void executeConsoleCommands();

    Client*     findClient(const NetAddress& address);
    int         activeCount() const;
    std::string uniqueName(std::string wanted) const;
    uint8_t     freeColor() const;
    WelcomeMsg  welcomeFor(const Client& client, uint8_t id) const;

    void send(const NetAddress& to, const NetAddress& local, const ServerMessage& message) const;
    void send(const Client& client, const ServerMessage& message) const;
    void sendToAll(const ServerMessage& message) const;

    ServerConfig        config_;
    WorldStore&         store_;
    World               world_;
    UdpSocket           socket_;
    std::vector<Client> clients_; // Index = Spieler-ID
    uint32_t            tick_ = 0;
    bool                playerListDirty_ = false;
    Forest              forest_;
    bool                forestDirty_ = true;
    Random              rng_;
    bool                npcsPaused_ = true; // Debug-Schalter der Spieler: NPC steht still (anfangs an, F9)
    WorldClock          clock_;             // Tageszeit und Mondphase (gespeichert in sky.txt)
    std::vector<LogCollider> logs_;          // liegende Stämme, einmal pro Tick aus forest_
    std::vector<Vec3>   otherPlayers_;       // Zwischenspeicher für obstaclesFor

    std::atomic<bool>        stop_{false};
    std::mutex               consoleMutex_;
    std::vector<std::string> consoleLines_;
};
