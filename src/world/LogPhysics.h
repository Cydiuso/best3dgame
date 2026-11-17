#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "rules/PlayerMovement.h" // LogCollider, BoxCollider

class World;
class Forest;

// Physik gefällter Stämme mit Jolt Physics (github.com/jrouwe/JoltPhysics, MIT-Lizenz).
//
// Ein gefällter Baum kippt zuerst entlang der festen Fallkurve (Forest, fallTilt) – Krone und Stamm zusammen, überall
// gleich gerechnet. Beim ersten Aufschlag (Forest::impactSeconds) wird der Stamm ein starrer Körper: eine Kette
// verjüngter Kapseln entlang seiner krummen Mittellinie (logLocalPath, aus dem Baummodell), mit der
// Winkelgeschwindigkeit der Kurve. Er prallt auf, rollt den Hang hinab, stößt an stehende Bäume (ebenso krumm),
// Stümpfe, Felsen, Bauteile und andere Stämme und schläft ein, wenn er liegt. Die Krone zerfällt beim Aufschlag in
// 1-2 Scheite (Forest::spawnCrownBillets); diese und die Scheite vom Zerhacken sind kleine Quader, die ab
// Forest::billetStart ebenso fallen, prallen und liegen bleiben.
//
// Nur die Autorität rechnet das (Server bzw. lokales Spiel) und trägt die Lage in Forest ein (setLogPose); die Clients
// bekommen sie über LogsMsg. Die Umgebung eines Stamms baut die Physik erst auf, wenn es ihn gibt: ein Höhenfeld
// kAreaSize x kAreaSize um ihn (aus Terrain::heightAt, neu, wenn er hinausrollt) und die Bäume, Stümpfe, Felsen und
// Bauteile darin. Leistung: wenige Körper, ein Schritt je Tick (60 Hz) – nur, solange ein Stamm liegt; ein schlafender
// kostet fast nichts.
class LogPhysics {
public:
    static constexpr float kAreaSize = 64.0f;   // m Kantenlänge des Höhenfelds um einen Stamm (1 m je Punkt)
    static constexpr float kAreaMargin = 20.0f; // m: kommt die Mitte des Stamms so nah an den Rand, neu aufbauen

    LogPhysics();
    ~LogPhysics();
    LogPhysics(const LogPhysics&) = delete;
    LogPhysics& operator=(const LogPhysics&) = delete;

    // Ein Schritt (dt s) zur Zeit now: neue Stämme ab dem Aufschlag aufnehmen, zerhackte und verschwundene entfernen,
    // rechnen und die Lagen in forest eintragen. boxes = Bauteile, rocks = Felsen (Kapseln) als feste Hindernisse
    void step(const World& world, Forest& forest, double now, float dt, std::span<const BoxCollider> boxes,
              std::span<const LogCollider> rocks);

    // Stämme bzw. Scheite (Baum, Nummer), die sich gerade bewegen (nicht schlafen) – die schickt der Server öfter
    void movingLogs(std::vector<uint16_t>& out) const;
    void movingBillets(std::vector<std::pair<uint16_t, int>>& out) const;
    bool empty() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
