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

// Verbindung des Spiels zu einem dedizierten Server.
// Kümmert sich um Verbindungsaufbau (mit Wiederholungen), Zeitüberschreitungen und Ping;
// alle Nachrichten vom Server werden an das Spiel weitergereicht.
// Hat die Welt Inhalte (net/Content.h: Karte, Vorlagen), lädt er sie nach dem Welcome in Stücken und reicht das
// Welcome erst weiter, wenn alles da ist – bis dahin bleibt der Status Connecting (loadProgress nennt den Stand).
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
    // Inhalte der Welt (gepackt, siehe unpackContent) – gültig ab dem Welcome; leer, wenn die Welt keine hat
    std::span<const uint8_t> content() const { return content_; }
    double                   contentSeconds() const { return contentSeconds_; } // so lange hat das Laden gedauert
    // Anteil der geladenen Inhalte 0..1, < 0 = es wird gerade nichts geladen
    float loadProgress() const {
        return loading_ ? (float)chunksReceived_ / (float)std::max<size_t>(chunkHave_.size(), 1) : -1.0f;
    }

private:
    void fail(std::string reason);
    void send(const ClientMessage& message) const;
    void requestContent(double now); // fehlende Stücke anfordern (höchstens ein Fenster voll unterwegs)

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
    // Inhalte laden
    bool                 loading_ = false;
    WelcomeMsg           pendingWelcome_;  // wartet, bis die Inhalte da sind
    std::vector<uint8_t> content_;
    std::vector<uint8_t> chunkHave_;       // je Stück: 1 = angekommen
    std::vector<double>  chunkAskedAt_;    // je Stück: wann zuletzt angefordert
    size_t               chunksReceived_ = 0, firstMissing_ = 0;
    double               contentStarted_ = 0, contentSeconds_ = 0;
};
