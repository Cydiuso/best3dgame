#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "world/WorldSettings.h"

// Seen und Flüsse im Tal (zusätzlich zum Teich am Start, der in Terrain bleibt). Werden aus Seed und Welteinstellungen
// erzeugt – auf Client und Server gleich – und graben sich ins Gelände (Terrain::heightAt ruft carve auf).
//
// Seen: Mulde mit unregelmäßigem Ufer; der Wasserspiegel liegt knapp unter dem niedrigsten Punkt des Rands, das
// Umland wird zum Ufer hin eingeebnet. Zum Rand flach (Waten), zur Mitte tief.
// Flüsse: Linienzug von Knoten (alle ~8 m) vom Talrand zu einem See oder quer durchs Tal; der Lauf sucht sich
// tieferes Gelände und schlängelt sich (Rauschen). Der Wasserspiegel fällt vom Ursprung zur Mündung nie an – wo das
// Gelände ansteigt, gräbt sich das Bett ein (Böschung), wo es tiefer liegt, wird ein Damm aufgeschüttet.
// Bäche (1-3 m breit, flach), Flüsse (6-12 m) und ein Strom (25-40 m).
//
// Abfragen über ein Raster (32-m-Zellen über das feine Gelände-Gebiet), damit heightAt schnell bleibt.
struct Lake {
    float    x = 0, z = 0;
    float    radius = 0;  // mittlerer Radius (m)
    float    level = 0;   // Wasserspiegel (m)
    float    depth = 0;   // größte Tiefe unter dem Spiegel (m)
    uint32_t shape = 0;   // Zufall für die Uferform
    bool     source = false; // Quelltopf oder Bergsee am Anfang eines Flusses (kein Ziel für andere Flüsse)

    float radiusAt(float angle) const; // Uferlinie in Richtung angle (Bogenmaß)
    float maxRadius() const { return radius * 1.3f; }
    float shoreBand() const;           // Breite des eingeebneten Ufers außerhalb der Uferlinie (m)
};

// Halbe Breite des Flussbetts mindestens so groß, dass das Gelände-Raster (Terrain::kDetailSpacing, 2,5 m) die Rinne
// abbildet – sonst spannt sich das gezeichnete Gelände über einen schmalen Bach, und sein Wasser schaut nur fleckweise
// heraus. Schmale Bäche bekommen so ein flaches, breiteres Bett (das Wasser darin ist entsprechend breit)
constexpr float kMinBedHalf = 2.6f; // m
inline float bedHalfWidth(float width) { return width * 0.5f > kMinBedHalf ? width * 0.5f : kMinBedHalf; }

struct RiverNode {
    float x = 0, z = 0;
    float width = 0; // m, Wasserfläche
    float level = 0; // Wasserspiegel (m), fällt entlang des Laufs
};

// Woher ein Fluss kommt (aus dem Gelände gewählt, siehe WaterSystem::build): Flüsse entspringen nicht mitten am Hang,
// sondern am Fuß der Berge oder in einem See darüber
enum class RiverSource : uint8_t {
    Spring,    // Quelltopf am Fuß des Hangs, Steine dahinter
    Cave,      // Quelle aus einer Felsöffnung im Hang, Quelltopf davor
    Tarn,      // Bergsee, der Fluss ist sein Abfluss
    Waterfall, // Wasser tritt oben an einer Felswand aus und fällt in den Quelltopf an ihrem Fuß
};

// Wasserfall an der Quelle eines Flusses (RiverSource::Waterfall). Vor der Wand ist eine Nische bis auf den Rand des
// Topfs ausgehoben (WaterSystem::carve): die Wand fällt dort fast senkrecht ab, der Vorhang (Terrain::buildWaterfallMesh,
// waterfall.frag) davor
struct Waterfall {
    float x = 0, z = 0;       // Fuß der Wand, Mitte (m)
    float dirX = 0, dirZ = 1; // von der Wand zum Topf (normiert)
    float width = 0;          // Breite des Vorhangs oben (m)
    float top = 0;            // Höhe der Kante (m)
    float bottom = 0;         // Spiegel des Topfs (m)
    float reach = 0;          // so weit (m) vor der Wand ist die Nische ausgehoben
    float halfWidth = 0;      // halbe Breite der Nische (m)
};

struct River {
    std::vector<RiverNode> nodes; // vom Ursprung zur Mündung
    RiverSource source = RiverSource::Spring;
    float sourceX = 0, sourceZ = 0;       // Mitte des Quelltopfs bzw. Sees (m)
    float sourceDirX = 0, sourceDirZ = 1; // Fließrichtung dort (normiert): Steine und Felsöffnung liegen dahinter
    float sourceRadius = 0;               // Radius des Quelltopfs bzw. Sees (m)
    float depth = 0;              // Tiefe in der Mitte (m)
    // Bezugspunkt der Wellenphasen (water.frag): Mitte des Sees bzw. Ursprung des Flusses, in den er mündet – so
    // laufen die Wellen an der Mündung ohne Naht in die andere Wasserfläche über
    float originX = 0, originZ = 0;
    float bankReach() const;      // so weit (m, von der Mitte) formt der Fluss das Gelände
};

class WaterSystem {
public:
    // So weit (m) vor dem Seeufer gehen Flüsse in den See über: Spiegel sinkt auf den des Sees, Strömung kommt zur Ruhe
    static constexpr float kMouthCalm = 25.0f;
    // ground: Geländehöhe ohne Gewässer (Hügel und Berge). halfSize: Gebiet, in dem Gewässer liegen dürfen (m).
    // Ohne Seen und Flüsse in den Einstellungen bleibt alles leer (dann ändert sich am Gelände nichts).
    void build(uint32_t seed, const WorldSettings& settings, float halfSize,
               const std::function<float(float, float)>& ground);

    bool empty() const { return lakes_.empty() && rivers_.empty() && waterfalls_.empty(); }
    const std::vector<Lake>&  lakes() const { return lakes_; }
    const std::vector<River>& rivers() const { return rivers_; }
    const std::vector<Waterfall>& waterfalls() const { return waterfalls_; }

    // Gelände h an (x, z) mit Seen und Flussbetten
    float carve(float x, float z, float h) const;
    // Wasserspiegel an (x, z), wenn die Stelle in einem See oder Fluss liegt (Wasser steht dort, wo das Gelände
    // tiefer ist); sonst kNoWater
    static constexpr float kNoWater = -1.0e9f;
    float levelAt(float x, float z) const;
    // Abstand zum nächsten Ufer (m): außerhalb positiv, im Wasser negativ; weit weg von allem ein großer Wert
    float shoreDistance(float x, float z) const;
    // Liegt (x, z) in einem See oder in einem Fluss, der Vorrang vor self hat (das Mündungsziel, siehe outranks)? Mündungen und
    // Kreuzungen: dort zeichnet nur das größere Gewässer Wasser
    // lakes: Seen mitzählen; margin: so weit (m) über das Flussbett hinaus zählt es noch (negativ: erst innerhalb)
    bool insideOtherWater(float x, float z, const River* self, bool lakes = true, float margin = -0.5f) const;
    // Abstand (m) zum Ufer des nächsten Sees (darin negativ) und dessen Spiegel; ohne See in der Nähe ein großer Wert
    float lakeShore(float x, float z, float& level) const;
    // Fließrichtung (normiert, x/z) und Geschwindigkeit (m/s) an (x, z); 0 außerhalb von Flüssen
    void flowAt(float x, float z, float& dirX, float& dirZ, float& speed) const;

private:
    struct Segment {
        uint16_t river, node; // Strecke node -> node + 1
    };
    struct Cell {
        std::vector<uint16_t> lakes;
        std::vector<Segment>  segments;
        std::vector<uint16_t> falls;
    };
    // Nächste Stelle auf einem Fluss: Abstand zur Mittellinie, Breite und Spiegel dort, Richtung
    struct RiverHit {
        float distance = 1.0e9f, width = 0, level = 0, dirX = 0, dirZ = 0;
        const River* river = nullptr;
    };
    RiverHit nearestRiver(float x, float z) const;
    static constexpr int kMaxRivers = 8; // höchstens so viele Flüsse je Welt (build erzeugt bis zu 6)
    int      nearestPerRiver(float x, float z, RiverHit* hits) const; // je Fluss die nächste Stelle, liefert die Anzahl
    bool     outranks(const River& a, const River& b) const; // a zeichnet an Mündungen das Wasser, nicht b
    bool     nearOtherRiver(float x, float z, const River* self, float margin) const;
    const Cell* cellAt(float x, float z) const;
    float       carveRivers(const Cell& cell, float x, float z, float h, bool nearLake) const; // Betten, Böschung, Damm
    void        buildGrid();

    std::vector<Lake>  lakes_;
    std::vector<River> rivers_;
    std::vector<Waterfall> waterfalls_;
    float              halfSize_ = 0;
    int                cellsPerSide_ = 0;
    std::vector<Cell>  cells_;
    static constexpr float kCell = 32.0f; // m
};
