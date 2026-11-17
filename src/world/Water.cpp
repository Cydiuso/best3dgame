#include "world/Water.h"

#include <algorithm>
#include <cmath>
#include <queue>

#include "math/Math.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {
constexpr float kRiverStep = 8.0f;    // m zwischen zwei Knoten
constexpr float kLakeReach = 30.0f;  // m vom Ufer: so nah an einem See mündet ein Lauf dort
constexpr float kJoinReach = 60.0f;   // m: so nah an einem Fluss steuert ein Lauf auf die Mündung zu
constexpr float kCoreClear = 230.0f;  // m um den Startpunkt: dort keine Seen und Flüsse (Lager, Teich)
constexpr float kGridMargin = 20.0f;  // m: so weit über ihren Einfluss hinaus kennt das Raster die Gewässer

// Art eines Flusses: Breite und Tiefe (m)
struct RiverKind {
    float minWidth, maxWidth, minDepth, maxDepth;
};
constexpr RiverKind kStream{1.2f, 3.0f, 0.4f, 0.7f};
constexpr RiverKind kRiver{6.0f, 12.0f, 1.6f, 2.5f};
constexpr RiverKind kGreatRiver{25.0f, 40.0f, 3.5f, 5.0f};

float lerpf(float a, float b, float t) { return a + (b - a) * t; }
} // namespace

// ---------------------------------------------------------------------------
// Lake / River
// ---------------------------------------------------------------------------
float Lake::radiusAt(float angle) const {
    const float p1 = hashToUnit((int32_t)shape, 1, 7) * 6.283f, p2 = hashToUnit((int32_t)shape, 2, 7) * 6.283f;
    const float p3 = hashToUnit((int32_t)shape, 3, 7) * 6.283f;
    return radius * (1.0f + 0.16f * std::sin(2.0f * angle + p1) + 0.09f * std::sin(5.0f * angle + p2) +
                     0.04f * std::sin(9.0f * angle + p3));
}

float Lake::shoreBand() const { return std::clamp(radius * 0.25f, 6.0f, 35.0f); }

float River::bankReach() const {
    float widest = 0;
    for (const RiverNode& n : nodes) widest = std::max(widest, n.width);
    return bedHalfWidth(widest) + 3.0f + std::min(20.0f, widest * 0.8f + 6.0f);
}

// Ein See im Gelände h: Umland zum Ufer hin einebnen, Mulde graben. nearLake: (x, z) liegt im See oder im
// eingeebneten Uferstreifen
static float carveLake(const Lake& l, float x, float z, float h, bool& nearLake) {
    const float dx = x - l.x, dz = z - l.z, d = std::sqrt(dx * dx + dz * dz);
    const float band = l.shoreBand();
    if (d > l.maxRadius() + band) return h;
    const float r = l.radiusAt(std::atan2(dz, dx));
    if (d < r + band) nearLake = true;
    // Umland zum Ufer hin auf die Höhe des Rands einebnen (nur absenken: der Rand ist der tiefste Punkt)
    const float rim = l.level + 0.45f;
    if (h > rim) h = lerpf(h, rim, smoothstep(r + band, r + 2.0f, d));
    // Mulde: am Ufer flach (Waten), nach innen über einen Schelf zur vollen Tiefe
    if (d < r + 1.5f) {
        const float shelf = std::clamp(r * 0.3f, 4.0f, 45.0f);
        const float t = std::clamp((r + 1.5f - d) / shelf, 0.0f, 1.0f);
        const float bed = rim - (l.depth + 0.45f) * t * t * (3.0f - 2.0f * t);
        h = std::min(h, bed);
    }
    return h;
}

// Abstand (m) zum Ufer des nächsten Sees aus lakes (darin negativ) und dessen Spiegel
static float lakeShoreOf(const std::vector<Lake>& lakes, float x, float z, float& level) {
    float best = 1.0e9f;
    for (const Lake& l : lakes) {
        const float dx = x - l.x, dz = z - l.z;
        if (std::abs(dx) > l.maxRadius() + WaterSystem::kMouthCalm || std::abs(dz) > l.maxRadius() + WaterSystem::kMouthCalm) continue;
        if (const float d = std::sqrt(dx * dx + dz * dz) - l.radiusAt(std::atan2(dz, dx)); d < best) {
            best = d;
            level = l.level;
        }
    }
    return best;
}

// Wand eines Wasserfalls im Gelände h (natural: Gelände ohne Gewässer). Hinter der Wand bleibt der Hang – Topf und
// Fluss davor ebnen sonst ihr Umland ein und nähmen der Wand die Höhe; zur Seite und nach hinten läuft das aus. Davor
// eine Nische bis auf den Rand des Topfs. Die Wand fällt so über knapp zwei Meter ab (das Gelände-Raster hat 2,5 m –
// steiler geht es ohnehin nicht), die Kante liegt auf Waterfall::top. Muss nach allen anderen Gewässern kommen
static float carveFall(const Waterfall& f, float x, float z, float h, float natural) {
    constexpr float kWallSide = 5.0f, kWallBack = 14.0f; // m über die Nische hinaus bzw. hinter der Wand
    const float dx = x - f.x, dz = z - f.z;
    const float s = dx * f.dirX + dz * f.dirZ;             // vor der Wand positiv (m)
    const float t = std::abs(dz * f.dirX - dx * f.dirZ);   // seitlich (m)
    if (s < -kWallBack || s > f.reach + 3.0f || t > f.halfWidth + kWallSide) return h;
    const float behind = smoothstep(-0.3f, -1.0f, s) * smoothstep(f.halfWidth + kWallSide, f.halfWidth + 1.0f, t) *
                         smoothstep(-kWallBack, -kWallBack + 4.0f, s);
    h = lerpf(h, std::max(h, natural), behind);
    const float inside = smoothstep(-0.5f, 0.8f, s) * smoothstep(f.halfWidth + 2.5f, f.halfWidth, t) *
                         smoothstep(f.reach + 3.0f, f.reach, s);
    return std::min(h, lerpf(h, f.bottom + 0.45f, inside));
}

// ---------------------------------------------------------------------------
// Erzeugen
// ---------------------------------------------------------------------------
namespace {
// Grobe Route eines Flusses über das Gelände, bevor der Lauf Schritt für Schritt gelegt wird: Dijkstra auf einem Raster
// von kRouteCell m. Jeder Meter kostet umso mehr, je höher das Gelände über dem Ziel liegt – so führt die Route um Berge
// und Massive der Heightmap herum durch die Täler (der schrittweise Lauf sieht nur 8 m weit: einmal im Massiv, ist
// ringsum alles hoch, und er grübe sich geradeaus eine Schlucht hindurch). Um den Startpunkt (kCoreClear) bleibt sie fern.
constexpr float kRouteCell = 16.0f;  // m
constexpr float kRouteClimb = 6.0f;  // m über dem Ziel, die einen Meter Weg doppelt so teuer machen

struct RouteGrid {
    int                n = 0;
    float              origin = 0; // m, Ecke mit kleinstem x/z
    std::vector<float> height;
    float at(int i, int j) const { return height[(size_t)j * (size_t)n + (size_t)i]; }
};

RouteGrid makeRouteGrid(float halfSize, const std::function<float(float, float)>& ground) {
    RouteGrid g;
    g.n = (int)std::ceil(2.0f * halfSize / kRouteCell) + 1;
    g.origin = -halfSize;
    g.height.resize((size_t)g.n * (size_t)g.n);
    for (int j = 0; j < g.n; ++j)
        for (int i = 0; i < g.n; ++i)
            g.height[(size_t)j * (size_t)g.n + (size_t)i] =
                ground(g.origin + (float)i * kRouteCell, g.origin + (float)j * kRouteCell);
    return g;
}

std::vector<std::pair<float, float>> planRoute(const RouteGrid& g, float x0, float z0, float x1, float z1, float ref,
                                               float coreClear) {
    auto cellOf = [&](float v) { return std::clamp((int)std::lround((v - g.origin) / kRouteCell), 0, g.n - 1); };
    const int start = cellOf(z0) * g.n + cellOf(x0), goal = cellOf(z1) * g.n + cellOf(x1);
    std::vector<float> cost((size_t)g.n * (size_t)g.n, 1.0e30f);
    std::vector<int> from(cost.size(), -1);
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    cost[(size_t)start] = 0;
    open.push({0.0f, start});
    static constexpr int kDi[] = {1, -1, 0, 0, 1, 1, -1, -1}, kDj[] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!open.empty()) {
        const auto [c, k] = open.top();
        open.pop();
        if (k == goal) break;
        if (c > cost[(size_t)k]) continue;
        const int i = k % g.n, j = k / g.n;
        for (int d = 0; d < 8; ++d) {
            const int ni = i + kDi[d], nj = j + kDj[d];
            if (ni < 0 || nj < 0 || ni >= g.n || nj >= g.n) continue;
            const float x = g.origin + (float)ni * kRouteCell, z = g.origin + (float)nj * kRouteCell;
            const float above = std::max(0.0f, 0.5f * (g.at(i, j) + g.at(ni, nj)) - ref);
            float step = (d < 4 ? 1.0f : 1.4142f) * kRouteCell * (1.0f + above / kRouteClimb);
            if (std::hypot(x, z) < coreClear) step *= 20.0f;
            const int nk = nj * g.n + ni;
            if (c + step < cost[(size_t)nk]) {
                cost[(size_t)nk] = c + step;
                from[(size_t)nk] = k;
                open.push({c + step, nk});
            }
        }
    }
    std::vector<std::pair<float, float>> route;
    if (from[(size_t)goal] < 0 && goal != start) return route;
    for (int k = goal; k >= 0; k = from[(size_t)k])
        route.push_back({g.origin + (float)(k % g.n) * kRouteCell, g.origin + (float)(k / g.n) * kRouteCell});
    std::reverse(route.begin(), route.end());
    return route;
}
} // namespace

void WaterSystem::build(uint32_t seed, const WorldSettings& settings, float halfSize,
                        const std::function<float(float, float)>& ground) {
    lakes_.clear();
    rivers_.clear();
    waterfalls_.clear();
    halfSize_ = halfSize;
    Random rng(((uint64_t)seed << 16) ^ 0x5EE5u);

    // --- Seen: einer groß (120-220 m Radius), die übrigen gemischt (30-160 m) ---
    static constexpr int kLakeCount[] = {0, 2, 4, 7};
    const int lakeCount = kLakeCount[std::min<int>(settings.lakes, 3)];
    for (int i = 0; i < lakeCount; ++i) {
        const float radius = i == 0 ? rng.range(120.0f, 220.0f) : std::exp(rng.range(std::log(30.0f), std::log(160.0f)));
        for (int attempt = 0; attempt < 80; ++attempt) {
            Lake lake;
            lake.radius = radius * (attempt > 40 ? 0.7f : 1.0f); // findet sich kein Platz: etwas kleiner versuchen
            lake.shape = (uint32_t)(rng.next() & 0xFFFF);
            const float reach = lake.maxRadius() + lake.shoreBand();
            const float maxDist = halfSize - 80.0f - reach;
            const float minDist = kCoreClear + reach;
            if (maxDist <= minDist) break;
            const float angle = rng.range(0.0f, 2.0f * kPi), dist = rng.range(minDist, maxDist);
            lake.x = std::cos(angle) * dist;
            lake.z = std::sin(angle) * dist;
            bool free = true;
            for (const Lake& other : lakes_)
                free &= std::hypot(lake.x - other.x, lake.z - other.z) >
                        lake.maxRadius() + other.maxRadius() + std::max(lake.shoreBand(), other.shoreBand()) + 40.0f;
            if (!free) continue;
            // Nur in einer Senke oder auf flachem Land, nicht an einem Berg: Rand und Mitte dürfen nicht zu weit
            // auseinanderliegen. Der Spiegel liegt knapp unter dem tiefsten Punkt des Rands.
            float lowest = 1.0e9f, highest = -1.0e9f;
            for (int k = 0; k < 16; ++k) {
                const float a = (float)k / 16.0f * 2.0f * kPi, r = lake.radiusAt(a) * 1.1f;
                const float g = ground(lake.x + std::cos(a) * r, lake.z + std::sin(a) * r);
                lowest = std::min(lowest, g);
                highest = std::max(highest, g);
            }
            const float center = ground(lake.x, lake.z);
            highest = std::max(highest, center);
            if (highest - lowest > 10.0f + 0.1f * lake.radius) continue;
            lake.level = lowest - 0.5f;
            lake.depth = std::clamp(lake.radius * 0.06f, 3.0f, 14.0f);
            lakes_.push_back(lake);
            break;
        }
    }

    // --- Flüsse: vom Talrand zu einem See, zu einem anderen Fluss oder quer durchs Tal ---
    std::vector<RiverKind> kinds;
    if (settings.rivers >= 3) kinds.push_back(kGreatRiver);
    if (settings.rivers >= 2) kinds.insert(kinds.end(), {kRiver, kRiver});
    if (settings.rivers >= 1) kinds.insert(kinds.end(), {kStream, kStream, kStream});
    const float edge = halfSize - 100.0f; // Quellen und Ziele am Rand liegen so weit draußen
    // Seen im Tal; dahinter kommen die Quelltöpfe und Bergseen der Flüsse (Lake::source) – Ziel eines Flusses ist nur
    // einer der Seen im Tal. Platz vorab, Zeiger auf Seen (targetLake) bleiben so gültig
    const size_t valleyLakes = lakes_.size();
    lakes_.reserve(valleyLakes + kinds.size());
    const RouteGrid routeGrid = kinds.empty() ? RouteGrid{} : makeRouteGrid(halfSize, ground);
    for (size_t index = 0; index < kinds.size(); ++index) {
        const RiverKind& kind = kinds[index];
        const float width = rng.range(kind.minWidth, kind.maxWidth);
        River river;
        river.depth = rng.range(kind.minDepth, kind.maxDepth);

        // Ziel: meist ein See, ein Bach mündet gern in einen Fluss, sonst die andere Seite des Tals (unterwegs kann er
        // auch in einen anderen Fluss münden, siehe unten)
        const float sourceAngle = rng.range(0.0f, 2.0f * kPi);
        const Lake* targetLake = nullptr;
        const River* targetRiver = nullptr;
        float tx = std::cos(sourceAngle + kPi + rng.range(-0.7f, 0.7f)) * edge;
        float tz = std::sin(sourceAngle + kPi + rng.range(-0.7f, 0.7f)) * edge;
        const float pick = rng.uniform();
        if (valleyLakes > 0 && pick < 0.6f) {
            targetLake = &lakes_[(size_t)(rng.uniform() * (float)valleyLakes) % valleyLakes];
            tx = targetLake->x;
            tz = targetLake->z;
        } else if (!rivers_.empty() && kind.maxWidth < kRiver.minWidth && pick < 0.85f) {
            targetRiver = &rivers_[(size_t)(rng.uniform() * (float)rivers_.size()) % rivers_.size()];
            const RiverNode& n = targetRiver->nodes[targetRiver->nodes.size() / 2];
            tx = n.x;
            tz = n.z;
        }

        // Verlässt er das Tal am Rand: durch den tiefsten Einschnitt in der Nähe (±0,6 rad) – sonst grübe er sich
        // durch das Randgebirge eine Schlucht hinaus
        if (!targetLake && !targetRiver) {
            const float aim = std::atan2(tz, tx);
            float lowest = 1.0e9f;
            for (float d = -0.6f; d <= 0.6f; d += 0.03f) {
                const float ex = std::cos(aim + d) * edge, ez = std::sin(aim + d) * edge;
                const float h = ground(ex, ez) + std::abs(d) * 20.0f; // bei gleicher Höhe lieber die gewünschte Richtung
                if (h < lowest) {
                    lowest = h;
                    tx = ex;
                    tz = ez;
                }
            }
        }

        // Lauf: Schritt für Schritt Richtung Ziel, dabei unter ein paar Richtungen die tiefste wählen (Wasser sucht
        // sich das Tal) und vom Rauschen schlängeln lassen; um den Startpunkt herum ausweichen
        float x = std::cos(sourceAngle) * edge, z = std::sin(sourceAngle) * edge;
        std::vector<std::pair<float, float>> path{{x, z}};
        // Grobe Route ums Gebirge herum (siehe planRoute); der Lauf zielt je Schritt auf einen Punkt ~50 m voraus
        const float routeRef = targetLake ? targetLake->level : ground(tx, tz);
        const std::vector<std::pair<float, float>> route =
            planRoute(routeGrid, x, z, tx, tz, routeRef, kCoreClear + 60.0f);
        size_t routeAt = 0;
        auto routeAim = [&](float& ax, float& az) {
            if (route.empty()) return false;
            // nächster Routenpunkt, nur vorwärts (die Route läuft nicht zurück)
            for (size_t k = routeAt; k < route.size() && k < routeAt + 12; ++k)
                if (std::hypot(route[k].first - x, route[k].second - z) <
                    std::hypot(route[routeAt].first - x, route[routeAt].second - z))
                    routeAt = k;
            const auto& aim = route[std::min(routeAt + 3, route.size() - 1)];
            ax = aim.first;
            az = aim.second;
            return true;
        };
        float heading = std::atan2(tz - z, tx - x);
        bool arrived = false;
        const RiverNode* joinAim = nullptr; // Mündungsziel an einem anderen Fluss (spitzer Winkel, siehe unten)
        bool intoLake = false; // nahe an einem See: mündet dort (siehe unten)
        for (int step = 0; step < 700 && !arrived; ++step) {
            float aimX = tx, aimZ = tz;
            if (!intoLake) routeAim(aimX, aimZ);
            float wanted = std::atan2(aimZ - z, aimX - x);
            const float travelled = (float)step * kRiverStep;
            wanted += (fbm(travelled * 0.004f, (float)index * 7.3f, 2, seed + 900) - 0.5f) * 1.6f;
            const float fromCenter = std::hypot(x, z);
            if (fromCenter < kCoreClear + 60.0f) { // vom Start weg biegen
                const float away = std::atan2(z, x);
                float diff = std::remainder(away - wanted, 2.0f * kPi);
                wanted += diff * (1.0f - fromCenter / (kCoreClear + 60.0f));
            }
            // Nahe an einem vorhandenen Fluss: spitz einmünden wie in der Natur, nicht im rechten Winkel – auf eine Stelle
            // gut 30 m flussab zielen, so schwenkt der Lauf in die Fließrichtung des Hauptflusses ein
            if (step >= 8 && !joinAim && !intoLake) {
                float joinDistance = kJoinReach;
                for (const River& other : rivers_)
                    for (size_t n = 0; n < other.nodes.size(); ++n)
                        if (const float d = std::hypot(x - other.nodes[n].x, z - other.nodes[n].z); d < joinDistance) {
                            joinDistance = d;
                            // Winkel nach Größe (Génevaux et al. 2013): ähnlich große Flüsse treffen sich spitz,
                            // ein kleiner Bach mündet stumpfer – weiter bzw. näher flussab zielen (je Knoten ~8 m)
                            const float ratio = std::min(1.0f, width / std::max(other.nodes[n].width, 0.5f));
                            const size_t ahead = 2 + (size_t)std::lround(ratio * 5.0f);
                            joinAim = &other.nodes[std::min(n + ahead, other.nodes.size() - 1)];
                        }
            }
            // Nahe an einem See (auch einem, der nicht das Ziel war): er mündet dort. Sonst liefe er am Ufer vorbei –
            // mit eigenem, oft viel tieferem Spiegel, der das Seeufer wegschneidet, und das Wassernetz legt Flussband
            // und Seefläche am Ufer auf Seehöhe (WaterSystem::kMouthCalm), sie stünden dort als Wand in der Luft
            if (!joinAim && !intoLake && step >= 8)
                for (size_t l = 0; l < valleyLakes; ++l) {
                    const Lake& lake = lakes_[l];
                    const float dx = x - lake.x, dz = z - lake.z;
                    const float shore = std::hypot(dx, dz) - lake.radiusAt(std::atan2(dz, dx));
                    if (shore < bedHalfWidth(width) + kLakeReach) {
                        intoLake = true;
                        targetLake = &lake;
                        targetRiver = nullptr;
                        tx = lake.x;
                        tz = lake.z;
                        aimX = tx;
                        aimZ = tz;
                        wanted = std::atan2(tz - z, tx - x);
                        break;
                    }
                }
            if (joinAim) wanted = std::atan2(joinAim->z - z, joinAim->x - x); // fest, sonst liefe er ihm nach
            // Am Hang folgt das Wasser der Falllinie (steilster Abstieg), je steiler, desto mehr – schräg über einen Hang
            // gelegt bräuchte es auf der Talseite einen Damm, und die Rinne schnitte als gerade Kerbe durch den Berg
            {
                const float gx = (ground(x + 4.0f, z) - ground(x - 4.0f, z)) / 8.0f;
                const float gz = (ground(x, z + 4.0f) - ground(x, z - 4.0f)) / 8.0f;
                const float steep = std::hypot(gx, gz);
                const float toTarget = std::atan2(aimZ - z, aimX - x); // Richtung der Route
                // Nur, wo es zum Ziel ohnehin bergab geht: ein Strom, der das Tal auf der anderen Seite verlässt, steigt
                // dort zum Rand hinauf (gräbt sich eine Schlucht) – die Falllinie zöge ihn sonst immer wieder zurück
                const bool descending = gx * std::cos(toTarget) + gz * std::sin(toTarget) < 0.0f;
                if (!joinAim && descending && steep > 0.05f) {
                    // höchstens ~63° neben der Richtung zum Ziel: in einer Mulde kreiste der Lauf sonst um ihren Grund
                    const float downhill =
                        toTarget + std::clamp(std::remainder(std::atan2(-gz, -gx) - toTarget, 2.0f * kPi), -1.1f, 1.1f);
                    wanted += std::remainder(downhill - wanted, 2.0f * kPi) * smoothstep(0.05f, 0.25f, steep);
                }
            }
            // Nicht schlagartig wenden: höchstens 0,5 rad je Schritt
            heading += std::clamp(std::remainder(wanted - heading, 2.0f * kPi), -0.5f, 0.5f);
            float best = 1.0e9f, bestAngle = heading;
            for (float offset : {-0.5f, -0.25f, 0.0f, 0.25f, 0.5f}) {
                const float a = heading + offset;
                const float nx = x + std::cos(a) * kRiverStep, nz = z + std::sin(a) * kRiverStep;
                if (std::max(std::abs(nx), std::abs(nz)) > halfSize - 30.0f) continue;
                const float cost = ground(nx, nz) + std::abs(offset) * 3.0f;
                if (cost < best) {
                    best = cost;
                    bestAngle = a;
                }
            }
            heading = bestAngle;
            x += std::cos(heading) * kRiverStep;
            z += std::sin(heading) * kRiverStep;
            path.push_back({x, z});
            // Trifft der Lauf auf einen schon vorhandenen Fluss, mündet er dort (Zufluss) – Flüsse kreuzen sich nicht.
            // Erzeugt wird vom größten zum kleinsten, so münden Bäche in Flüsse und Flüsse in den Strom. Erst nach ein
            // paar Schritten (die Quellen liegen alle am Talrand, teils nah beieinander)
            if (step >= 8) {
                for (const River& other : rivers_) {
                    for (const RiverNode& n : other.nodes)
                        if (std::hypot(x - n.x, z - n.z) < n.width * 0.5f + 1.0f) {
                            targetRiver = &other;
                            targetLake = nullptr;
                            arrived = true;
                            break;
                        }
                    if (arrived) break;
                }
                if (arrived) break;
            }
            if (targetLake) {
                const float dx = x - targetLake->x, dz = z - targetLake->z;
                arrived = std::hypot(dx, dz) < targetLake->radiusAt(std::atan2(dz, dx)) * 0.8f;
            } else if (targetRiver) {
                for (const RiverNode& n : targetRiver->nodes)
                    arrived |= std::hypot(x - n.x, z - n.z) < n.width * 0.5f;
            } else {
                // Am Talrand: angekommen, auch wenn er das Ziel nicht genau trifft (am Ende der Route) – sonst kreiste er
                // dort, wo das Gelände ringsum ansteigt
                const bool routeEnd = !route.empty() && routeAt + 2 >= route.size();
                arrived = std::hypot(tx - x, tz - z) < (routeEnd ? 3.0f * kRouteCell : kRiverStep * 1.5f);
            }
        }
        if (path.size() < 8) continue;
        // Knicke glätten (zweimal Mittel der Nachbarn, Enden bleiben)
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<std::pair<float, float>> smooth = path;
            for (size_t i = 1; i + 1 < path.size(); ++i) {
                smooth[i].first = (path[i - 1].first + 2.0f * path[i].first + path[i + 1].first) * 0.25f;
                smooth[i].second = (path[i - 1].second + 2.0f * path[i].second + path[i + 1].second) * 0.25f;
            }
            path = std::move(smooth);
        }

        // --- Quelle (RiverSource): Der Lauf beginnt am Talrand, oft hoch am Hang – dort entspringt aber kein Fluss aus
        // dem Nichts. Er beginnt am Fuß des Hangs in einem Quelltopf (mit Steinen oder einer Felsöffnung dahinter) oder
        // als Abfluss eines kleinen Bergsees auf einer flachen Stelle darüber. Fuß: erster Knoten, ab dem das Gelände
        // über zwei Knoten flacher als kFootSlope fällt
        constexpr float kFootSlope = 0.18f;
        size_t foot = 0;
        while (foot + 2 < path.size() &&
               ground(path[foot].first, path[foot].second) - ground(path[foot + 2].first, path[foot + 2].second) >
                   kFootSlope * 2.0f * kRiverStep)
            ++foot;
        foot = std::min(foot, path.size() - 8); // genug Lauf bleibt
        const float sourcePick = hashToUnit((int32_t)index, 1, seed + 91); // eigener Zufall (siehe Becken unten)
        // Felsöffnung und Wasserfall nur in einem Hang und nicht für den Strom (so breit sähe es nach Tunnel bzw.
        // Staumauer aus)
        river.source = RiverSource::Spring;
        if (foot >= 2 && width < kGreatRiver.minWidth) {
            if (sourcePick < 0.3f) river.source = RiverSource::Cave;
            else if (sourcePick < 0.6f) river.source = RiverSource::Waterfall;
        }
        // See bei (x, z) mit Radius radius: Spiegel knapp unter dem tiefsten Punkt des Rands (wie die Seen im Tal);
        // flatness: so viel darf der Rand höher liegen (m), sonst kein Platz; frei von anderen Seen
        auto sourceLakeAt = [&](float x, float z, float radius, float flatness, Lake& lake) {
            lake = {};
            lake.x = x;
            lake.z = z;
            lake.radius = radius;
            lake.shape = (uint32_t)(hashToUnit((int32_t)index, 2, seed + 93) * 65535.0f);
            lake.source = true;
            for (const Lake& other : lakes_)
                if (std::hypot(lake.x - other.x, lake.z - other.z) < lake.maxRadius() + other.maxRadius() + 20.0f)
                    return false;
            float lowest = 1.0e9f, highest = ground(lake.x, lake.z);
            for (int k = 0; k < 16; ++k) {
                const float a = (float)k / 16.0f * 2.0f * kPi, r = lake.radiusAt(a) * 1.1f;
                const float g = ground(lake.x + std::cos(a) * r, lake.z + std::sin(a) * r);
                lowest = std::min(lowest, g);
                highest = std::max(highest, g);
            }
            if (highest - lowest > flatness) return false;
            lake.level = lowest - 0.35f;
            lake.depth = std::clamp(radius * 0.12f, 1.2f, 3.0f);
            return true;
        };
        auto sourceLake = [&](size_t i, float radius, float flatness, Lake& lake) {
            return sourceLakeAt(path[i].first, path[i].second, radius, flatness, lake);
        };
        Lake pool;
        size_t poolNode = 0;
        bool havePool = false;
        const float footGround = ground(path[foot].first, path[foot].second);
        if (sourcePick >= 0.7f && width < kGreatRiver.minWidth) {
            // Bergsee: die höchste flache Stelle am Hang darüber (mindestens 15 m über dem Fuß)
            const float radius = std::max(9.0f + 7.0f * hashToUnit((int32_t)index, 3, seed + 95), width * 1.5f);
            for (size_t i = 0; i < foot && !havePool; ++i)
                if (ground(path[i].first, path[i].second) > footGround + 15.0f &&
                    sourceLake(i, radius, 6.0f + 0.1f * radius, pool)) {
                    havePool = true;
                    poolNode = i;
                    river.source = RiverSource::Tarn;
                }
        }
        // Wasserfall: Die Wand liegt am Hang über dem Fuß, wo das Gelände height m höher liegt (entlang des Laufs
        // hinauf, in Achtelschritten zwischen den Knoten); der Topf direkt davor, so trifft der Vorhang ins Wasser. Der
        // Topf liegt dort am Hang – sein Spiegel richtet sich nach dem Rand talab, bergauf schneiden ihn Topf und Nische
        // in den Hang. Zu niedrig (unter 5 m): doch ein Quelltopf
        Waterfall fall;
        if (!havePool && river.source == RiverSource::Waterfall) {
            const float height = 7.0f + 11.0f * hashToUnit((int32_t)index, 5, seed + 99); // m
            const float radius = std::max(3.5f + 1.5f * hashToUnit((int32_t)index, 4, seed + 97), width * 0.9f);
            const float toPool = radius * 0.6f + 0.5f; // Wand bis Mitte des Topfs (m)
            // Kandidaten für die Wand vom Fuß den Lauf hinauf; je Kandidat der Topf davor und die Fallhöhe bis zu
            // dessen Spiegel. Die erste, die hoch genug ist; sonst die höchste ab 6 m
            Waterfall best;
            Lake bestPool;
            size_t bestNode = 0;
            for (size_t k = foot; k-- > 0;) {
                bool enough = false;
                for (float t = 1.0f; t >= 0.0f && !enough; t -= 0.25f) {
                    Waterfall f;
                    f.x = lerpf(path[k].first, path[k + 1].first, t);
                    f.z = lerpf(path[k].second, path[k + 1].second, t);
                    const float dx = path[k + 1].first - path[k].first, dz = path[k + 1].second - path[k].second;
                    const float len = std::max(std::hypot(dx, dz), 1e-3f);
                    f.dirX = dx / len;
                    f.dirZ = dz / len;
                    Lake candidate;
                    if (!sourceLakeAt(f.x + f.dirX * toPool, f.z + f.dirZ * toPool, radius, 1.0e9f, candidate)) continue;
                    f.top = ground(f.x, f.z);
                    f.bottom = candidate.level;
                    if (f.top - f.bottom > best.top - best.bottom) {
                        best = f;
                        bestPool = candidate;
                        bestNode = k;
                        enough = f.top - f.bottom >= height;
                    }
                }
                if (enough) break;
            }
            if (best.top - best.bottom >= 6.0f) {
                fall = best;
                fall.width = std::max(1.2f, width * 0.6f);
                fall.reach = toPool + radius * 0.4f;
                fall.halfWidth = std::max(fall.width * 0.5f + 1.5f, radius * 0.8f);
                pool = bestPool;
                poolNode = bestNode;
                havePool = true;
            } else {
                river.source = RiverSource::Spring;
            }
        }
        // Der Strom kommt aus einem See am Fuß der Berge (Quellsee), so breit fließt nichts aus einem Topf
        if (width >= kGreatRiver.minWidth) river.source = RiverSource::Tarn;
        // Felsquelle: der Topf liegt noch im Hang (zwei Knoten über dem Fuß) – er schneidet sich dort eine Nische, in
        // deren Rückwand das Felstor sitzt
        if (!havePool && river.source == RiverSource::Cave) {
            const float radius = std::max(3.5f + 1.5f * hashToUnit((int32_t)index, 4, seed + 97), width * 0.9f);
            for (size_t i = foot >= 2 ? foot - 2 : 0; i < foot + 4 && i + 8 < path.size() && !havePool; ++i)
                if (sourceLake(i, radius, 14.0f + 0.1f * radius, pool)) {
                    havePool = true;
                    poolNode = i;
                }
        }
        if (!havePool) { // Quelltopf am Fuß, etwa so breit wie der Fluss; liegt der Rand zu schräg, ein Stück weiter talab
            const float radius = river.source == RiverSource::Tarn
                                     ? width * 1.2f
                                     : std::max(3.0f + 1.5f * hashToUnit((int32_t)index, 4, seed + 97), width * 0.9f);
            // Einen großen See bis ins Tal suchen (der Strom fließt dann aus einem See im Tal wie die Rhône aus dem
            // Genfersee), einen Topf nur kurz unterhalb des Fußes
            const size_t search = river.source == RiverSource::Tarn ? path.size() : 12;
            for (size_t i = foot; i < foot + search && i + 8 < path.size() && !havePool; ++i)
                if (sourceLake(i, radius, (river.source == RiverSource::Tarn ? 10.0f : 6.0f) + 0.1f * radius, pool)) {
                    havePool = true;
                    poolNode = i;
                }
        }
        if (havePool) {
            lakes_.push_back(pool);
            if (river.source == RiverSource::Waterfall) waterfalls_.push_back(fall);
            // Der Lauf beginnt einen Knoten vor dem Ufer (im See verwirft ihn das Wassernetz, so bleibt keine Lücke)
            size_t first = poolNode;
            while (first + 8 < path.size() &&
                   std::hypot(path[first + 1].first - pool.x, path[first + 1].second - pool.z) < pool.maxRadius() + 0.5f)
                ++first;
            path.erase(path.begin(), path.begin() + (std::ptrdiff_t)first);
            const float dx = path[1].first - pool.x, dz = path[1].second - pool.z, len = std::max(std::hypot(dx, dz), 1e-3f);
            river.sourceX = pool.x;
            river.sourceZ = pool.z;
            river.sourceDirX = dx / len;
            river.sourceDirZ = dz / len;
            river.sourceRadius = pool.radius;
        } else { // kein Platz für einen Topf (selten): Quelle am Anfang des Laufs
            river.source = RiverSource::Spring;
            const float dx = path[1].first - path[0].first, dz = path[1].second - path[0].second;
            const float len = std::max(std::hypot(dx, dz), 1e-3f);
            river.sourceX = path[0].first;
            river.sourceZ = path[0].second;
            river.sourceDirX = dx / len;
            river.sourceDirZ = dz / len;
        }

        // Spiegel: folgt dem tiefsten Gelände in der Umgebung, fällt aber nie an
        const size_t count = path.size();
        std::vector<float> lowGround(count);
        // Gelände mit den Seen (die ebnen ihr Ufer ein): sonst bliebe der Spiegel am Seeufer auf der Höhe des rohen
        // Geländes stehen, und der Damm, der ihn hält, zöge sich als Wall bis in den See
        for (size_t i = 0; i < count; ++i) {
            const float px = path[i].first, pz = path[i].second;
            float h = ground(px, pz);
            bool nearLake = false;
            for (const Lake& l : lakes_) h = carveLake(l, px, pz, h, nearLake);
            lowGround[i] = h;
        }
        river.nodes.resize(count);
        // Gewünschter Spiegel je Knoten: knapp unter dem Gelände dort (der Fluss liegt flach eingeschnitten). Nur das
        // Gelände am Knoten zählt – ein Fenster über Nachbarknoten legte den Spiegel am Hang um das ganze Gefälle darin
        // tiefer, der Fluss läge dann in einem meterhohen Graben
        std::vector<float> wantedLevel(count);
        float level = havePool ? pool.level : 1.0e9f; // aus einem Topf oder See: dessen Spiegel ist der Abfluss
        for (size_t i = 0; i < count; ++i) {
            const float low = lowGround[i];
            RiverNode& n = river.nodes[i];
            n.x = path[i].first;
            n.z = path[i].second;
            n.width = width * lerpf(0.6f, 1.0f, (float)i / (float)(count - 1)); // wächst flussab
            const float bank = 0.25f + n.width * 0.03f;
            // Im Quelltopf bzw. See liegt der Fluss auf dessen Spiegel (sein Grund ist dort ausgehoben, der Fluss
            // läge sonst tiefer als das Wasser, aus dem er kommt)
            const bool inPool = havePool && std::hypot(n.x - pool.x, n.z - pool.z) < pool.maxRadius() + 1.0f;
            level = std::min(level - 0.01f, inPool ? pool.level : low - bank);
            wantedLevel[i] = level;
        }
        // Stufen und Becken (step-pool, Peytavie et al. 2019 "Procedural Riverscapes"): am Hang ist der Spiegel nicht
        // gleichmäßig schräg, sondern liegt in flachen Becken, die sich in den Hang schneiden (höchstens kMaxPoolCut
        // tiefer als der gewünschte Spiegel); zwischen zwei Becken fällt das Wasser als Kaskade (Weißwasser im
        // Wassernetz nach Gefälle). Becken sind zufällig 2-4 Knoten lang; wo der Hang so steil ist, dass nicht einmal
        // zwei Knoten in ein Becken passen, rauscht das Wasser durchgehend als Kaskade hinab
        constexpr float kMaxPoolCut = 2.0f; // m
        for (size_t a = 0; a < count;) {
            // 2-4 Knoten; eigener Zufall, der von build bleibt so für die übrigen Flüsse gleich
            const size_t longest = 2 + (size_t)(hashToUnit((int32_t)index, (int32_t)a, seed + 77) * 2.99f);
            size_t b = a;
            while (b + 1 < count && b + 1 - a < longest && wantedLevel[a] - wantedLevel[b + 1] <= kMaxPoolCut) ++b;
            for (size_t i = a; i <= b; ++i) river.nodes[i].level = wantedLevel[b]; // Becken: Spiegel des tiefsten Knotens
            a = b + 1;
        }
        // Mündung: nicht unter den Spiegel des Sees bzw. Flusses, in den er fließt (bleibt dabei fallend)
        float floor = -1.0e9f;
        if (targetLake && arrived) floor = targetLake->level;
        if (targetRiver && arrived) {
            float nearest = 1.0e9f;
            for (const RiverNode& n : targetRiver->nodes)
                if (const float d = std::hypot(n.x - river.nodes.back().x, n.z - river.nodes.back().z); d < nearest) {
                    nearest = d;
                    floor = n.level;
                }
        }
        for (RiverNode& n : river.nodes) n.level = std::max(n.level, floor);
        // Nächste Stelle auf der Mittellinie des Hauptflusses: Abstand (m), Spiegel und Breite dort
        struct MainHit {
            float distance = 1.0e9f, level = 0, width = 0;
        };
        auto nearestOnMain = [&](const RiverNode& n) {
            MainHit hit;
            for (size_t k = 0; k + 1 < targetRiver->nodes.size(); ++k) {
                const RiverNode &a = targetRiver->nodes[k], &b = targetRiver->nodes[k + 1];
                const float ex = b.x - a.x, ez = b.z - a.z, len2 = ex * ex + ez * ez;
                const float t = len2 > 0 ? std::clamp(((n.x - a.x) * ex + (n.z - a.z) * ez) / len2, 0.0f, 1.0f) : 0.0f;
                const float d = std::hypot(n.x - a.x - ex * t, n.z - a.z - ez * t);
                if (d < hit.distance) hit = {d, lerpf(a.level, b.level, t), lerpf(a.width, b.width, t)};
            }
            return hit;
        };
        // Mündung in einen Fluss: Wo sich die Wasserbänder beider Flüsse überdecken (je Bett + 1,5 m, siehe
        // Terrain::buildWaterMesh), liegt der Zufluss genau auf dem Spiegel des Hauptflusses – sonst stünde seine
        // Fläche dort sichtbar über der des Hauptflusses, mit harter Kante, wo sie verworfen wird. Auf den kMouthCalm m
        // davor legt er sich allmählich darauf
        if (targetRiver && arrived) {
            const float overlap = bedHalfWidth(river.nodes.back().width) + 1.5f + 1.0f; // Rand des Zuflussbands + Luft
            float fromEnd = 0, entry = -1.0f; // entry: Strecke vom Ende, ab der sich die Bänder nicht mehr berühren
            for (size_t i = river.nodes.size(); i-- > 0;) {
                if (i + 1 < river.nodes.size())
                    fromEnd += std::hypot(river.nodes[i + 1].x - river.nodes[i].x, river.nodes[i + 1].z - river.nodes[i].z);
                RiverNode& n = river.nodes[i];
                if (entry < 0) {
                    const MainHit hit = nearestOnMain(n);
                    // im Band des Hauptflusses auf dessen Spiegel daneben (auch der erste Knoten außerhalb: die Strecke
                    // dazwischen liegt dann ganz auf dem Spiegel)
                    n.level = std::max(hit.level, floor);
                    if (hit.distance >= bedHalfWidth(hit.width) + 1.5f + overlap) entry = fromEnd;
                    continue;
                }
                if (fromEnd - entry >= kMouthCalm) break;
                n.level = floor + (n.level - floor) * smoothstep(0.0f, kMouthCalm, fromEnd - entry);
            }
        }
        // Im Böschungsbereich des Hauptflusses darf der Spiegel nie über dessen Böschung liegen: die senkt das Gelände
        // dort ab, und der Rand des Wasserbands (reicht über das Bett hinaus) stünde sonst frei in der Luft
        if (targetRiver && arrived) {
            const float reach = targetRiver->bankReach();
            for (RiverNode& n : river.nodes) {
                const MainHit hit = nearestOnMain(n);
                const float best = hit.distance, mainLevel = hit.level, mainWidth = hit.width;
                if (best >= reach) continue;
                const float bank = mainLevel + 0.25f + std::max(0.0f, best - bedHalfWidth(mainWidth)) * 0.55f;
                n.level = std::min(n.level, bank - 0.15f);
            }
            for (size_t i = 1; i < river.nodes.size(); ++i) // fällt weiter nie an
                river.nodes[i].level = std::max(std::min(river.nodes[i].level, river.nodes[i - 1].level), floor);
        }
        // Mündung in einen See: auf den letzten kMouthCalm m legt sich der Spiegel auf den des Sees (in den Daten, nicht
        // nur im Wassernetz – sonst läge das Bett im Gelände höher als das Wasser). Fällt weiter nie an: Spiegel und
        // Abstand nehmen beide zum See hin ab
        for (RiverNode& n : river.nodes) {
            float lakeLevel = kNoWater;
            const float shore = lakeShoreOf(lakes_, n.x, n.z, lakeLevel);
            if (shore < kMouthCalm && n.level > lakeLevel)
                n.level = lakeLevel + (n.level - lakeLevel) * smoothstep(0.0f, kMouthCalm, shore);
        }
        river.originX = river.nodes.front().x;
        river.originZ = river.nodes.front().z;
        if (targetLake && arrived) {
            river.originX = targetLake->x;
            river.originZ = targetLake->z;
        } else if (targetRiver && arrived) {
            river.originX = targetRiver->originX;
            river.originZ = targetRiver->originZ;
        }
        // Nach der Mündung führt der Hauptfluss mehr Wasser und wird breiter (Breite ~ Wurzel des Abflusses, Abflüsse
        // addieren sich: w² = w1² + w2²)
        if (targetRiver && arrived) {
            River& main = rivers_[(size_t)(targetRiver - rivers_.data())];
            const RiverNode& end = river.nodes.back();
            size_t join = 0;
            float best = 1.0e9f;
            for (size_t n = 0; n < main.nodes.size(); ++n)
                if (const float d = std::hypot(main.nodes[n].x - end.x, main.nodes[n].z - end.z); d < best) {
                    best = d;
                    join = n;
                }
            for (size_t n = join; n < main.nodes.size(); ++n) {
                const float grow = std::min(1.0f, (float)(n - join) / 3.0f); // über drei Knoten
                main.nodes[n].width = std::sqrt(main.nodes[n].width * main.nodes[n].width + grow * end.width * end.width);
            }
        }
        rivers_.push_back(std::move(river));
    }
    buildGrid();
}

void WaterSystem::buildGrid() {
    cellsPerSide_ = (int)std::ceil(2.0f * halfSize_ / kCell);
    cells_.assign((size_t)cellsPerSide_ * (size_t)cellsPerSide_, {});
    auto forCells = [&](float minX, float minZ, float maxX, float maxZ, auto&& add) {
        const int x0 = std::max(0, (int)std::floor((minX + halfSize_) / kCell));
        const int z0 = std::max(0, (int)std::floor((minZ + halfSize_) / kCell));
        const int x1 = std::min(cellsPerSide_ - 1, (int)std::floor((maxX + halfSize_) / kCell));
        const int z1 = std::min(cellsPerSide_ - 1, (int)std::floor((maxZ + halfSize_) / kCell));
        for (int cz = z0; cz <= z1; ++cz)
            for (int cx = x0; cx <= x1; ++cx) add(cells_[(size_t)cz * (size_t)cellsPerSide_ + (size_t)cx]);
    };
    for (size_t i = 0; i < lakes_.size(); ++i) {
        const Lake& l = lakes_[i];
        const float r = l.maxRadius() + l.shoreBand() + kGridMargin;
        forCells(l.x - r, l.z - r, l.x + r, l.z + r, [&](Cell& c) { c.lakes.push_back((uint16_t)i); });
    }
    for (size_t i = 0; i < waterfalls_.size(); ++i) {
        const Waterfall& f = waterfalls_[i];
        const float r = f.reach + f.halfWidth + 5.0f + kGridMargin;
        forCells(f.x - r, f.z - r, f.x + r, f.z + r, [&](Cell& c) { c.falls.push_back((uint16_t)i); });
    }
    for (size_t r = 0; r < rivers_.size(); ++r) {
        const River& river = rivers_[r];
        const float reach = river.bankReach() + kGridMargin;
        for (size_t n = 0; n + 1 < river.nodes.size(); ++n) {
            const RiverNode &a = river.nodes[n], &b = river.nodes[n + 1];
            forCells(std::min(a.x, b.x) - reach, std::min(a.z, b.z) - reach, std::max(a.x, b.x) + reach,
                     std::max(a.z, b.z) + reach, [&](Cell& c) { c.segments.push_back({(uint16_t)r, (uint16_t)n}); });
        }
    }
}

// ---------------------------------------------------------------------------
// Abfragen
// ---------------------------------------------------------------------------
const WaterSystem::Cell* WaterSystem::cellAt(float x, float z) const {
    if (cells_.empty()) return nullptr;
    const int cx = (int)std::floor((x + halfSize_) / kCell), cz = (int)std::floor((z + halfSize_) / kCell);
    if (cx < 0 || cz < 0 || cx >= cellsPerSide_ || cz >= cellsPerSide_) return nullptr;
    return &cells_[(size_t)cz * (size_t)cellsPerSide_ + (size_t)cx];
}

WaterSystem::RiverHit WaterSystem::nearestRiver(float x, float z) const {
    RiverHit hit;
    const Cell* cell = cellAt(x, z);
    if (!cell) return hit;
    for (const Segment& s : cell->segments) {
        const River& river = rivers_[s.river];
        const RiverNode &a = river.nodes[s.node], &b = river.nodes[s.node + 1];
        const float ex = b.x - a.x, ez = b.z - a.z, len2 = ex * ex + ez * ez;
        const float t = len2 > 0 ? std::clamp(((x - a.x) * ex + (z - a.z) * ez) / len2, 0.0f, 1.0f) : 0.0f;
        const float px = a.x + ex * t, pz = a.z + ez * t;
        const float d = std::hypot(x - px, z - pz);
        // Am breitesten Teil zählt der Rand: verglichen wird der Abstand zum Ufer, nicht zur Mitte
        const float width = lerpf(a.width, b.width, t);
        if (d - width * 0.5f < hit.distance - hit.width * 0.5f) {
            const float len = std::sqrt(len2);
            hit = {d, width, lerpf(a.level, b.level, t), len > 0 ? ex / len : 1.0f, len > 0 ? ez / len : 0.0f, &river};
        }
    }
    return hit;
}

int WaterSystem::nearestPerRiver(float x, float z, RiverHit* hits) const {
    int count = 0;
    const Cell* cell = cellAt(x, z);
    if (!cell) return 0;
    for (const Segment& s : cell->segments) {
        const River& river = rivers_[s.river];
        const RiverNode &a = river.nodes[s.node], &b = river.nodes[s.node + 1];
        const float ex = b.x - a.x, ez = b.z - a.z, len2 = ex * ex + ez * ez;
        const float t = len2 > 0 ? std::clamp(((x - a.x) * ex + (z - a.z) * ez) / len2, 0.0f, 1.0f) : 0.0f;
        const float d = std::hypot(x - a.x - ex * t, z - a.z - ez * t);
        const float width = lerpf(a.width, b.width, t);
        int slot = 0;
        while (slot < count && hits[slot].river != &river) ++slot;
        if (slot == count) {
            if (count == kMaxRivers) continue;
            hits[count++] = {};
        }
        RiverHit& hit = hits[slot];
        if (!hit.river || d - width * 0.5f < hit.distance - hit.width * 0.5f) {
            const float len = std::sqrt(len2);
            hit = {d, width, lerpf(a.level, b.level, t), len > 0 ? ex / len : 1.0f, len > 0 ? ez / len : 0.0f, &river};
        }
    }
    return count;
}

float WaterSystem::carve(float x, float z, float h) const {
    const Cell* cell = cellAt(x, z);
    if (!cell) return h;
    const float natural = h;
    bool nearLake = false;
    for (uint16_t i : cell->lakes) h = carveLake(lakes_[i], x, z, h, nearLake);
    h = carveRivers(*cell, x, z, h, nearLake);
    for (uint16_t i : cell->falls) h = carveFall(waterfalls_[i], x, z, h, natural);
    return h;
}

float WaterSystem::carveRivers(const Cell& cell, float x, float z, float h, bool nearLake) const {
    if (cell.segments.empty()) return h;
    // Jeder Fluss in Reichweite senkt das Gelände ab (das Kleinste gilt – an Mündungen braucht der Hauptfluss sein Bett
    // auch dort, wo der Zufluss näher ist); den Damm setzt nur der nächste
    RiverHit hits[kMaxRivers];
    const int count = nearestPerRiver(x, z, hits);
    const RiverHit* nearest = nullptr;
    float lowest = h;
    for (int k = 0; k < count; ++k) {
        const RiverHit& hit = hits[k];
        const float half = bedHalfWidth(hit.width), L = hit.level, reach = hit.river->bankReach();
        if (hit.distance >= reach) continue;
        if (!nearest || hit.distance - half < nearest->distance - bedHalfWidth(nearest->width)) nearest = &hit;
        if (hit.distance < half) {
            // Bett: in der Mitte am tiefsten (Parabel), am Rand auf Höhe des Spiegels
            const float u = hit.distance / half;
            lowest = std::min(lowest, L - hit.river->depth * (1.0f - u * u));
        } else {
            // Böschung: steigt vom Wasser an; weiter draußen wieder ins Gelände übergehen
            const float bank = L + 0.25f + (hit.distance - half) * 0.55f;
            lowest = std::min(lowest, lerpf(std::min(h, bank), h, smoothstep(reach * 0.75f, reach, hit.distance)));
        }
    }
    h = lowest;
    // Damm, wo das Gelände tiefer liegt als der Spiegel (sonst liefe das Wasser aus) – nicht am See und nicht im oder
    // am Wasser eines anderen Flusses (Mündung): dort stünde er als Wall im Wasser
    if (nearest) {
        const float half = bedHalfWidth(nearest->width);
        if (nearest->distance >= half && nearest->distance < half + 2.5f && !nearLake &&
            !nearOtherRiver(x, z, nearest->river, 3.0f))
            h = std::max(h, nearest->level + 0.2f);
    }
    return h;
}

float WaterSystem::levelAt(float x, float z) const {
    const Cell* cell = cellAt(x, z);
    if (!cell) return kNoWater;
    float level = kNoWater;
    for (uint16_t i : cell->lakes) {
        const Lake& l = lakes_[i];
        const float dx = x - l.x, dz = z - l.z;
        if (std::sqrt(dx * dx + dz * dz) < l.radiusAt(std::atan2(dz, dx)) + 3.0f) level = std::max(level, l.level);
    }
    if (!cell->segments.empty()) {
        const RiverHit hit = nearestRiver(x, z);
        if (hit.river && hit.distance < bedHalfWidth(hit.width) + 2.0f) level = std::max(level, hit.level);
    }
    return level;
}

float WaterSystem::lakeShore(float x, float z, float& level) const {
    float best = 1.0e9f;
    level = kNoWater;
    const Cell* cell = cellAt(x, z);
    if (!cell) return best;
    for (uint16_t i : cell->lakes) {
        const Lake& l = lakes_[i];
        const float dx = x - l.x, dz = z - l.z;
        if (const float d = std::sqrt(dx * dx + dz * dz) - l.radiusAt(std::atan2(dz, dx)); d < best) {
            best = d;
            level = l.level;
        }
    }
    return best;
}

float WaterSystem::shoreDistance(float x, float z) const {
    const Cell* cell = cellAt(x, z);
    float best = 1.0e9f;
    if (!cell) return best;
    for (uint16_t i : cell->lakes) {
        const Lake& l = lakes_[i];
        const float dx = x - l.x, dz = z - l.z;
        best = std::min(best, std::sqrt(dx * dx + dz * dz) - l.radiusAt(std::atan2(dz, dx)));
    }
    if (!cell->segments.empty()) {
        const RiverHit hit = nearestRiver(x, z);
        if (hit.river) best = std::min(best, hit.distance - bedHalfWidth(hit.width));
    }
    return best;
}

// Liegt (x, z) im Wasser eines anderen Flusses als self oder höchstens margin m daneben (gleich welcher größer ist)?
// An Mündungen soll der Damm des einen nicht das Bett des anderen absperren
bool WaterSystem::nearOtherRiver(float x, float z, const River* self, float margin) const {
    const Cell* cell = cellAt(x, z);
    if (!cell) return false;
    for (const Segment& s : cell->segments) {
        const River& river = rivers_[s.river];
        if (&river == self) continue;
        const RiverNode &a = river.nodes[s.node], &b = river.nodes[s.node + 1];
        const float ex = b.x - a.x, ez = b.z - a.z, len2 = ex * ex + ez * ez;
        const float t = len2 > 0 ? std::clamp(((x - a.x) * ex + (z - a.z) * ez) / len2, 0.0f, 1.0f) : 0.0f;
        if (std::hypot(x - a.x - ex * t, z - a.z - ez * t) < bedHalfWidth(a.width + (b.width - a.width) * t) + margin)
            return true;
    }
    return false;
}

// Wo ein Fluss in einen anderen mündet, zeichnet nur einer Wasser: der zuerst erzeugte. Erzeugt wird vom größten zum
// kleinsten, und Zuflüsse münden nur in schon vorhandene Flüsse – das Ziel hat also immer Vorrang (nach der Breite am
// Ende zu gehen ginge schief: ein Fluss ist an der Mündung oft breiter als das Stück des Hauptflusses dort)
bool WaterSystem::outranks(const River& a, const River& b) const { return &a < &b; }

bool WaterSystem::insideOtherWater(float x, float z, const River* self, bool lakes, float margin) const {
    const Cell* cell = cellAt(x, z);
    if (!cell) return false;
    if (lakes)
        for (uint16_t i : cell->lakes) {
            const Lake& l = lakes_[i];
            const float dx = x - l.x, dz = z - l.z;
            if (std::sqrt(dx * dx + dz * dz) < l.radiusAt(std::atan2(dz, dx)) - 1.0f) return true;
        }
    for (const Segment& s : cell->segments) {
        const River& river = rivers_[s.river];
        if (&river == self || (self && !outranks(river, *self))) continue;
        const RiverNode &a = river.nodes[s.node], &b = river.nodes[s.node + 1];
        const float ex = b.x - a.x, ez = b.z - a.z, len2 = ex * ex + ez * ez;
        const float t = len2 > 0 ? std::clamp(((x - a.x) * ex + (z - a.z) * ez) / len2, 0.0f, 1.0f) : 0.0f;
        if (std::hypot(x - a.x - ex * t, z - a.z - ez * t) < bedHalfWidth(a.width + (b.width - a.width) * t) + margin)
            return true;
    }
    return false;
}

void WaterSystem::flowAt(float x, float z, float& dirX, float& dirZ, float& speed) const {
    dirX = dirZ = speed = 0;
    const RiverHit hit = nearestRiver(x, z);
    if (!hit.river || hit.distance > bedHalfWidth(hit.width) + 1.0f) return;
    dirX = hit.dirX;
    dirZ = hit.dirZ;
    // Schneller, wo der Spiegel stärker fällt; Bäche plätschern, große Flüsse ziehen gemächlich
    const River& r = *hit.river;
    const float drop = (r.nodes.front().level - r.nodes.back().level) / ((float)r.nodes.size() * kRiverStep);
    speed = std::clamp(0.4f + drop * 60.0f, 0.4f, 2.5f);
}
