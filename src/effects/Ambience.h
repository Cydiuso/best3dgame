#pragma once

#include <span>
#include <vector>

#include "math/Math.h"
#include "renderer/ParticleData.h"
#include "renderer/TreeData.h"
#include "world/Wind.h"

class World;
struct WorldClock;

// Atmosphäre (reine Optik, nur auf dem Client): Nebelschwaden, fallendes Laub, Vögel, Schmetterlinge, Mücken,
// Käfer und nachts Leuchtkäfer.
//
// Gleich bei allen Spielern, ohne ein Byte Netzwerk: Alles ist eine feste Funktion aus Ort und gemeinsamer Zeit.
// Die Welt ist in Zellen geteilt; ob in einer Zelle etwas ist und wo, entscheidet ein Zufallswert aus den
// Zellkoordinaten, die Bewegung eine Formel über die Serverzeit (Server-Tick, den jeder Client kennt) und die
// Tageszeit (WorldClock, führt der Server). Was ein Spieler sieht, sieht ein anderer an derselben Stelle genauso.
//
// Was wann:
//  - Nebelschwaden: morgens dicht, nachts lockerer, mittags keine; mehr in Senken und am Teich. Treiben mit dem Wind,
//    starker Wind weht sie fort.
//  - Laub: Laubbäume in der Nähe lassen ab und zu ein Blatt fallen; es taumelt, treibt mit dem Wind (Richtung und
//    Stärke zu Beginn des Falls, Wind.h), liegt dann kurz und vergeht (auf dem Teich schwimmt es). Je stärker der
//    Wind, desto mehr Blätter reißt er ab und desto weiter trägt er sie.
//  - Aufgewirbeltes Laub: ab mittlerem Wind hebt eine Böe hier und da ein paar Blätter vom Boden, trägt sie kreisend
//    mit und lässt sie wieder fallen – unter Laubbäumen viel, auf offener Wiese wenig.
//  - Vögel: tagsüber ab und zu ein Schwarm hoch oben, gelegentlich ein Greifvogel, der kreist.
//  - Insekten: tagsüber Schmetterlinge über der Wiese und (selten) Käfer am Boden; Mückenschwärme vor allem am Teich.
//  - Leuchtkäfer: nachts, am Teich mehr.
//
// Leistung: Pro Frame einige hundert Teilchen auf der CPU (Zellen im Umkreis, Laubbäume bis 40 m), sortiert und in
// einem Draw gezeichnet. Teuer ist höchstens der Nebel (große, durchscheinende Flächen = Überzeichnen); er wird
// deshalb nahe der Kamera ausgeblendet und ist mittags ganz aus. Ist Nebel im Bild, zeichnet der Renderer in zwei
// Durchgängen (wie für die Wasserspiegelung), damit der Nebel die Tiefe lesen kann. Gemessen: <= 0,06 ms.
class Ambience {
public:
    // treeHeights[i] = Höhe von World::trees()[i] in m (aus den Baummodellen)
    void reset(const World& world, std::vector<float> treeHeights);

    // Teilchen für dieses Frame, hinten zuerst sortiert. time = gemeinsame Zeit in s (Serverzeit), wind = Wind der
    // Welt (auch zu früheren Zeiten: ein Blatt fliegt mit dem Wind, der beim Losfliegen wehte),
    // motions = Bäume, die gefällt werden/sind (die lassen kein Laub fallen)
    void build(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind,
               std::span<const TreeMotion> motions, std::vector<ParticleInstance>& out);

private:
    void addFog(const Vec3& camera, float strength, double time);
    void addLeaves(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind,
                   std::span<const TreeMotion> motions);
    void addWhirls(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind);
    void addBirds(const Vec3& camera, float day, double time);
    void addFireflies(const Vec3& camera, float amount, double time);
    void addInsects(const Vec3& camera, float hours, float day, double time);

    // Boden unter (x, z): Gelände, über dem Teich die Wasseroberfläche
    float groundAt(float x, float z) const;
    // 1 am Teichufer, 0 ab range m Abstand
    float nearPond(float x, float z, float range) const;
    void  add(ParticleKind kind, const Vec3& pos, float size, const Vec3& color, float alpha, float angle = 0,
              float phase = 0, float seed = 0);

    const World*                  world_ = nullptr;
    std::vector<float>            treeHeights_;
    std::vector<ParticleInstance> particles_;
    std::vector<uint8_t>          treeMoving_; // je Baum: gerade in TreeMotion (kein Laub)
    std::vector<Vec3>             nearTrees_;  // Bäume nahe der Kamera (x, z; y = 1 Laubbaum, 0,4 Nadelbaum)
    Vec3                          windDir_{0.85f, 0.0f, 0.53f}; // Wind dieses Frames (ohne kurzes Pendeln)
};
