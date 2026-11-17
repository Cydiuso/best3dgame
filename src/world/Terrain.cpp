#include "world/Terrain.h"
#include "world/Grass.h"

#include <algorithm>
#include <cmath>
#include <thread>

#include "core/Log.h"
#include "math/Noise.h"
#include "renderer/TerrainData.h"

namespace {
constexpr float kPondDepth = 1.1f;      // Tiefe der Mulde unter dem Umland
constexpr float kWaterBelowGround = 0.35f; // Wasserspiegel liegt so weit unter dem Umland
} // namespace

// ---------------------------------------------------------------------------
// Pond
// ---------------------------------------------------------------------------
float Pond::radiusAt(float angle) const {
    return radius * (1.0f + 0.15f * std::sin(3.0f * angle + 1.0f) + 0.07f * std::sin(5.0f * angle + 2.5f));
}

float Pond::distanceTo(float x, float z) const { return std::hypot(x - centerX, z - centerZ); }

// ---------------------------------------------------------------------------
// Terrain
// ---------------------------------------------------------------------------
Terrain::Terrain(uint32_t seed, const WorldSettings& settings)
    : seed_(seed),
      heightmap_(seed, kMountainScale[settings.mountains % WorldSettings::kLevels], settings.valleyMountains) {
    // Teich etwas vor dem Startpunkt (Spieler schaut anfangs nach -Z)
    pond_.radius = 13.0f;
    pond_.centerX = 4.0f;
    pond_.centerZ = -32.0f;
    pondGround_ = baseHeight(pond_.centerX, pond_.centerZ);
    pond_.waterLevel = pondGround_ - kWaterBelowGround;
    // Seen und Flüsse nach den Welteinstellungen, aus dem Gelände ohne Gewässer (Hügel und Berge)
    water_.build(seed, settings, kDetailHalfSize - 40.0f,
                 [this](float x, float z) { return baseHeight(x, z) + heightmap_.heightAt(x, z); });
}

Terrain::Terrain(uint32_t seed, std::shared_ptr<const HeightGrid> grid)
    : seed_(seed), custom_(std::move(grid)), heightmap_(seed, 0.0f, 0) {
    // Kein Teich: weit draußen und tief unten (alle Abfragen nach ihm gehen ins Leere)
    pond_.radius = 0.0f;
    pond_.centerX = pond_.centerZ = 1.0e7f;
    pond_.waterLevel = pondGround_ = -1.0e6f;
}

float Terrain::waterLevelAt(float x, float z) const {
    if (pond_.distanceTo(x, z) < pond_.maxRadius() + 2.0f) return pond_.waterLevel;
    return water_.empty() ? WaterSystem::kNoWater : water_.levelAt(x, z);
}

float Terrain::shoreDistance(float x, float z) const {
    const float dx = x - pond_.centerX, dz = z - pond_.centerZ;
    const float pond = std::sqrt(dx * dx + dz * dz) - pond_.radiusAt(std::atan2(dz, dx));
    return water_.empty() ? pond : std::min(pond, water_.shoreDistance(x, z));
}

float Terrain::baseHeight(float x, float z) const {
    // Sanfte Hügel (~125 m Wellenlänge) plus kleinere Wellen
    float hills = fbm(x * 0.008f, z * 0.008f, 3, seed_);
    float bumps = valueNoise(x * 0.03f, z * 0.03f, seed_ + 10);
    return (hills - 0.5f) * 14.0f + (bumps - 0.5f) * 2.0f;
}

float Terrain::heightAt(float x, float z) const {
    if (custom_) return custom_->sample(x, z);
    float h = baseHeight(x, z) + heightmap_.heightAt(x, z); // im Kern trägt die Heightmap 0 bei

    float dx = x - pond_.centerX, dz = z - pond_.centerZ;
    float d = std::sqrt(dx * dx + dz * dz);
    if (d > pond_.maxRadius() + 16.0f) return water_.empty() ? h : water_.carve(x, z, h);

    // Umgebung des Teichs einebnen, dann die Mulde ausheben
    float r = pond_.radiusAt(std::atan2(dz, dx));
    h = std::lerp(h, pondGround_, smoothstep(r + 14.0f, r + 3.0f, d));
    h -= kPondDepth * (1.0f - smoothstep(r * 0.25f, r + 1.5f, d));
    return h;
}

Vec3 Terrain::normalAt(float x, float z, float eps) const {
    float hl = heightAt(x - eps, z), hr = heightAt(x + eps, z);
    float hd = heightAt(x, z - eps), hu = heightAt(x, z + eps);
    return normalize(Vec3{hl - hr, 2.0f * eps, hd - hu});
}

namespace {

// Zeilen 0..rows-1 auf alle Kerne verteilt (Ergebnis unabhängig davon, wer welche Zeile rechnet)
template <typename RowFn>
void forRowsParallel(int rows, const RowFn& row) {
    const int threads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&row, rows, t, threads] {
            for (int iz = t; iz < rows; iz += threads) row(iz);
        });
    for (std::thread& t : pool) t.join();
}

// Normale je Gitterpunkt aus den Nachbarhöhen (Ableitung über zwei Abstände), gepackt wie in TerrainData
std::vector<uint32_t> gridNormals(const std::vector<float>& heights, int side, float spacing) {
    std::vector<uint32_t> normals(heights.size());
    auto at = [&](int x, int z) {
        return heights[(size_t)std::clamp(z, 0, side - 1) * side + std::clamp(x, 0, side - 1)];
    };
    auto snorm = [](float v) { return (uint32_t)(uint16_t)(int16_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
    forRowsParallel(side, [&](int iz) {
        for (int ix = 0; ix < side; ++ix) {
            const Vec3 n = normalize(Vec3{at(ix - 1, iz) - at(ix + 1, iz), 2.0f * spacing, at(ix, iz - 1) - at(ix, iz + 1)});
            normals[(size_t)iz * side + ix] = snorm(n.x) | (snorm(n.z) << 16);
        }
    });
    return normals;
}

// Mulde oder Grat je Gitterpunkt: wie weit die Umgebung (Ringe in 2 und 6 Punkten Abstand) im Mittel höher liegt.
// Mulden sammeln im Shader Geröll, Gras und Schnee und liegen dunkler, Grate sind felsig und hell – das gliedert
// die Hänge auch dort, wo feine Muster längst zu klein sind. Gepackt wie TerrainData::coarseCavity.
std::vector<uint32_t> gridCavity(const std::vector<float>& heights, int side) {
    std::vector<uint32_t> packed((heights.size() + 3) / 4, 0);
    auto at = [&](int x, int z) {
        return heights[(size_t)std::clamp(z, 0, side - 1) * side + std::clamp(x, 0, side - 1)];
    };
    auto ring = [&](int x, int z, int r) {
        return (at(x - r, z) + at(x + r, z) + at(x, z - r) + at(x, z + r) + at(x - r, z - r) + at(x + r, z + r) +
                at(x - r, z + r) + at(x + r, z - r)) * 0.125f;
    };
    std::vector<uint8_t> bytes(heights.size());
    forRowsParallel(side, [&](int iz) {
        for (int ix = 0; ix < side; ++ix) {
            const float h = at(ix, iz);
            const float cavity = (ring(ix, iz, 2) - h) * 1.0f + (ring(ix, iz, 6) - h) * 0.4f; // m
            bytes[(size_t)iz * side + ix] = (uint8_t)std::clamp(128.0f + cavity * 4.0f, 0.0f, 255.0f);
        }
    });
    for (size_t i = 0; i < bytes.size(); ++i) packed[i / 4] |= (uint32_t)bytes[i] << (8 * (i % 4));
    return packed;
}

} // namespace

TerrainData Terrain::buildRenderData(const OcclusionMap& occlusion) const {
    TerrainData data;
    data.detailStride = (int)(2.0f * kDetailHalfSize / kDetailSpacing) + 1;
    if (occlusion.stride() != data.detailStride) fatal("OcclusionMap passt nicht zum feinen Gelaende-Gitter.");
    const int stride = data.detailStride;
    data.detailHeights.resize((size_t)stride * stride);
    data.detailInfo.resize((size_t)stride * stride);
    forRowsParallel(stride, [&](int iz) {
        for (int ix = 0; ix < stride; ++ix) {
            const float x = -kDetailHalfSize + (float)ix * kDetailSpacing, z = -kDetailHalfSize + (float)iz * kDetailSpacing;
            const float h = heightAt(x, z);
            // Uferschlamm: schmaler Streifen knapp über und unter dem Wasserspiegel
            // (das eingeebnete Umland liegt kWaterBelowGround höher und bleibt Gras)
            float shore = 0.0f;
            // Nur nahe der Uferlinie: liegt der Teich auf einer Kuppe, fällt das Umland außen unter den Wasserspiegel –
            // das ist trockener Hang, kein Ufer
            if (pond_.distanceTo(x, z) < pond_.maxRadius() + 8.0f)
                shore = smoothstep(pond_.waterLevel + 0.28f, pond_.waterLevel + 0.02f, h) *
                        (1.0f - smoothstep(1.5f, 3.5f, shoreDistance(x, z)));
            else if (!water_.empty()) // Seen und Flüsse ebenso
                if (const float level = water_.levelAt(x, z); level != WaterSystem::kNoWater)
                    shore = smoothstep(level + 0.28f, level + 0.02f, h);
            const size_t i = (size_t)iz * stride + ix;
            data.detailHeights[i] = h;
            const float shade = occlusion.at(ix, iz);
            const GrassMask grass = grassMask(x, z, shade, seed_); // dieselbe Maske wie beim Gras (world/Grass.h)
            data.detailInfo[i] = (uint32_t)(shade * 255.0f + 0.5f) | ((uint32_t)(shore * 255.0f + 0.5f) << 8) |
                                 ((uint32_t)(grass.open * 255.0f + 0.5f) << 16) |
                                 ((uint32_t)(grass.light * 255.0f + 0.5f) << 24);
        }
    });
    data.detailNormals = gridNormals(data.detailHeights, stride, kDetailSpacing);

    // Grobes Gitter: die volle Höhe an den Punkten der Heightmap (auch die kleinen Hügel, damit beide Gitter am
    // Rand des feinen zusammenpassen)
    const int cells = Heightmap::kCells;
    data.coarseCells = cells;
    data.coarseHeights.resize((size_t)cells * cells);
    forRowsParallel(cells, [&](int iz) {
        for (int ix = 0; ix < cells; ++ix)
            data.coarseHeights[(size_t)iz * cells + ix] =
                heightAt(-kHalfSize + (float)ix * Heightmap::kSpacing, -kHalfSize + (float)iz * Heightmap::kSpacing);
    });
    data.coarseNormals = gridNormals(data.coarseHeights, cells, Heightmap::kSpacing);
    data.coarseCavity = gridCavity(data.coarseHeights, cells);
    return data;
}

MeshData Terrain::buildShadowMesh() const {
    // 5 m Raster über das feine Gebiet: genug für Schatten von Hügeln (Bäume und Figuren haben eigene Geometrie)
    constexpr float kStep = 5.0f;
    const int cells = (int)(2.0f * kDetailHalfSize / kStep);
    const int stride = cells + 1;
    MeshData mesh;
    mesh.vertices.resize((size_t)stride * stride);
    for (int iz = 0; iz < stride; ++iz)
        for (int ix = 0; ix < stride; ++ix) {
            const float x = -kDetailHalfSize + (float)ix * kStep, z = -kDetailHalfSize + (float)iz * kStep;
            mesh.vertices[(size_t)iz * stride + ix] = {.position = {x, heightAt(x, z), z}, .normal = {0, 1, 0}};
        }
    mesh.indices.reserve((size_t)cells * cells * 6);
    for (int iz = 0; iz < cells; ++iz)
        for (int ix = 0; ix < cells; ++ix) {
            uint32_t i00 = (uint32_t)(iz * stride + ix);
            uint32_t i10 = i00 + 1;
            uint32_t i01 = i00 + (uint32_t)stride;
            uint32_t i11 = i01 + 1;
            mesh.indices.insert(mesh.indices.end(), {i00, i01, i10, i10, i01, i11});
        }
    return mesh;
}

static_assert(kMinBedHalf > Terrain::kDetailSpacing, "Bachbett muss breiter sein als das Gelände-Raster");

MeshData Terrain::buildWaterfallMesh() const {
    MeshData mesh;
    constexpr float kGravity = 9.81f; // m/s²
    for (const Waterfall& f : water_.waterfalls()) {
        const Vec3 dir{f.dirX, 0.0f, f.dirZ}, across{-f.dirZ, 0.0f, f.dirX};
        const float height = f.top - f.bottom;
        // Wurf über die Kante: Tempo dort (m/s) und Fallzeit bis zum Spiegel (s); der Vorhang endet 0,3 m darunter
        const float v0 = 0.9f + f.width * 0.08f;
        const float fallTime = std::sqrt(2.0f * (height + 0.3f) / kGravity);
        const int rows = std::clamp((int)(height / 0.5f), 12, 40);
        const int columns = std::clamp((int)(f.width / 0.3f), 4, 12);
        for (int layer = 0; layer < 2; ++layer) {
            // Zweite Schicht etwas davor und schmaler: Tiefe im Vorhang (wie die Wasserfälle in RiME)
            const float ahead = 0.12f * (float)layer, narrow = 1.0f - 0.15f * (float)layer;
            const uint32_t base = (uint32_t)mesh.vertices.size();
            for (int row = 0; row <= rows; ++row) {
                const float tau = fallTime * (float)row / (float)rows;
                const float drop = 0.5f * kGravity * tau * tau; // gefallene Strecke (m)
                // Kante etwas hinter der Wand, über den Steinen dort; der Vorhang löst sich nach vorn
                const Vec3 center = Vec3{f.x, f.top + 0.15f - drop, f.z} + dir * (v0 * tau - 0.3f + ahead);
                // Tangente der Bahn und Normale (zeigt nach vorn, aus der Wand heraus)
                const Vec3 tangent = normalize(dir * v0 - Vec3{0.0f, kGravity * tau, 0.0f});
                Vec3 normal = normalize(cross(tangent, across));
                if (dot(normal, dir) < 0.0f) normal = normal * -1.0f;
                const float halfWidth = f.width * 0.5f * narrow * (1.0f + 0.35f * (float)row / (float)rows); // fächert auf
                for (int c = 0; c <= columns; ++c) {
                    const float u = -1.0f + 2.0f * (float)c / (float)columns;
                    mesh.vertices.push_back({.position = center + across * (u * halfWidth),
                                             .normal = normal,
                                             .color = {drop, u, layer == 0 ? height : -height}});
                }
            }
            for (int row = 0; row < rows; ++row)
                for (int c = 0; c < columns; ++c) {
                    const uint32_t a = base + (uint32_t)(row * (columns + 1) + c), b = a + 1;
                    const uint32_t d = a + (uint32_t)(columns + 1), e = d + 1;
                    mesh.indices.insert(mesh.indices.end(), {a, d, b, b, d, e});
                }
        }
    }
    return mesh;
}

MeshData Terrain::buildWaterMesh(std::vector<WaterSurface>& surfaces) const {
    // Je Gewässer ein Gitter auf Höhe des Spiegels; water.vert hebt und senkt es mit den Windwellen. Es ragt etwas
    // unter das Ufer, das Gelände verdeckt den Rest (auch dort, wo ein Wellenberg kurz übers Ufer schwappt).
    // Farbe: r = Wassertiefe in m (unter dem Ufer negativ: dort blendet water.frag das Wasser weich aus),
    // gb = Ort relativ zur Mitte des Gewässers (Phasen der Wellen; Flüsse: relativ zu dem, worin sie münden).
    // Normale: xz = Strömung (m/s, nur Flüsse), y = 1 sichtbar (1..2: dazu Unruhe in Biegungen/an Gefälle), 0 = verwerfen
    // (Flussende unter der Seefläche). extra4: Flusskoordinaten (siehe unten), sonst 0.
    MeshData mesh;
    surfaces.clear();
    if (custom_) return mesh; // eigene Karte: noch ohne Wasser
    auto sphereOf = [&](size_t firstVertex, float level, bool flat) {
        if (mesh.vertices.size() == firstVertex) return;
        Vec3 lo = mesh.vertices[firstVertex].position, hi = lo;
        for (size_t i = firstVertex; i < mesh.vertices.size(); ++i) {
            const Vec3& p = mesh.vertices[i].position;
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        WaterSurface s{.center = (lo + hi) * 0.5f, .radius = 0, .level = level, .flat = flat};
        for (size_t i = firstVertex; i < mesh.vertices.size(); ++i)
            s.radius = std::max(s.radius, length(mesh.vertices[i].position - s.center));
        s.radius += 0.5f; // Wellen ragen etwas über die Fläche
        surfaces.push_back(s);
    };

    // Ebene Fläche (Teich, See) als Gitter um (cx, cz); inside sagt, welche Zellen Wasser sind
    auto addGrid = [&](float cx, float cz, float extent, float spacing, float level, auto&& inside) {
        const size_t first = mesh.vertices.size();
        const int n = (int)std::ceil(2.0f * extent / spacing) + 1;
        const float x0 = cx - extent, z0 = cz - extent;
        std::vector<int32_t> index((size_t)n * (size_t)n, -1);
        auto vertex = [&](int ix, int iz) {
            int32_t& id = index[(size_t)iz * (size_t)n + (size_t)ix];
            if (id < 0) {
                const float x = x0 + (float)ix * spacing, z = z0 + (float)iz * spacing;
                const float depth = std::clamp(level - heightAt(x, z), -1.0f, 8.0f);
                id = (int32_t)mesh.vertices.size();
                mesh.vertices.push_back({.position = {x, level, z}, .normal = {0, 1, 0}, .color = {depth, x - cx, z - cz}});
                // Topf unter einem Wasserfall: um den Aufprall herum Weißwasser, das nach außen zieht (Flusskoordinaten:
                // entlang = Abstand vom Aufprall, quer = Winkel; Strömung radial)
                mesh.extra4.resize(mesh.vertices.size() * 4, 0.0f);
                for (const Waterfall& f : water_.waterfalls()) {
                    const float hitX = f.x + f.dirX * 1.6f, hitZ = f.z + f.dirZ * 1.6f;
                    const float dx = x - hitX, dz = z - hitZ, d = std::hypot(dx, dz);
                    if (d > 7.0f || std::abs(level - f.bottom) > 0.05f) continue;
                    const float speed = 0.9f * smoothstep(7.0f, 1.0f, d);
                    const float out = std::max(d, 0.3f);
                    mesh.vertices.back().normal = {dx / out * speed, 1.0f, dz / out * speed};
                    float* e = &mesh.extra4[mesh.extra4.size() - 4];
                    e[0] = d;
                    e[1] = std::atan2(dz * f.dirX - dx * f.dirZ, dx * f.dirX + dz * f.dirZ) * 2.0f; // Naht zur Wand hin
                    e[2] = speed;
                    e[3] = smoothstep(6.0f, 0.8f, d);
                }
            }
            return (uint32_t)id;
        };
        for (int iz = 0; iz + 1 < n; ++iz)
            for (int ix = 0; ix + 1 < n; ++ix) {
                const float x = x0 + ((float)ix + 0.5f) * spacing, z = z0 + ((float)iz + 0.5f) * spacing;
                if (!inside(x, z)) continue;
                const uint32_t a = vertex(ix, iz), b = vertex(ix + 1, iz);
                const uint32_t c = vertex(ix, iz + 1), d = vertex(ix + 1, iz + 1);
                mesh.indices.insert(mesh.indices.end(), {a, c, b, b, c, d});
            }
        sphereOf(first, level, true);
    };

    // Teich: feines Gitter (0,2 m, etwa 40 000 Dreiecke) – er liegt am Start und wird von nah gesehen
    addGrid(pond_.centerX, pond_.centerZ, pond_.maxRadius() + 2.5f, 0.2f, pond_.waterLevel, [&](float x, float z) {
        const float dx = x - pond_.centerX, dz = z - pond_.centerZ;
        return std::sqrt(dx * dx + dz * dz) <= pond_.radiusAt(std::atan2(dz, dx)) + 2.0f;
    });
    // Seen: gröber, je größer desto gröber (1-3 m; ein großer See ~70 000 Dreiecke) – die feinen Wellen zeigt
    // ohnehin water.frag
    for (const Lake& lake : water_.lakes())
        addGrid(lake.x, lake.z, lake.maxRadius() + 4.5f, std::clamp(lake.radius / 50.0f, 1.0f, 3.0f), lake.level,
                [&](float x, float z) {
                    const float dx = x - lake.x, dz = z - lake.z;
                    // 4 m über die Uferlinie: reicht sicher über die Stelle, ab der ein mündender Fluss verworfen wird
                    // (dort sonst ein Spalt ohne Wasser); das Gelände verdeckt den Rest. Quelltopf: nur 1 m – sein
                    // Abfluss fällt oft gleich steil ab, die Fläche stünde sonst über dessen Rinne
                    return std::sqrt(dx * dx + dz * dz) <= lake.radiusAt(std::atan2(dz, dx)) + (lake.source ? 1.0f : 4.0f);
                });

    // Flüsse: Band entlang des Laufs, Querschnitt etwas breiter als das Wasser (reicht unter die Böschung); der Spiegel
    // fällt von Knoten zu Knoten. Wo der Fluss in einen anderen mündet, endet das Band (sonst lägen zwei Wasserflächen
    // übereinander). In einen See läuft es hinein und wird dort im Shader verworfen (siehe unten).
    //
    // Flow-Map entlang des Flusses: jeder Vertex bekommt im zweiten Strom (extra4) Flusskoordinaten – Strecke entlang
    // des Laufs (m), Lage quer zur Mitte (m), Tempo (m/s) und Weißwasser (0..1). water.frag legt darin längs gestreckte,
    // mit der Strömung treibende Muster an (zwei Phasen), so folgt die sichtbare Bewegung jeder Biegung. Das Tempo
    // ist in der Mitte am größten und fällt zum Ufer ab; normal.y trägt die Unruhe (Biegungen, Gefälle).
    for (size_t r = 0; r < water_.rivers().size(); ++r) {
        const River& river = water_.rivers()[r];
        const std::vector<RiverNode>& nodes = river.nodes;
        if (nodes.size() < 2) continue;
        const size_t first = mesh.vertices.size();
        float highest = -1.0e9f;
        // Richtung je Knoten (Mittel der angrenzenden Strecken): so schließen die Querschnitte ohne Lücke aneinander
        auto directionAt = [&](size_t i) {
            const RiverNode& a = nodes[i > 0 ? i - 1 : 0];
            const RiverNode& b = nodes[std::min(i + 1, nodes.size() - 1)];
            const float dx = b.x - a.x, dz = b.z - a.z, len = std::max(std::hypot(dx, dz), 1e-3f);
            return Vec3{dx / len, 0.0f, dz / len};
        };
        const int columns = std::max(3, (int)std::ceil((nodes.back().width + 3.0f) / std::max(0.5f, nodes.back().width / 6.0f)));
        // Je Knoten: Gefälle (m/m) und Krümmung (rad/m), jeweils das Größere der angrenzenden Strecken. Steile Stellen
        // sind Stromschnellen – dort schäumt das Wasser (sonst sähe man durch die dünne, schräge Schicht fast ungetrübt
        // auf den Grund); in Biegungen und an Gefälle wird die Oberfläche unruhiger
        std::vector<float> slope(nodes.size(), 0.0f), bend(nodes.size(), 0.0f);
        for (size_t i = 0; i + 1 < nodes.size(); ++i) {
            const float len = std::max(0.5f, std::hypot(nodes[i + 1].x - nodes[i].x, nodes[i + 1].z - nodes[i].z));
            const float sl = (nodes[i].level - nodes[i + 1].level) / len;
            const Vec3 da = directionAt(i), db = directionAt(i + 1);
            const float turn = std::acos(std::clamp(da.x * db.x + da.z * db.z, -1.0f, 1.0f)) / len;
            for (size_t k : {i, i + 1}) {
                slope[k] = std::max(slope[k], sl);
                bend[k] = std::max(bend[k], turn);
            }
        }
        float along = 0; // m entlang der Mitte
        // Zufluss (endet im Wasser eines anderen Flusses): Weißwasser läuft auf den letzten 8 m aus, sonst endete es als
        // gerade Kante im anderen Fluss
        float length = 0;
        for (size_t i = 0; i + 1 < nodes.size(); ++i) length += std::hypot(nodes[i + 1].x - nodes[i].x, nodes[i + 1].z - nodes[i].z);
        const bool tributary = water_.insideOtherWater(nodes.back().x, nodes.back().z, &river, false, 0.0f);
        int previousRow = -1; // erster Index der letzten Reihe, -1 = keine (Lücke)
        for (size_t i = 0; i + 1 < nodes.size(); ++i) {
            const RiverNode &a = nodes[i], &b = nodes[i + 1];
            const Vec3 da = directionAt(i), db = directionAt(i + 1);
            const float segment = std::hypot(b.x - a.x, b.z - a.z);
            const int steps = std::max(1, (int)std::ceil(segment / 2.0f));
            for (int s = (i == 0 ? 0 : 1); s <= steps; ++s) {
                const float t = (float)s / (float)steps;
                if (s > 0) along += segment / (float)steps;
                const float cx = a.x + (b.x - a.x) * t, cz = a.z + (b.z - a.z) * t;
                const float level = a.level + (b.level - a.level) * t, width = a.width + (b.width - a.width) * t;
                Vec3 dir = normalize(da * (1.0f - t) + db * t);
                const float half = bedHalfWidth(width) + 1.5f; // über das Bett hinaus (reicht unter die Böschung)
                // Tief im See: hier kein eigenes Wasser. Am Seeufer und in einem anderen Fluss bleibt die Reihe und wird je
                // Punkt verworfen (sonst fehlte bei schräg mündendem Fluss ein Keil Wasser zwischen den Flächen)
                float centerLake = 0;
                if (water_.lakeShore(cx, cz, centerLake) < -(half + 3.0f)) {
                    previousRow = -1;
                    continue;
                }
                const float sl = slope[i] + (slope[i + 1] - slope[i]) * t, bn = bend[i] + (bend[i + 1] - bend[i]) * t;
                const float rapid = smoothstep(0.03f, 0.12f, sl);
                const float unrest = std::max(smoothstep(0.004f, 0.03f, bn), smoothstep(0.01f, 0.05f, sl));
                // Tempo: größere Flüsse und stärkeres Gefälle fließen schneller (m/s)
                const float speed = std::clamp(0.5f + width * 0.03f + sl * 25.0f, 0.5f, 3.0f);
                const int row = (int)mesh.vertices.size();
                for (int c = 0; c <= columns; ++c) {
                    const float u = -half + 2.0f * half * (float)c / (float)columns;
                    const float x = cx - dir.z * u, z = cz + dir.x * u;
                    // Mitte schnell, zum Ufer langsamer (künstlerisch, keine Simulation)
                    const float centre = std::clamp(1.0f - std::abs(u) / bedHalfWidth(width), 0.0f, 1.0f);
                    float y = level, flow = speed * (0.2f + 0.8f * smoothstep(0.0f, 1.0f, centre));
                    // Mündung in einen See (wie die Übergangsmaterialien im Water-Plugin der Unreal Engine): der Spiegel
                    // liegt dort schon in den Flussdaten auf Seehöhe (WaterSystem::build), hier kommt die Strömung zur
                    // Ruhe. Wo die Seefläche liegt, ist das Band genau wie der See (Höhe, Strömung 0, Wellenphasen) und
                    // wird im Shader verworfen (normal.y = 0): Wasser schreibt keine Tiefe, zwei Flächen übereinander
                    // ergäben sonst Kanten
                    float keep = 1.0f + unrest, foam = rapid;
                    if (tributary) foam *= smoothstep(0.0f, 8.0f, length - along);
                    float lakeLevel = 0;
                    const float shore = water_.lakeShore(x, z, lakeLevel);
                    // Der eigene Quelltopf: der Fluss fließt hinaus, nicht hinein – nur im Topf selbst verwerfen
                    const bool ownSource = river.sourceRadius > 0.0f && std::abs(lakeLevel - nodes.front().level) < 0.05f;
                    if (ownSource && shore < -1.5f) keep = 0.0f;
                    if (shore < WaterSystem::kMouthCalm && !ownSource) {
                        const float calm = smoothstep(0.0f, WaterSystem::kMouthCalm, shore);
                        flow *= calm;
                        foam *= calm;
                        keep = 1.0f + unrest * calm;
                        if (shore < 5.0f) y = lakeLevel;
                        if (shore < -1.5f) keep = 0.0f; // Seefläche reicht bis +4 m: dazwischen überlappen beide gleich
                    }
                    // Im Wasser des Flusses, in den er mündet: dort zeichnet der. Bis an dessen Bettrand (sein Band reicht
                    // 1,5 m darüber, die Grenze zwischen den Punkten liegt sicher davor) – sonst läge ein Keil darüber
                    if (water_.insideOtherWater(x, z, &river, false, 0.0f)) keep = 0.0f;
                    // Nie über dem Spiegel, den die Welt hier kennt (nächste Stelle des Flusses): in Biegungen an steilen
                    // Stufen läge der gerade Querschnitt sonst über dem tiefer liegenden Wasser daneben
                    if (const float local = water_.levelAt(x, z); local > WaterSystem::kNoWater && y > local + 0.05f)
                        y = local;
                    const float depth = std::clamp(y - heightAt(x, z), -1.0f, 8.0f);
                    mesh.vertices.push_back({.position = {x, y, z},
                                             .normal = {dir.x * flow, keep, dir.z * flow},
                                             .color = {depth, x - river.originX, z - river.originZ}});
                    mesh.extra4.resize(mesh.vertices.size() * 4, 0.0f);
                    float* e = &mesh.extra4[mesh.extra4.size() - 4];
                    e[0] = along;
                    e[1] = u;
                    e[2] = flow;
                    e[3] = foam;
                    highest = std::max(highest, y);
                }
                if (previousRow >= 0)
                    for (int c = 0; c < columns; ++c) {
                        const uint32_t p0 = (uint32_t)(previousRow + c), p1 = p0 + 1;
                        const uint32_t q0 = (uint32_t)(row + c), q1 = q0 + 1;
                        mesh.indices.insert(mesh.indices.end(), {p0, q0, p1, p1, q0, q1});
                    }
                previousRow = row;
            }
        }
        sphereOf(first, highest, false);
    }
    mesh.extra4.resize(mesh.vertices.size() * 4, 0.0f); // Teich und Seen: keine Flusskoordinaten
    return mesh;
}
