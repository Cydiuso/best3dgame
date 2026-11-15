#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "rules/PlayerMovement.h" // LogCollider
#include "rules/Race.h"
#include "world/Trees.h"
#include "math/Math.h"

class World;

// Bäumefällen: Regeln und Zustand der Bäume – gemeinsam für Server und Spiel.
//
// Jeder Baum steht oder ist gefällt (dann bleibt ein Stumpf, und nach kRegrowSeconds wächst er nach).
// Jeder Axthieb zieht dem Baum Hiebpunkte ab (je nach Rasse, siehe RaceDef::chopPower); er fällt, sobald
// treeToughness() erreicht ist – für Menschen und Elfen nach hitsToFell() Hieben. Wer den letzten Hieb führt,
// bekommt woodFromTree() Holz.
// Online führt nur der Server die Hiebe aus (chop) und verteilt den Zustand (ForestMsg); die Clients halten
// eine Kopie (applyRemote). Im lokalen Spiel ist das Spiel selbst die Autorität.
// Stümpfe behalten die Kollision des Stamms (World::resolveCollision).
//
// Physik eines gefällten Baums: er kippt als starrer Stab um die Schnittfläche, schlägt auf Gelände auf (der
// Landewinkel hängt vom Hang ab), federt zurück und bleibt dann kLogSeconds liegen. Die Fallkurve ist eine
// Funktion der Zeit seit dem Fällen (fallTilt) – Server, Vorhersage und Darstellung rechnen also gleich. Der liegende
// Stamm ist ein Hindernis für die Bewegung (logs() -> MoveObstacles); der Server schickt dafür mit, wie lange ein
// Fall her ist (ForestMsg::falls).

constexpr float  kChopReach = 2.0f;       // m von der Körpermitte bis zur Stammoberfläche (so weit reicht die Axt im Bild)
constexpr float  kChopAim = 0.6f;         // Bogenmaß: so weit darf der Stamm neben der Blickrichtung liegen
constexpr float  kChopInterval = 0.7f;    // s pro Axthieb (Dauer der Animation)
constexpr float  kChopImpact = 0.34f;     // s nach Beginn des Hiebs trifft die Axt
constexpr double kRegrowSeconds = 15 * 60; // s, bis an einem Stumpf wieder ein Baum steht
constexpr double kHitMemorySeconds = 60;  // s ohne Hieb, dann ist der Baum wieder "heil"
constexpr float  kStumpHeight = 0.45f;    // m bei Baumgröße 1, Höhe der Schnittfläche über dem Fußpunkt
constexpr double kLogSeconds = 60;        // s, so lange liegt ein gefällter Stamm (Hindernis), dann verschwindet er
constexpr int    kLogChops = 3;           // Hiebe, bis ein liegender Stamm zerhackt ist (verschwindet sofort, Scheite fallen)
// Holzscheite: beim Zerhacken fallen billetCount() Scheite neben den Stamm und bleiben kBilletSeconds liegen. Man hebt
// sie einzeln auf (E) – sie geben das meiste Holz des Baums, das Fällen selbst nur wenig. Wo ein Scheit liegt, folgt
// aus Baum, Fallrichtung und Nummer (billetSpot): übers Netz geht je Stamm nur, welche noch da sind (8 Bits)
constexpr int    kMaxBillets = 8;
constexpr int    kWoodPerBillet = 1;
constexpr double kBilletSeconds = 5 * 60;  // s, dann verschwinden liegen gebliebene Scheite
constexpr float  kBilletFlight = 0.9f;     // s fliegen die Scheite aus dem Stamm, bevor sie liegen
constexpr float  kBilletReach = 2.4f;      // m von den Füßen zum Scheit (wie Sammeln mit der Hand)

// Winkel (Bogenmaß, 0 = steht), bei dem ein Baum in Richtung fallYaw auf dem Gelände aufschlägt
float landingTilt(const World& world, const Tree& tree, float fallYaw);
// Neigung seconds nach dem Fällen; landed = liegt schon (nach Aufschlag und Zurückfedern)
float fallTilt(const Tree& tree, float landing, float seconds, bool* landed = nullptr);

int hitsToFell(const Tree& tree);    // 4..9 normale Hiebe, nach Größe und Art
int treeToughness(const Tree& tree); // Hiebpunkte bis zum Fallen (hitsToFell * kChopPowerNormal)
// Hiebe, die ein Spieler dieser Rasse noch braucht, wenn der Baum schon damage Hiebpunkte abbekommen hat
int hitsLeft(const Tree& tree, int damage, Race race);
int woodFromTree(const Tree& tree, Race race); // fürs Fällen: 1, Menschen eins mehr (das meiste geben die Scheite)
int billetCount(const Tree& tree);             // 4..8 Scheite je zerhacktem Stamm, nach Größe
// Ruheplatz von Scheit index eines Baums, der in Richtung fallYaw gefallen ist (Boden, Drehung um die Hochachse)
struct BilletSpot {
    Vec3  pos;
    float yaw;
};
BilletSpot billetSpot(const World& world, int tree, float fallYaw, int index);

// Abstand von der Körpermitte bis zur Stammoberfläche (waagrecht)
float chopDistance(const Tree& tree, const Vec3& feet);

class Forest {
public:
    void   reset(size_t treeCount);
    size_t size() const { return trees_.size(); }

    // Je Baum 1 = gefällt (für MoveObstacles::felled: vom gefällten bleibt nur der Stumpf als Hindernis)
    std::span<const uint8_t> felledFlags() const { return felledFlags_; }
    bool  standing(int tree) const { return valid(tree) && !trees_[(size_t)tree].felled; }
    int   damage(int tree) const { return valid(tree) ? trees_[(size_t)tree].damage : 0; } // Hiebpunkte
    // Zähler, der sich bei jeder Änderung erhöht
    uint32_t revision() const { return revision_; }

    // Stehender Baum vor dem Spieler in Reichweite (der, auf den der Blick am genauesten zeigt); -1 wenn keiner
    int findTarget(const World& world, const Vec3& feet, float yaw) const;
    // Liegender Stamm vor dem Spieler in Reichweite (Index des Baums); -1 wenn keiner
    int findLog(const World& world, const Vec3& feet, float yaw, double now) const;
    // Abstand von der Körpermitte bis zur Oberfläche des liegenden Stamms (waagrecht); sehr groß, wenn keiner liegt
    float logDistance(const World& world, int tree, const Vec3& feet, double now) const;
    // Liegt der Stamm dieses Baums gerade am Boden (aufgeschlagen, noch nicht verschwunden oder zerhackt)?
    bool hasLog(int tree, double now) const;
    // Fester Teil des liegenden Stamms (ohne Krone) als Kapsel; false, wenn keiner liegt
    bool logCapsule(const World& world, int tree, double now, LogCollider& out) const;

    // --- Autorität (Server bzw. lokales Spiel) ---
    // Ein Axthieb eines Spielers dieser Rasse auf einen stehenden Baum. Liefert true, wenn er damit fällt;
    // fallYaw = Fallrichtung (wie die Blickrichtung des Spielers, also vom Spieler weg).
    bool chop(const World& world, int tree, double now, float fallYaw, Race race);
    // Ein Hieb auf den liegenden Stamm; liefert true, wenn er damit zerhackt ist (dann verschwindet er sofort und
    // billetCount() Scheite liegen daneben)
    bool chopLog(const World& world, int tree, double now);

    // --- Holzscheite ---
    struct BilletPile {
        uint16_t tree;
        uint8_t  direction; // Fallrichtung wie Fall::direction (daraus folgen die Plätze)
        uint8_t  mask;      // Bit i: Scheit i liegt noch
    };
    uint8_t billets(int tree) const { return valid(tree) ? trees_[(size_t)tree].billets : 0; }
    float   billetYaw(int tree) const { return valid(tree) ? trees_[(size_t)tree].fallYaw : 0.0f; }
    // Seit wann die Scheite dieses Baums da sind (s; zum Zeichnen erst nach dem Flug)
    double  billetsSince(int tree) const { return valid(tree) ? trees_[(size_t)tree].billetsSince : 0.0; }
    void    piles(std::vector<BilletPile>& out) const; // alle Stämme mit Scheiten
    // Nächstes Scheit vor dem Spieler in Reichweite: Baum (oder -1) und Nummer
    int     findBillet(const World& world, const Vec3& feet, float yaw, int& index) const;
    // Autorität: Scheit aufheben; false, wenn es nicht (mehr) da ist
    bool    takeBillet(int tree, int index);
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
        uint8_t  damage; // Hiebpunkte
    };
    struct Fall {
        uint16_t tree;
        uint8_t  direction; // 0..255 = 0..2π
        uint8_t  age;       // Viertelsekunden seit dem Fällen (höchstens kLogSeconds)
    };
    // Gefällte Bäume (aufsteigend), angeschlagene Bäume, in den letzten Sekunden gefällte (mit Richtung)
    void exportState(double now, std::vector<uint16_t>& felled, std::vector<Damage>& damaged, std::vector<Fall>& falls,
                     std::vector<BilletPile>& billets) const;
    // Übernimmt den Serverstand für die Bäume first..end-1 (Client); falls = Fallrichtung und Alter der liegenden
    // Stämme
    void applyRemote(const World& world, double now, size_t first, size_t end, std::span<const uint16_t> felled,
                     std::span<const Damage> damaged, std::span<const Fall> falls, std::span<const BilletPile> billets);

    // --- Physik gefällter Bäume ---
    // Fallrichtung (gerundet wie im Netz) und Zeit seit dem Fällen; false, wenn der Fall unbekannt ist (z. B. vor
    // langer Zeit gefällt)
    bool fallOf(int tree, double now, float& yaw, float& landing, double& seconds) const;
    // Liegende Stämme als Hindernisse für die Bewegung (ab dem Aufschlag bis kLogSeconds)
    void logs(const World& world, double now, std::vector<LogCollider>& out) const;
    // Fallrichtung eines gerade gefällten Baums (aus exportState/ForestMsg)
    static float fallYawFromByte(uint8_t direction) { return (float)direction * (2.0f * kPi / 256.0f); }
    static uint8_t fallYawToByte(float yaw);

private:
    struct Life {
        bool   felled = false;
        int    damage = 0;  // Hiebpunkte seit dem letzten Fällen
        double since = 0;   // Zeit des letzten Hiebs bzw. des Fällens
        float  fallYaw = 0;
        float  landing = 0; // Landewinkel (Bogenmaß)
        float  fallSeconds = 0; // Dauer des Falls bis zum Liegen
        bool   hasFall = false; // Fallrichtung und -zeit bekannt (sonst kein liegender Stamm)
        int    logChops = 0;    // Hiebe auf den liegenden Stamm (Autorität)
        uint8_t billets = 0;    // Bit i: Scheit i liegt noch
        double billetsSince = 0; // Zeit des Zerhackens
    };
    void startFall(const World& world, int tree, float fallYaw, double since);
    bool valid(int tree) const { return tree >= 0 && tree < (int)trees_.size(); }

    std::vector<Life> trees_;
    std::vector<uint8_t> felledFlags_;
    void syncFlags() {
        felledFlags_.resize(trees_.size());
        for (size_t i = 0; i < trees_.size(); ++i) felledFlags_[i] = trees_[i].felled ? 1 : 0;
    }
    uint32_t          revision_ = 0;
};
