#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "game/Trees.h"
#include "math/Math.h"

class World;

// Bäumefällen: Regeln und Zustand der Bäume – gemeinsam für Server und Spiel.
//
// Jeder Baum steht oder ist gefällt (dann bleibt ein Stumpf, und nach kRegrowSeconds wächst er nach).
// Ein Baum fällt nach hitsToFell() Axthieben; wer den letzten Hieb führt, bekommt woodFromTree() Holz.
// Online führt nur der Server die Hiebe aus (chop) und verteilt den Zustand (ForestMsg); die Clients halten
// eine Kopie (applyRemote). Im lokalen Spiel ist das Spiel selbst die Autorität.
// Stümpfe behalten die Kollision des Stamms, die Bewegung (simulatePlayer) hängt also nicht vom Wald ab.

constexpr float  kChopReach = 1.5f;       // m von der Körpermitte bis zur Stammoberfläche
constexpr float  kChopAim = 0.6f;         // Bogenmaß: so weit darf der Stamm neben der Blickrichtung liegen
constexpr float  kChopInterval = 0.7f;    // s pro Axthieb (Dauer der Animation)
constexpr float  kChopImpact = 0.34f;     // s nach Beginn des Hiebs trifft die Axt
constexpr double kRegrowSeconds = 15 * 60; // s, bis an einem Stumpf wieder ein Baum steht
constexpr double kHitMemorySeconds = 60;  // s ohne Hieb, dann ist der Baum wieder "heil"
constexpr float  kStumpHeight = 0.45f;    // m bei Baumgröße 1, Höhe der Schnittfläche über dem Fußpunkt

int hitsToFell(const Tree& tree);   // 4..9, nach Größe und Art
int woodFromTree(const Tree& tree); // 3..8

// Abstand von der Körpermitte bis zur Stammoberfläche (waagrecht)
float chopDistance(const Tree& tree, const Vec3& feet);

class Forest {
public:
    void   reset(size_t treeCount);
    size_t size() const { return trees_.size(); }

    bool  standing(int tree) const { return valid(tree) && !trees_[(size_t)tree].felled; }
    int   hits(int tree) const { return valid(tree) ? trees_[(size_t)tree].hits : 0; }
    // Zähler, der sich bei jeder Änderung erhöht
    uint32_t revision() const { return revision_; }

    // Stehender Baum vor dem Spieler in Reichweite (der, auf den der Blick am genauesten zeigt); -1 wenn keiner
    int findTarget(const World& world, const Vec3& feet, float yaw) const;

    // --- Autorität (Server bzw. lokales Spiel) ---
    // Ein Axthieb auf einen stehenden Baum. Liefert true, wenn er damit fällt; fallYaw = Fallrichtung
    // (wie die Blickrichtung des Spielers, also vom Spieler weg).
    bool chop(int tree, const Tree& t, double now, float fallYaw);
    // Nachwachsen, alte Hiebe vergessen; liefert true, wenn sich etwas geändert hat
    bool update(double now);
    // Gefällte Bäume mit verbleibender Zeit bis zum Nachwachsen (zum Speichern)
    struct FelledTree {
        int    tree;
        double regrowIn; // s
    };
    std::vector<FelledTree> felledTrees(double now) const;
    void                    restoreFelled(int tree, double regrowIn, double now);

    // --- Abgleich übers Netz ---
    struct Damage {
        uint16_t tree;
        uint8_t  hits;
    };
    struct Fall {
        uint16_t tree;
        uint8_t  direction; // 0..255 = 0..2π
    };
    // Bitfeld der gefällten Bäume, angeschlagene Bäume, in den letzten Sekunden gefällte (mit Richtung)
    void exportState(double now, std::vector<uint8_t>& felled, std::vector<Damage>& damaged, std::vector<Fall>& falls) const;
    // Übernimmt den Serverstand (Client)
    void applyRemote(std::span<const uint8_t> felled, std::span<const Damage> damaged);
    // Fallrichtung eines gerade gefällten Baums (aus exportState/ForestMsg)
    static float fallYawFromByte(uint8_t direction) { return (float)direction * (2.0f * kPi / 256.0f); }
    static uint8_t fallYawToByte(float yaw);

private:
    struct Life {
        bool   felled = false;
        int    hits = 0;
        double since = 0;   // Zeit des letzten Hiebs bzw. des Fällens
        float  fallYaw = 0;
    };
    bool valid(int tree) const { return tree >= 0 && tree < (int)trees_.size(); }

    std::vector<Life> trees_;
    uint32_t          revision_ = 0;
};
