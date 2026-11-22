#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include <vector>

#include "rules/PlayerMovement.h"
#include "renderer/Camera.h"

class Input;
class World;
struct SideRules;

// Die eigene Spielfigur auf dem Client.
// Simuliert mit festem Takt (kTickRate) und interpoliert fürs Bild dazwischen. Online werden die Befehle
// aufbewahrt, bis der Server sie bestätigt: kommt ein Snapshot, wird vom Serverzustand aus mit den noch
// offenen Befehlen neu gerechnet (Client-Side Prediction). Kleine Abweichungen werden weich ausgeglichen.
class Player {
public:
    // Setzt Zustand und Blickrichtung (Spawn, Verbindungsaufbau)
    void reset(const PlayerState& state, bool online);

    // Maus auswerten (jedes Frame, sofort spürbar) und fällige Simulationsschritte ausführen.
    // Liefert die Anzahl neuer Befehle.
    int update(const Input& input, const World& world, float frameTime);

    // Abgleich mit dem Serverzustand nach Befehl ackSequence. teleported: der Server hat die Figur versetzt
    // (Wiederbelebung im Lager) – dann springen statt gleiten, und es zählt nicht als Vorhersagefehler.
    void reconcile(const PlayerState& serverState, uint32_t ackSequence, const World& world, bool teleported = false);

    // Noch nicht vom Server bestätigte Befehle (älteste zuerst)
    const std::deque<PlayerCommand>& pendingCommands() const { return pending_; }

    const PlayerState& state() const { return current_; }
    // Augen der Figur, Blick nach der Maus. Im Bett liegen die Augen am Kopfende auf dem Kissen
    Camera             camera() const;
    // Größte Abweichung zwischen Vorhersage und Server (m) – sollte praktisch 0 sein
    float              maxCorrection() const { return maxCorrection_; }

    // Entwickleroption: läuft selbstständig im Kreis und springt ab und zu (Netzwerktests)
    void setBot(bool bot) { bot_ = bot; }
    // Entwickleroption --walk: läuft stur geradeaus (Kollisionstests)
    void setWalk(bool walk) { walk_ = walk; }
    // Debug F4: schweben (Noclip) – die Figur selbst fliegt, online wie normales Gehen (kButtonFly)
    void setFlying(bool flying) { flying_ = flying; }
    bool flying() const { return flying_; }
    // Tot: keine Bewegung mehr (der Server ignoriert die Tasten dann ebenso)
    void setFrozen(bool frozen) { frozen_ = frozen; }
    // Hindernisse für die nächsten Simulationsschritte (andere Figuren, liegende Stämme); gelten auch beim Abgleich
    // furniture: Betten; felled: Forest::felledFlags (gilt bis zum nächsten Aufruf – jedes Frame neu gesetzt)
    void setObstacles(std::vector<Vec3> players, std::vector<LogCollider> logs, std::vector<BoxCollider> boxes = {},
                      std::vector<TurnedBox> furniture = {}, std::span<const uint8_t> felled = {}) {
        obstacleFelled_ = felled;
        obstaclePlayers_ = std::move(players);
        obstacleLogs_ = std::move(logs);
        obstacleBoxes_ = std::move(boxes);         // Bauteile (Verteidigung)
        obstacleFurniture_ = std::move(furniture); // Betten (Verteidigung)
    }
    // Entwickleroption --attack: Blick auf ein Ziel drehen (statt per Maus)
    void setYaw(float yaw) { yaw_ = yaw; }

    // Spielart Seitenansicht (rules/SideScroller.h; nullptr = frei in 3D): A/D bzw. Pfeiltasten laufen, Leertaste/W
    // springt, die Maus dreht nicht. Der Zeiger muss gültig bleiben, solange er gesetzt ist
    void setSide(const SideRules* side) { side_ = side; }
    // Seitenansicht: gewählte Figur sofort vorhersagen, bis der Server sie bestätigt (PlayerState::figure)
    void setFigure(uint8_t figure) {
        pendingFigure_ = figure;
        current_.figure = previous_.figure = figure;
    }

    // Rasse der Figur (Tempo, Sprungkraft) – online die, die der Server im Willkommen nennt
    void setRace(Race race) { race_ = race; }
    Race race() const { return race_; }

private:
    PlayerState               previous_, current_; // letzte zwei Simulationsschritte
    float                     accumulator_ = 0;    // noch nicht simulierte Zeit
    float                     yaw_ = 0, pitch_ = 0;
    uint32_t                  nextSequence_ = 1;
    uint32_t                  lastAck_ = 0;
    bool                      online_ = false;
    std::deque<PlayerCommand> pending_;
    Vec3                      correction_;         // weich abklingender Versatz nach einer Korrektur
    float                     maxCorrection_ = 0;
    bool                      bot_ = false;
    bool                      frozen_ = false;
    bool                      walk_ = false;
    bool                      flying_ = false;
    std::vector<Vec3>         obstaclePlayers_;
    std::vector<LogCollider>  obstacleLogs_;
    std::vector<BoxCollider>  obstacleBoxes_;
    std::span<const uint8_t>  obstacleFelled_;
    std::vector<TurnedBox>    obstacleFurniture_;
    const SideRules*          side_ = nullptr;
    uint8_t                   pendingFigure_ = 255; // gewählt, vom Server noch nicht bestätigt
    uint8_t sideBotButtons() const; // --bot in der Seitenansicht: läuft nach rechts und springt über Lücken und Stufen
public:
    MoveObstacles             obstacles() const { // Kollision für die Vorhersage (auch Debug-Ansicht)
        return {.players = obstaclePlayers_, .logs = obstacleLogs_, .boxes = obstacleBoxes_, .felled = obstacleFelled_,
                .furniture = obstacleFurniture_, .side = side_};
    }
private:
    Race                      race_ = Race::Human;
};
