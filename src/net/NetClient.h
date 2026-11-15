#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "net/Protocol.h"
#include "net/Socket.h"

// Verbindung des Spiels zu einem dedizierten Server.
// Kümmert sich um Verbindungsaufbau (mit Wiederholungen), Zeitüberschreitungen und Ping;
// alle Nachrichten vom Server werden an das Spiel weitergereicht.
class NetClient {
public:
    enum class Status { Idle, Connecting, Connected, Failed };

    // Startet den Verbindungsaufbau. false, wenn schon die Adresse nicht stimmt (Fehlertext in error()).
    // playerKey: 32 Hex-Ziffern, unter denen der Server den Spielstand ablegt
    // race: gewünschte Rasse, falls der Spieler in dieser Welt neu ist (sonst gilt die gespeicherte)
    // faction: gewählte Fraktion (gilt bei jedem Betreten)
    bool connect(std::string_view address, std::string_view playerName, std::string_view playerKey, Race race,
                 Faction faction, double now);
    // Entwickleroption: gewünschter Startpunkt (wird im Connect mitgeschickt)
    void requestSpawn(float x, float z, float yaw);
    // Meldet sich beim Server ab
    void disconnect();

    // Pakete empfangen, Verbindungsaufbau wiederholen, Zeitüberschreitung prüfen
    void update(double now, std::vector<ServerMessage>& messages);

    // Schickt alle noch nicht bestätigten Befehle und Inventar-Aktionen
    // (ältere als Wiederholung, falls Pakete verloren gingen)
    void sendInput(const std::deque<PlayerCommand>& pending, const std::deque<InventoryAction>& actions, double now);

    // Chatzeile schicken (der Aufrufer wiederholt sie, bis der Server sie bestätigt)
    void sendChat(const ChatSendMsg& msg) const {
        if (status_ == Status::Connected) send(msg);
    }

    Status             status() const { return status_; }
    const std::string& error() const { return error_; }
    const std::string& addressText() const { return addressText_; }
    uint8_t            playerId() const { return playerId_; }
    int                pingMs() const { return (int)(pingMs_ + 0.5f); }

private:
    void fail(std::string reason);
    void send(const ClientMessage& message) const;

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
};
