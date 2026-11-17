#include "world/Trees.h"

#include <algorithm>
#include <cmath>

#include "world/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {

constexpr float kForestHalfSize = 190.0f; // Kern: Bäume von -190 bis +190 m wie seit jeher (Tests kennen sie)
constexpr float kValleyHalfSize = 1240.0f; // im ganzen Tal (feines Gelände-Gitter) bis ±1240 m
constexpr float kCellSize = 7.0f;         // pro Zelle höchstens ein Baum
constexpr float kSpawnClearRadius = 12.0f;
constexpr float kTreeLine = 380.0f;       // m: darüber wachsen keine (gezeichneten) Bäume mehr
constexpr float kMaxSlopeNormalY = 0.82f; // steilere Hänge (über ~35°) bleiben frei

} // namespace

Tree makeTree(const Terrain& terrain, TreeType type, float x, float z, float scale, float rotation, float variant) {
    Tree t;
    t.type = type;
    t.x = x;
    t.z = z;
    t.y = terrain.heightAt(x, z) - 0.1f;
    t.scale = scale;
    t.rotation = rotation;
    const bool conifer = type == TreeType::Conifer;
    t.trunkRadius = (conifer ? 0.22f : 0.28f) * scale; // grob; World::fitTrunks nimmt den Stamm des Modells
    t.trunkX = x;
    t.trunkZ = z;
    t.crownRadius = (conifer ? 2.8f : 3.8f) * scale;
    t.variant = variant;
    return t;
}

namespace {
// Wald je Stufe (WorldSettings::trees): Rauschschwellen für Waldstücke (darunter Lichtung), Dichte darin, Einzelbäume
struct ForestDensity {
    float clearing, forest, fill, scattered;
    float chance(float density) const { return smoothstep(clearing, forest, density) * fill + scattered; }
};
constexpr ForestDensity kForestDensity[] = {
    {0.50f, 0.68f, 0.55f, 0.02f}, // licht
    {0.42f, 0.62f, 0.75f, 0.04f}, // normal (bisherige Welt)
    {0.36f, 0.56f, 0.85f, 0.06f}, // dicht
    {0.30f, 0.50f, 0.92f, 0.08f}, // Urwald
};
} // namespace

std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, int density) {
    const ForestDensity& forest = kForestDensity[std::clamp(density, 0, 3)];
    Random rng(seed);
    const Pond& pond = terrain.pond();
    const int cellsPerSide = (int)(2.0f * kForestHalfSize / kCellSize);

    std::vector<Tree> trees;
    for (int cz = 0; cz < cellsPerSide; ++cz) {
        for (int cx = 0; cx < cellsPerSide; ++cx) {
            float x = -kForestHalfSize + (cx + rng.uniform()) * kCellSize;
            float z = -kForestHalfSize + (cz + rng.uniform()) * kCellSize;
            float roll = rng.uniform();

            // Waldstücke und Lichtungen über großflächiges Rauschen
            float chance = forest.chance(fbm(x * 0.01f, z * 0.01f, 3, seed + 100));
            if (roll > chance) continue;
            if (x * x + z * z < kSpawnClearRadius * kSpawnClearRadius) continue;
            if (pond.distanceTo(x, z) < pond.maxRadius() + 5.0f) continue;

            const TreeType type =
                valueNoise(x * 0.02f, z * 0.02f, seed + 200) > 0.5f ? TreeType::Conifer : TreeType::Broadleaf;
            const float scale = rng.range(0.8f, 1.35f);
            const float rotation = rng.range(0.0f, 2.0f * kPi);
            // eigener Hash statt rng: die Verteilung oben bleibt so unverändert
            const float variant = hashToUnit((int32_t)std::floor(x * 16.0f), (int32_t)std::floor(z * 16.0f), seed + 300);
            trees.push_back(makeTree(terrain, type, x, z, scale, rotation, variant));
        }
    }

    // Übriges Tal: dieselben Regeln, aber jede Zelle mit eigenem Zufall (aus ihren Koordinaten) – der Kern oben
    // bleibt so unverändert. Dazu Baumgrenze und keine Bäume an Steilhängen.
    const int valleyCells = (int)(2.0f * kValleyHalfSize / kCellSize);
    for (int cz = 0; cz < valleyCells; ++cz) {
        for (int cx = 0; cx < valleyCells; ++cx) {
            const float cellX = -kValleyHalfSize + (float)cx * kCellSize, cellZ = -kValleyHalfSize + (float)cz * kCellSize;
            if (cellX >= -kForestHalfSize - kCellSize && cellX < kForestHalfSize && cellZ >= -kForestHalfSize - kCellSize &&
                cellZ < kForestHalfSize)
                continue; // Kern (oben)
            Random cell(((uint64_t)(uint32_t)cx << 32 | (uint32_t)cz) ^ ((uint64_t)seed << 20) ^ 0x7EE5u);
            const float x = cellX + cell.uniform() * kCellSize, z = cellZ + cell.uniform() * kCellSize;
            if (std::abs(x) < kForestHalfSize && std::abs(z) < kForestHalfSize) continue; // gehört zum Kern
            const float chance = forest.chance(fbm(x * 0.01f, z * 0.01f, 3, seed + 100));
            if (cell.uniform() > chance) continue;
            if (terrain.heightAt(x, z) > kTreeLine || terrain.normalAt(x, z, 2.0f).y < kMaxSlopeNormalY) continue;
            if (!terrain.water().empty() && terrain.water().shoreDistance(x, z) < 4.0f) continue; // Seen, Flüsse
            const TreeType type =
                valueNoise(x * 0.02f, z * 0.02f, seed + 200) > 0.5f ? TreeType::Conifer : TreeType::Broadleaf;
            const float scale = cell.range(0.8f, 1.35f);
            const float rotation = cell.range(0.0f, 2.0f * kPi);
            const float variant = hashToUnit((int32_t)std::floor(x * 16.0f), (int32_t)std::floor(z * 16.0f), seed + 300);
            trees.push_back(makeTree(terrain, type, x, z, scale, rotation, variant));
        }
    }
    // Baum-Nummern sind im Netz uint16 (kMaxForestTrees): sehr dichter Wald (Urwald) kann mehr ergeben. Dann gleichmäßig
    // übers Tal ausdünnen (nach einem Hash des Orts), statt die Liste abzuschneiden – sonst bliebe ein Rand kahl.
    // Der Kern bleibt unberührt. Unter der Grenze (alle Standardwelten) ändert sich nichts.
    constexpr size_t kMaxTrees = 65000;
    if (trees.size() > kMaxTrees) {
        const size_t core = (size_t)std::ranges::count_if(trees, [](const Tree& t) {
            return std::abs(t.x) < kForestHalfSize && std::abs(t.z) < kForestHalfSize;
        });
        auto rank = [&](const Tree& t) {
            return hashToUnit((int32_t)std::floor(t.x * 8.0f), (int32_t)std::floor(t.z * 8.0f), seed + 400);
        };
        std::vector<float> ranks;
        for (size_t i = core; i < trees.size(); ++i) ranks.push_back(rank(trees[i]));
        std::vector<float> sorted = ranks;
        const size_t keep = kMaxTrees - core;
        std::ranges::nth_element(sorted, sorted.begin() + (long)keep);
        const float limit = sorted[keep]; // alles darunter bleibt
        std::vector<Tree> kept(trees.begin(), trees.begin() + (long)core);
        for (size_t i = core; i < trees.size() && kept.size() < kMaxTrees; ++i)
            if (ranks[i - core] < limit) kept.push_back(trees[i]);
        trees = std::move(kept);
    }
    return trees;
}

std::vector<Tree> placeTestTrees(const Terrain& terrain) {
    // Positionen in m, Teich: Mitte (4, -32), Radius ~13 m (Südufer bei z = -19). Varianten wählen die Art
    // (siehe treeHeight): Laubbaum < 0,3 Birke, sonst Eiche; Nadelbaum < 0,35 Kiefer, sonst Fichte.
    struct Spot {
        TreeType type;
        float    x, z, scale, variant;
        float    sink = 0; // m tiefer in den Boden: Krone hängt in Augenhöhe (Spiegelungstests)
    };
    constexpr TreeType B = TreeType::Broadleaf, C = TreeType::Conifer;
    static constexpr Spot kSpots[] = {
        {B, 6.5f, -12.5f, 1.3f, 0.6f, 3.5f}, // Vordergrund: Eiche zwischen Kamerapunkt (4, -9) und Teich, Krone in
                                             // Augenhöhe; endet kurz vor dem Ufer, darf sich also nicht spiegeln
        {B, -9.5f, -30.0f, 1.2f, 0.7f, 2.5f}, // Westufer: Eiche, Krone tief über dem Wasser – muss sich spiegeln
        {B, -1.5f, -16.0f, 0.3f, 0.6f}, // Südufer: Bäumchen auf der Sichtlinie vom Blattpunkt
                                        // (--pos -2 -13 --view 9 -4) zur Fichte – verdeckt sie teils im Bild,
                                        // dort findet SSR nichts (Spiegelung kommt dann aus der Reflection Probe)
        {C, 4.0f, -51.0f, 1.2f, 0.8f},  // Nordufer, gegenüber dem Kamerapunkt: Fichte
        {B, -6.0f, -49.0f, 1.1f, 0.1f}, // Nordufer: Birke (hell, gut in der Spiegelung zu erkennen)
        {B, 14.0f, -50.0f, 1.2f, 0.6f}, // Nordufer: Eiche
        {C, -14.0f, -42.0f, 1.0f, 0.2f}, // Nordwesten: Kiefer
        {C, 22.0f, -42.0f, 1.1f, 0.8f}, // Nordosten: Fichte
        // Bäume fällen Bäume (--pos 28.8 5 --view 90 5 --chop): die große Fichte fällt nach Osten auf zwei kleine
        // Kiefern (fallen mit), daneben (--pos 28.8 16 --view 90 5) lehnt eine Birke nach 2,5 m an einer dicken Eiche
        {C, 30.0f, 5.0f, 1.25f, 0.8f},
        {C, 37.0f, 5.3f, 0.75f, 0.2f},
        {C, 42.0f, 4.6f, 0.7f, 0.25f},
        {B, 30.0f, 16.0f, 0.9f, 0.15f},
        {B, 32.5f, 16.2f, 1.4f, 0.6f},
    };
    std::vector<Tree> trees;
    for (const Spot& s : kSpots) {
        trees.push_back(makeTree(terrain, s.type, s.x, s.z, s.scale, 0.0f, s.variant));
        trees.back().y -= s.sink;
    }
    return trees;
}

float treeHeight(const Tree& tree) {
    // Mittlere Modellhöhe je Art bei Größe 1; die Arten werden wie in TreeModels.cpp (modelFor) gewählt:
    // Laubbäume unter Variante 0,3 sind Birken, sonst Eichen; Nadelbäume unter 0,35 Kiefern, sonst Fichten
    float height;
    if (tree.type == TreeType::Broadleaf) height = tree.variant < 0.3f ? 13.5f : 8.5f;
    else height = tree.variant < 0.35f ? 17.0f : 13.9f;
    return height * tree.scale;
}
