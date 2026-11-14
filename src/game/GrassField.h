#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "math/Math.h"
#include "renderer/GrassData.h"

class World;

// Gras um die Kamera (nur auf dem Client): Das Tal ist zu groß, um alles Gras vorab zu erzeugen (Millionen Büschel),
// also wird es in Stücken zu kGrassChunkSize m (world/Grass.h) nachgeladen, wenn die Kamera in die Nähe kommt, und
// wieder vergessen, wenn sie sich entfernt. Jedes Stück ergibt sich nur aus seinen Koordinaten und dem Seed – ein
// erneut erzeugtes Stück sieht genauso aus wie vorher (und bei jedem Spieler gleich).
//
// Leistung: Erzeugen kostet (Geländehöhe je Büschel), daher höchstens kChunksPerFrame Stücke pro Frame, die nächsten
// zuerst; der Ring reicht etwas über die Sichtweite hinaus, damit neue Stücke fertig sind, bevor man sie sieht.
class GrassField {
public:
    void reset(const World& world, uint32_t seed);

    // Stücke um die Kamera nachladen; true, wenn sich die Büschel geändert haben (dann data() neu übergeben)
    bool update(const Vec3& camera);
    const GrassData& data() const { return data_; }

private:
    static constexpr int kChunksPerFrame = 6;

    const World*                                              world_ = nullptr;
    uint32_t                                                  seed_ = 0;
    std::unordered_map<int64_t, std::vector<GrassInstance>>   cache_; // Schlüssel: Stück-Koordinaten
    std::vector<int64_t>                                      shown_; // Stücke in data_, sortiert
    GrassData                                                 data_;
};
