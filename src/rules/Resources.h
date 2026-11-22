#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "math/Math.h"
#include "rules/Equipment.h"
#include "rules/PlayerMovement.h" // LogCollider

class World;

// Rohstoffe im Verteidigungsmodus (docs/KONZEPT.md): Sammelstellen im Spielergebiet, aus Seed und Gelände erzeugt –
// Server und Client kennen sie gleich, übertragen wird nur, welche gerade genommen bzw. angeschlagen sind
// (ResourcesMsg, wie der Wald). Äste und lose Steine nimmt man mit der Hand (E), Felsen und Erzadern baut man mit
// der Spitzhacke ab (mehrere Hiebe). Was weg ist, wächst nach einer Weile nach.
enum class ResourceKind : uint8_t { Stick = 0, Pebble = 1, Rock = 2, IronVein = 3 };

struct ResourceNode {
    Vec3         pos;  // Fußpunkt auf dem Gelände
    float        yaw;  // Drehung (Aussehen)
    float        size; // m (Aussehen; Felsen ~1 m)
    ResourceKind kind;
};

constexpr float kGatherReach = 2.4f; // m von den Füßen zur Sammelstelle (Hand und Spitzhacke)

// Alle Sammelstellen der Welt (leer außerhalb der Verteidigung). Höchstens 65535 (IDs sind uint16). placed: die von
// Hand gesetzten einer Karte (Scene::resources) – sie stehen hinten; eine eigene Karte hat nur diese
std::vector<ResourceNode> generateResources(const World& world, std::span<const ResourceNode> placed = {});

ItemId      resourceItem(ResourceKind kind);    // was man bekommt
int         resourceHits(ResourceKind kind);    // so viele Hiebe hält eine Stelle (Hand: 1)
float       resourceRegrow(ResourceKind kind);  // s, bis sie wieder da ist
bool        needsPickaxe(ResourceKind kind);
const char* resourceName(ResourceKind kind);    // "Ast", "Stein", "Fels", "Erzader"

// Zustand aller Stellen bei der Autorität (Server) bzw. als Kopie beim Client
class ResourceField {
public:
    struct Damage {
        uint16_t node;
        uint8_t  hits;
    };

    void reset(size_t count);
    size_t   size() const { return availableAt_.size(); }
    uint32_t revision() const { return revision_; }
    bool     available(int node, double now) const;
    int      hits(int node) const { return hits_[(size_t)node]; }

    // Server: ein Hieb bzw. Aufheben (power Hiebe auf einmal). Liefert, wie viel es gibt (0 = nichts)
    int  harvest(const ResourceNode& node, int index, int power, double now);
    // Gespeicherter Stand: Stelle ist erst in regrowIn s wieder da
    void restore(int node, double regrowIn, double now);
    bool update(double now); // Nachwachsen; true, wenn sich etwas geändert hat

    // Netz: genommene Stellen (aufsteigend) und angeschlagene mit Anzahl Hiebe
    void export_(double now, std::vector<uint16_t>& taken, std::vector<Damage>& damaged) const;
    // Client: Stand für die Stellen first..end-1 vom Server übernehmen
    void apply(uint16_t first, uint16_t end, std::span<const uint16_t> taken, std::span<const Damage> damaged,
               uint32_t revision);
    // Gespeichert: genommene Stellen mit verbleibender Zeit
    struct Taken {
        uint16_t node;
        float    regrowIn;
    };
    std::vector<Taken> takenNodes(double now) const;

private:
    std::vector<double>  availableAt_; // 0 = da, sonst Zeitpunkt (s), ab dem sie wieder da ist
    std::vector<uint8_t> hits_;        // Hiebe, die die Stelle schon abbekommen hat
    uint32_t             revision_ = 0;
};

// Stelle in Reichweite, auf die man schaut (yaw), passend zum Werkzeug: hand = Äste und Steine, sonst Felsen und Erz
// (Spitzhacke). -1, wenn keine
int findResource(std::span<const ResourceNode> nodes, const ResourceField& field, const Vec3& feet, float yaw,
                 bool hand, double now);

// Felsen und Erzadern halten auf (Kollision): je eine Kuppel wie der Fels im Bild (PropModels appendResourceNode), die
// mit dem Abbau schrumpft; abgebaute fehlen. Man kann hinaufspringen und darauf stehen. Für MoveObstacles::logs
void appendRockColliders(std::span<const ResourceNode> nodes, const ResourceField& field, double now,
                         std::vector<LogCollider>& out);
