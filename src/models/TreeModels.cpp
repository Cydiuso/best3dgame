#include "models/TreeModels.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "world/Felling.h" // kStumpHeight
#include "math/Noise.h"
#include "math/Random.h"

namespace {

constexpr Vec3 kUp{0, 1, 0};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
Vec3 randomUnit(Random& rng) {
    float z = rng.range(-1.0f, 1.0f), a = rng.range(0.0f, 2.0f * kPi);
    float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return {r * std::cos(a), z, r * std::sin(a)};
}

Vec3 perpendicular(const Vec3& d) {
    Vec3 t = std::fabs(d.y) < 0.95f ? kUp : Vec3{1, 0, 0};
    return normalize(cross(t, d));
}

// Direction that deviates from dir by angle; azimuth picks where (around dir)
Vec3 deflect(const Vec3& dir, float angle, float azimuth) {
    Vec3 a = perpendicular(dir), b = cross(dir, a);
    return normalize(dir * std::cos(angle) + (a * std::cos(azimuth) + b * std::sin(azimuth)) * std::sin(angle));
}

Vec3 horizontal(const Vec3& v) { return normalize(Vec3{v.x, 0, v.z}); }

// ---------------------------------------------------------------------------
// Skeleton: branches as point sequences, leaves as cards
// ---------------------------------------------------------------------------
struct Node {
    Vec3  pos;
    float radius;
    float v; // length from the trunk foot (m), for the bark structure
};

struct Branch {
    std::vector<Node> nodes;
    int               level = 0;    // 0 = trunk
    bool              side = false; // level 0: another stem beside the trunk in the middle (PlantDef::stems)
    int               cut = -1;     // level 0: the node at the height of the cut face (splitTrunk)
};

struct Card {
    Vec3     center, u, v; // u, v = half edges; for twigs u points from the branch to the tip
    LeafShape kind;
};

// A frond (LeafShape::Fronds): a strip bent along its rib, folded a little like a roof
struct Frond {
    std::vector<Vec3> rib;
    Vec3              side;  // half its width, across
    float             light; // the lower ones lie in the shade of the others
};

struct Skeleton {
    std::vector<Branch> branches;
    std::vector<Card>   cards[kTreeLodCount];
    std::vector<Frond>  fronds;
    BarkPattern         bark = BarkPattern::Furrows;
    bool                bare = false;      // no leaves: nothing hides or shades the branches
    bool                roundTips = false; // PlantDef
    float               roots = 1, droop = 0;
    // Crown for occlusion and leaf normals: ellipsoid (from the cards) or cone (even tiers)
    bool  cone = false;
    float coneBase = 0, coneTop = 0, coneRadius = 0;
    // Far detail level: branches of level 2 thinner than this radius (m) are dropped. Under flat twigs all of them – they
    // lie under the cards there and were almost 90 % of the triangles of the far tree
    float farTwigRadius = 0.03f;
    Vec3  crownCenter, crownRadius{1, 1, 1};
};

struct BranchPoint {
    Vec3  pos, dir;
    float radius, v;
};

BranchPoint pointOn(const std::vector<Node>& n, float t) {
    float f = std::clamp(t, 0.0f, 1.0f) * (float)(n.size() - 1);
    size_t i = std::min((size_t)f, n.size() - 2);
    float k = f - (float)i;
    const Node& a = n[i];
    const Node& b = n[i + 1];
    return {a.pos + (b.pos - a.pos) * k, normalize(b.pos - a.pos), std::lerp(a.radius, b.radius, k),
            std::lerp(a.v, b.v, k)};
}

// Closes a branch with a short tip (otherwise you would look into the open tube) or, round, with a half sphere
void closeTip(Branch& b, bool round) {
    const Node last = b.nodes.back();
    const Node& prev = b.nodes[b.nodes.size() - 2];
    Vec3 d = normalize(last.pos - prev.pos);
    if (round) {
        for (float angle : {0.45f, 0.9f, 1.3f, 1.55f}) {
            const float out = last.radius * std::sin(angle);
            b.nodes.push_back({last.pos + d * out, std::max(last.radius * std::cos(angle), 0.002f), last.v + out});
        }
        return;
    }
    float extra = last.radius * 1.5f;
    b.nodes.push_back({last.pos + d * extra, 0.002f, last.v + extra});
}

// However a template combines its numbers: a model stays drawable (the species of the examples have about 100 to 400
// branches and 500 to 1500 cards)
constexpr size_t kMaxBranches = 3000, kMaxCards = 8000;
constexpr size_t kFrondCards = 12; // a frond counts as this many cards
bool full(const Skeleton& sk) {
    return sk.branches.size() >= kMaxBranches || sk.cards[0].size() + sk.fronds.size() * kFrondCards >= kMaxCards;
}

// The bare skeleton of a species: what its parts need to know of it
Skeleton startSkeleton(const PlantDef& p) {
    Skeleton sk;
    sk.bark = p.bark;
    sk.bare = p.leaf == LeafShape::None;
    sk.roundTips = p.roundTips;
    sk.roots = p.roots;
    sk.droop = p.droop;
    if (sk.bare) sk.farTwigRadius = 0; // nothing stands in for the twigs of a bare plant
    return sk;
}

// Rosette of long leaves around a point: the young ones upright in the middle, the older the farther they lean out and
// arch; the oldest hang (PlantDef::droop)
void addFronds(Skeleton& sk, Random& rng, const Vec3& center, const Vec3& outward, float length, int count) {
    constexpr int kSegments = 6;
    const Vec3 axis = normalize(outward * 0.6f + kUp);
    float azimuth = rng.range(0.0f, 2.0f * kPi);
    for (int k = 0; k < count; ++k) {
        const float age = ((float)k + rng.range(0.2f, 0.8f)) / (float)count;
        azimuth += 2.39996f + rng.range(-0.25f, 0.25f); // golden angle
        Vec3 d = deflect(axis, radians(std::lerp(14.0f, 80.0f + 30.0f * sk.droop, age)) * rng.range(0.9f, 1.1f), azimuth);
        const float L = length * std::lerp(0.72f, 1.0f, smoothstep(0.0f, 0.4f, age)) * rng.range(0.88f, 1.08f);
        const float roll = rng.range(-0.3f, 0.3f);
        const Vec3 across = normalize(cross(d, axis)), lift = cross(across, d);
        Frond frond{.side = (across * std::cos(roll) + lift * std::sin(roll)) * (L * 0.17f), .light = 1.0f - 0.35f * age};
        Vec3 pos = center;
        frond.rib.push_back(pos);
        for (int i = 1; i <= kSegments; ++i) {
            d = normalize(d - kUp * (sk.droop * 1.1f * (float)i / kSegments));
            pos = pos + d * (L / kSegments);
            frond.rib.push_back(pos);
        }
        sk.fronds.push_back(std::move(frond));
    }
}

// Cluster of several cards in different positions; for the far level two large crossed cards
void addCluster(Skeleton& sk, Random& rng, const Vec3& center, const Vec3& outward, float size, int cards,
                LeafShape kind, float lod1Chance) {
    if (kind == LeafShape::None) return;
    if (kind == LeafShape::Fronds) return addFronds(sk, rng, center, outward, size, cards * 2);
    for (int i = 0; i < cards; ++i) {
        Vec3 c = center + randomUnit(rng) * (size * 0.35f);
        Vec3 n = normalize(randomUnit(rng) + outward * 0.5f + kUp * 0.6f);
        Vec3 a = perpendicular(n), b = cross(n, a);
        float ang = rng.range(0.0f, 2.0f * kPi);
        Vec3 u = a * std::cos(ang) + b * std::sin(ang);
        Vec3 v = cross(n, u);
        float h = size * 0.5f * rng.range(0.8f, 1.15f);
        sk.cards[0].push_back({c, u * h, v * h, kind});
    }
    if (rng.uniform() < lod1Chance) {
        Vec3 n1 = normalize(outward + kUp * 0.8f + randomUnit(rng) * 0.4f);
        Vec3 u1 = perpendicular(n1), v1 = cross(n1, u1);
        Vec3 n2 = normalize(cross(n1, randomUnit(rng)));
        Vec3 u2 = perpendicular(n2), v2 = cross(n2, u2);
        float h = size * 1.05f;
        sk.cards[1].push_back({center, u1 * h, v1 * h, kind});
        sk.cards[1].push_back({center, u2 * h * 0.85f, v2 * h * 0.85f, kind});
    }
}

// ---------------------------------------------------------------------------
// PlantGrowth::Forking: recursive growth (trunk -> branches -> side branches -> twigs)
// ---------------------------------------------------------------------------
float meanTrunk(const PlantDef& p) { return (p.trunkMin + p.trunkMax) * 0.5f; }

// Where one of several stems comes out of the ground (PlantDef::stems): 0 is the one in the middle
struct StemPlace {
    Vec3  foot{}, lean{}; // lean: m sideways per m of height
    float size = 1;       // of its length and thickness
};
StemPlace placeStem(Random& rng, const PlantDef& p, int stem) {
    if (stem == 0) return {};
    const float azimuth = ((float)stem + rng.range(-0.25f, 0.25f)) * 2.0f * kPi / (float)(p.stems - 1);
    const Vec3 out{std::cos(azimuth), 0, std::sin(azimuth)};
    return {out * (p.trunkRadius * rng.range(1.0f, 2.4f)), out * std::tan(radians(p.stemSpread * rng.range(0.55f, 1.0f))),
            rng.range(0.66f, 0.96f)};
}

// PlantDef::turnUp: the direction of a branch that left the trunk in direction `dir`, at the share t of its length
Vec3 turnedUp(const Vec3& dir, float turnUp, float t) {
    return normalize(dir + (kUp - dir) * (turnUp * smoothstep(0.1f, 0.55f, t)));
}

// What sprouts out of a branch of the level (0 = trunk): how many, from which share of its length on, at which angle
// (radians) and how long as a share of it
struct Sprouts {
    int   count;
    float start, angle, angleTop, length;
};
Sprouts sproutsOf(const PlantDef& p, int level) {
    if (level == 0) return {p.branches, p.crownStart, radians(p.branchAngle), radians(p.branchAngleTop), p.branchLength};
    if (level == 1) return {p.sideBranches, p.sideStart, radians(p.sideAngle), radians(p.sideAngle), p.sideLength};
    if (level == 2) return {p.twigs, p.twigStart, radians(p.twigAngle), radians(p.twigAngle), p.twigLength};
    return {};
}

void grow(Skeleton& sk, Random& rng, const PlantDef& p, Vec3 pos, Vec3 dir, float length, float radius, float v,
          int level) {
    if (level > 0 && full(sk)) return;
    Branch b;
    b.level = level;
    constexpr int kSegments[4] = {0, 6, 4, 3};
    constexpr float kGnarl[4] = {0, 1.0f, 1.4f, 1.75f}; // thinner ones are more crooked
    const bool turning = level > 0 && p.turnUp > 0; // (the bend needs a few more points)
    const int segs = level > 0       ? kSegments[level] + (turning ? 3 : 0)
                     : p.stems > 1 ? std::clamp((int)std::lround(3.5f + meanTrunk(p)), 4, 12) // (many and mostly short)
                                   : std::clamp((int)std::lround(8.6f + 0.31f * meanTrunk(p)), 6, 16);
    const float tip = level == 0 ? p.trunkTip : p.branchTip;
    const float gnarl = level == 0 ? p.crooked : p.gnarl * kGnarl[level];
    Vec3 d = dir;
    b.nodes.push_back({pos, radius, v});
    for (int i = 1; i <= segs; ++i) {
        float t = (float)i / segs;
        Vec3 bend = randomUnit(rng) * gnarl + kUp * p.rise - kUp * (p.droop * t * (float)level / 3.0f);
        d = normalize((turning ? turnedUp(dir, p.turnUp, t) : d) + bend);
        pos = pos + d * (length / segs);
        v += length / segs;
        b.nodes.push_back({pos, std::max(radius * (1.0f - t * (1.0f - tip)), 0.006f), v});
    }

    const Sprouts sprouts = sproutsOf(p, level);
    if (sprouts.count > 0) {
        int n = sprouts.count + (rng.uniform() < 0.5f ? 1 : 0) - (level > 0 && rng.uniform() < 0.3f ? 1 : 0);
        float azimuth = rng.range(0.0f, 2.0f * kPi);
        const float start = sprouts.start;
        for (int k = 0; k < n; ++k) {
            const float along = ((float)k + rng.range(0.2f, 0.9f)) / (float)n; // 0 at the lowest, 1 at the tip
            float t = start + (1.0f - start) * along;
            BranchPoint at = pointOn(b.nodes, t);
            azimuth += 2.39996f + rng.range(-0.3f, 0.3f); // golden angle: branches spread all around
            const float angle = sprouts.angle + (sprouts.angleTop - sprouts.angle) * along;
            Vec3 cdir = deflect(at.dir, angle * rng.range(0.8f, 1.2f), azimuth);
            float clen = length * sprouts.length * (1.0f - p.taper * (t - start)) * rng.range(0.8f, 1.15f);
            float crad = at.radius * p.branchThickness * rng.range(0.85f, 1.1f);
            grow(sk, rng, p, at.pos, cdir, clen, crad, at.v, level + 1);
        }
    }

    // Leaves on the outer twigs (without twigs: at the ends of what there is)
    const Vec3 tipPos = b.nodes.back().pos;
    const Vec3 outward = horizontal(tipPos + d * 0.01f);
    if (level == 3) {
        addCluster(sk, rng, tipPos, outward, p.leafSize, p.leafCards, p.leaf, 1.0f);
        BranchPoint mid = pointOn(b.nodes, 0.45f);
        if (p.leaf != LeafShape::Fronds) // (a rosette sits at an end)
            addCluster(sk, rng, mid.pos, outward, p.leafSize * 0.8f, std::max(2, p.leafCards - 3), p.leaf, 0.5f);
    } else if (level == 2 || (level == 1 && sprouts.count == 0)) {
        addCluster(sk, rng, tipPos, outward, p.leafSize * 0.9f, p.leafCards, p.leaf, 1.0f);
    } else if (level == 0 && (p.leafTop || p.branches == 0)) {
        addCluster(sk, rng, tipPos, kUp, p.leafSize, p.leafCards + (p.leaf == LeafShape::Fronds ? 0 : 2), p.leaf, 1.0f);
    }
    if (level <= 1 || p.roundTips) closeTip(b, p.roundTips);
    sk.branches.push_back(std::move(b));
}

Skeleton growForking(Random& rng, const PlantDef& p) {
    Skeleton sk = startSkeleton(p);
    const float length = rng.range(p.trunkMin, p.trunkMax);
    const float lean = std::tan(radians(p.lean));
    Vec3 dir = normalize(kUp + Vec3{rng.range(-1.0f, 1.0f), 0, rng.range(-1.0f, 1.0f)} * lean);
    grow(sk, rng, p, Vec3{0, -0.4f, 0}, dir, length + 0.4f, p.trunkRadius, 0.0f, 0);
    for (int stem = 1; stem < p.stems; ++stem) {
        const StemPlace at = placeStem(rng, p, stem);
        grow(sk, rng, p, at.foot + Vec3{0, -0.4f, 0}, normalize(kUp + at.lean),
             rng.range(p.trunkMin, p.trunkMax) * at.size + 0.4f, p.trunkRadius * at.size, 0.0f, 0);
        sk.branches.back().side = true; // (a branch comes after what grows out of it)
    }
    return sk;
}

// ---------------------------------------------------------------------------
// PlantGrowth::Tiers: tiers of branches around a straight trunk
// ---------------------------------------------------------------------------
Branch straightTrunk(Random& rng, const PlantDef& p, const StemPlace& at, float height) {
    Branch trunk;
    const int segs = 14;
    const float lean = std::tan(radians(p.lean));
    const float lx = rng.range(-lean, lean), lz = rng.range(-lean, lean);
    const float phase = rng.range(0.0f, 2.0f * kPi);
    for (int i = 0; i <= segs; ++i) {
        float t = (float)i / segs;
        float y = -0.4f + (height + 0.4f) * t;
        Vec3 pos{lx * y + std::sin(t * kPi * 1.3f + phase) * p.crooked * t, y,
                 lz * y + std::cos(t * kPi * 1.1f + phase) * p.crooked * t};
        pos = pos + at.foot + at.lean * y;
        const float radius = std::lerp(std::pow(1.0f - t, 0.85f), 1.0f, p.trunkTip) * p.trunkRadius * at.size;
        trunk.nodes.push_back({pos, radius + 0.008f, y + 0.4f});
    }
    return trunk;
}

Vec3 trunkAt(const Branch& trunk, float y, float* radius = nullptr, float* v = nullptr) {
    const Node& first = trunk.nodes.front();
    const Node& last = trunk.nodes.back();
    BranchPoint p = pointOn(trunk.nodes, (y - first.pos.y) / (last.pos.y - first.pos.y));
    if (radius) *radius = p.radius;
    if (v) *v = p.v;
    return p.pos;
}

// Flat twigs (LeafShape::Twigs) along a branch of the length: cards on it with a slight tilt, steeper ones on long
// branches; rel 1 = lowest tier, 0 = tip. far: one card over the whole branch is enough, crossed: with a second one
void addTwigCards(Skeleton& sk, Random& rng, const PlantDef& p, const Branch& b, float length, float rel, bool crossed) {
    const int m = std::max(1, (int)std::round(length / 0.75f));
    for (int i = 0; i < m; ++i) {
        BranchPoint at = pointOn(b.nodes, ((float)i + 0.5f) / (float)m);
        Vec3 side = normalize(cross(kUp, at.dir));
        Vec3 lift = cross(at.dir, side);
        float roll = rng.range(-0.35f, 0.35f);
        Vec3 across = side * std::cos(roll) + lift * std::sin(roll);
        float halfLen = length / (2.0f * (float)m) * 1.25f + 0.12f;
        float halfWid = (0.38f + 0.2f * rel) * p.leafSize;
        sk.cards[0].push_back({at.pos + at.dir * 0.05f, at.dir * halfLen, across * halfWid, p.leaf});
        if (length > 0.6f) {
            for (float tilt : {1.1f, -1.1f}) {
                Vec3 steep = side * std::cos(tilt) + lift * std::sin(tilt);
                sk.cards[0].push_back({at.pos - lift * 0.08f, at.dir * halfLen * 0.9f, steep * halfWid * 0.6f, p.leaf});
            }
        }
    }
    // Far level: one card over the whole branch, only for every second branch (wider instead)
    BranchPoint at = pointOn(b.nodes, 0.55f);
    Vec3 side = normalize(cross(kUp, at.dir));
    Vec3 lift = cross(at.dir, side);
    Vec3 across = side * std::cos(0.25f) + lift * std::sin(0.25f);
    const float halfWid = (0.65f + 0.35f * rel) * p.leafSize;
    sk.cards[1].push_back({at.pos, at.dir * (length * 0.6f + 0.2f), across * halfWid, p.leaf});
    if (crossed && length > 0.8f) { // crossed diagonally so the tree looks dense from the side
        Vec3 steep = side * std::cos(1.1f) + lift * std::sin(1.1f);
        sk.cards[1].push_back({at.pos, at.dir * (length * 0.55f + 0.2f), steep * halfWid * 0.6f, p.leaf});
    }
}

void growTieredStem(Skeleton& sk, Random& rng, const PlantDef& p, const StemPlace& place) {
    const float mean = meanTrunk(p) * place.size;
    const float H = rng.range(p.trunkMin, p.trunkMax) * place.size;
    // (when the start of the crown is drawn makes no difference to a new species, but the shapes of those the examples
    // have hang on the order of the random numbers)
    float base = mean * p.crownStart;
    if (p.evenTiers) base += rng.range(0.0f, mean * p.crownSpread);
    const size_t trunkIndex = sk.branches.size();
    sk.branches.push_back(straightTrunk(rng, p, place, H));
    const Branch trunk = sk.branches.back();
    if (!p.evenTiers) base = H * rng.range(p.crownStart, p.crownStart + p.crownSpread);
    base = std::min(base, H * 0.9f);
    const bool flat = p.leaf == LeafShape::Twigs; // the leaves lie along the branches; otherwise clusters at their ends
    // Without an even arrangement everything varies a little more
    const float jitter = p.evenTiers ? 0.15f : 0.2f;
    const float longest = mean * p.branchLength, thickest = p.trunkRadius * place.size * p.branchThickness;
    const float stepY = std::max(p.tierSpacing, 0.1f);

    float phase = rng.range(0.0f, 2.0f * kPi);
    int tier = 0;
    for (float y = base; p.branches > 0 && y < H - std::max(0.35f, 0.625f * stepY) && !full(sk); y += stepY * rng.range(1.0f - jitter, 1.0f + jitter), ++tier) {
        const float rel = (H - y) / (H - base); // 1 at the bottom, 0 at the top
        // (up to two more than named; an even tier near the tip has fewer: they would lie on top of each other)
        const int n = p.evenTiers && rel <= 0.15f ? std::max(p.branches - 1, 1) : p.branches + (int)(rng.uniform() * 3.0f);
        if (p.evenTiers) phase += 0.6f;
        float trunkRadius = 0, trunkV = 0;
        const Vec3 origin = trunkAt(trunk, y, &trunkRadius, &trunkV);
        const float angle = radians(std::lerp(p.branchAngleTop, p.branchAngle, rel));
        const float sag = p.rise - p.droop * rel; // the lower ones hang more
        for (int k = 0; k < n; ++k) {
            float az;
            if (p.evenTiers) az = phase + (float)k * 2.0f * kPi / (float)n + rng.range(-0.25f, 0.25f);
            else az = phase += 2.39996f + rng.range(-0.3f, 0.3f); // golden angle
            const float share = 1.0f - p.taper * (1.0f - std::pow(rel, p.crownCurve));
            const float L = longest * share * (p.evenTiers ? rng.range(0.85f, 1.1f) : rng.range(0.8f, 1.15f));
            Vec3 d = p.evenTiers ? Vec3{std::cos(az) * std::sin(angle), std::cos(angle), std::sin(az) * std::sin(angle)}
                                 : deflect(kUp, angle, az);

            Branch b;
            b.level = flat ? 2 : 1;
            const bool turning = p.turnUp > 0;
            const int segs = (flat ? 4 : 5) + (turning ? 3 : 0);
            const float shrink = flat ? 0.8f / (float)segs : (1.0f - p.branchTip) / (float)segs;
            const float thinnest = flat ? 0.005f : 0.008f;
            const Vec3 leaving = d;
            const float r0 = thickest * (0.286f + 0.714f * std::sqrt(L / 3.0f));
            Vec3 pos = origin;
            float v = trunkV;
            b.nodes.push_back({pos, r0, v});
            for (int i = 1; i <= segs; ++i) {
                if (turning) d = turnedUp(leaving, p.turnUp, (float)i / (float)segs);
                d = normalize(d + kUp * (i == segs && p.tipsUp > 0 ? p.tipsUp : sag) + randomUnit(rng) * p.gnarl);
                pos = pos + d * (L / (float)segs);
                v += L / (float)segs;
                b.nodes.push_back({pos, std::max(r0 * (1.0f - shrink * (float)i), thinnest), v});
            }
            if (flat) {
                addTwigCards(sk, rng, p, b, L, rel, k % 2 == (tier & 1));
                sk.branches.push_back(std::move(b));
                continue;
            }
            // Side branches with clusters
            const int sides = p.sideBranches > 0 ? p.sideBranches + (int)(rng.uniform() * 2.0f) : 0;
            for (int s = 0; s < sides; ++s) {
                BranchPoint at = pointOn(b.nodes, rng.range(std::min(p.sideStart, 0.9f), 0.9f));
                Vec3 sd = deflect(at.dir, radians(p.sideAngle), rng.range(0.0f, 2.0f * kPi));
                Branch sb;
                sb.level = 2;
                Vec3 sp = at.pos;
                float sv = at.v;
                float sl = L * p.sideLength * rng.range(0.7f, 1.1f);
                sb.nodes.push_back({sp, at.radius * 0.6f, sv});
                for (int i = 1; i <= 3; ++i) {
                    sd = normalize(sd + randomUnit(rng) * (p.gnarl * 1.2f) + kUp * (sag * 1.25f));
                    sp = sp + sd * (sl / 3.0f);
                    sv += sl / 3.0f;
                    sb.nodes.push_back({sp, std::max(at.radius * 0.6f * (1.0f - 0.25f * i), 0.006f), sv});
                }
                addCluster(sk, rng, sp, horizontal(sp), p.leafSize * 0.92f, std::max(p.leafCards - 1, 2), p.leaf, 1.0f);
                if (p.roundTips) closeTip(sb, true);
                sk.branches.push_back(std::move(sb));
            }
            addCluster(sk, rng, pos, horizontal(pos), p.leafSize, p.leafCards, p.leaf, 1.0f);
            closeTip(b, p.roundTips);
            sk.branches.push_back(std::move(b));
        }
    }

    if (p.leafTop && flat) { // the tip: two crossed upright cards
        const Vec3 top = trunkAt(trunk, H - 0.45f);
        for (int lod = 0; lod < kTreeLodCount; ++lod) {
            sk.cards[lod].push_back({top, kUp * 0.6f, Vec3{0.3f, 0, 0}, p.leaf});
            sk.cards[lod].push_back({top, kUp * 0.6f, Vec3{0, 0, 0.3f}, p.leaf});
        }
    } else if (p.leafTop || p.branches == 0) {
        addCluster(sk, rng, trunk.nodes.back().pos, kUp, p.leafSize * 0.92f, std::max(p.leafCards - 2, 2), p.leaf, 1.0f);
    }

    // Dead branch stubs below the crown, from 2.5 m up (nobody gets caught in them)
    const int stubs = p.stubs > 0 && base > 3.0f ? p.stubs + (int)(rng.uniform() * 5.0f) : 0;
    for (int i = 0; i < stubs; ++i) {
        float y = rng.range(2.5f, base - 0.3f);
        float r = 0, v = 0;
        Vec3 origin = trunkAt(trunk, y, &r, &v);
        Vec3 d = deflect(kUp, rng.range(1.2f, 1.6f), rng.range(0.0f, 2.0f * kPi));
        float L = rng.range(0.25f, 0.7f);
        Branch b;
        b.level = 3;
        b.nodes.push_back({origin, 0.03f, v});
        b.nodes.push_back({origin + d * (L * 0.6f), 0.02f, v + L * 0.6f});
        b.nodes.push_back({origin + d * L, 0.006f, v + L});
        sk.branches.push_back(std::move(b));
    }

    // The branches under flat twigs are hidden by them: leave them out in the distance
    if (flat) sk.farTwigRadius = 0.06f;
    sk.cone = p.evenTiers && p.stems == 1 && p.branches > 0;
    sk.coneBase = base;
    sk.coneTop = H;
    sk.coneRadius = longest * 0.985f;
    if (p.roundTips) closeTip(sk.branches[trunkIndex], true);
}

Skeleton growTiers(Random& rng, const PlantDef& p) {
    Skeleton sk = startSkeleton(p);
    for (int stem = 0; stem < std::max(p.stems, 1); ++stem) {
        const size_t trunk = sk.branches.size();
        growTieredStem(sk, rng, p, placeStem(rng, p, stem));
        sk.branches[trunk].side = stem > 0;
    }
    return sk;
}

// ---------------------------------------------------------------------------
// Mesh generation
// ---------------------------------------------------------------------------
void fitCrown(Skeleton& sk) {
    if (sk.cards[0].empty() && sk.fronds.empty()) return;
    Vec3 lo = sk.fronds.empty() ? sk.cards[0].front().center : sk.fronds.front().rib.front(), hi = lo;
    const auto enclose = [&](const Vec3& p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    };
    for (const Card& c : sk.cards[0]) enclose(c.center);
    for (const Frond& f : sk.fronds)
        for (const Vec3& p : f.rib) enclose(p);
    sk.crownCenter = (lo + hi) * 0.5f;
    Vec3 r = (hi - lo) * 0.5f;
    sk.crownRadius = {std::max(r.x, 0.8f), std::max(r.y, 0.8f), std::max(r.z, 0.8f)};
}

// 0 = deep in the crown (dark), 1 = outside
float crownExposure(const Skeleton& sk, const Vec3& p) {
    if (sk.bare) return 1;
    if (sk.cone) {
        float h = (p.y - sk.coneBase) / (sk.coneTop - sk.coneBase);
        if (h < 0) return 0.75f;
        float local = std::max(sk.coneRadius * (1.0f - h), 0.35f);
        float rel = std::sqrt(p.x * p.x + p.z * p.z) / local;
        return (0.3f + 0.7f * smoothstep(0.1f, 1.0f, rel)) * (0.7f + 0.3f * std::min(h, 1.0f));
    }
    Vec3 d = p - sk.crownCenter;
    d = {d.x / sk.crownRadius.x, d.y / sk.crownRadius.y, d.z / sk.crownRadius.z};
    float rel = length(d);
    float ao = 0.3f + 0.7f * smoothstep(0.15f, 1.0f, rel);
    return std::clamp(ao * (0.8f + 0.2f * std::clamp(d.y * 0.5f + 0.5f, 0.0f, 1.0f)), 0.2f, 1.0f);
}

Vec3 crownOutward(const Skeleton& sk, const Vec3& p) {
    if (sk.cone) return normalize(horizontal(p) + kUp * 0.45f);
    Vec3 d = p - sk.crownCenter;
    return normalize(Vec3{d.x / sk.crownRadius.x, d.y / sk.crownRadius.y, d.z / sk.crownRadius.z});
}

// Sides per ring by detail level and branch level (0 = omit the branch)
constexpr int kSides[kTreeLodCount][4] = {{10, 7, 5, 3}, {6, 4, 3, 0}};
constexpr int kBareFarSides[4] = {6, 4, 3, 3}; // without leaves that hide them, in the distance
constexpr float kFurrowSpacing = 0.12f; // m between two bark furrows

// Bark furrows or ribs around a branch: a whole number, so the bark is seamless
int periodsAround(const Skeleton& sk, const Branch& b) {
    const int periods = (int)std::round(2.0f * kPi * b.nodes.front().radius / kFurrowSpacing);
    return sk.bark == BarkPattern::Ribs ? std::clamp(periods, 5, 16) : std::max(periods, 1);
}
// Ribs are modelled from close by: a ridge and a groove each. Not those of thin twigs, a plant may have hundreds
bool modelledRibs(const Skeleton& sk, const Branch& b, int lod) { return sk.bark == BarkPattern::Ribs && lod == 0 && b.level <= 1; }
int sidesOf(const Skeleton& sk, const Branch& b, int lod) {
    if (modelledRibs(sk, b, lod)) return 2 * periodsAround(sk, b);
    return sk.bare && lod == 1 ? kBareFarSides[b.level] : kSides[lod][b.level];
}

// Appends the rings of a branch to mesh.vertices and the triangles to indices. For the trunk (splitNode >= 0) the
// sections below node splitNode go to lowerIndices instead, and *splitRing is the first vertex of the ring at this node
// (for the cut faces).
void emitBranch(MeshData& mesh, std::vector<uint32_t>& indices, const Skeleton& sk, const Branch& b, int lod,
                int splitNode = -1, std::vector<uint32_t>* lowerIndices = nullptr, uint32_t* splitRing = nullptr) {
    const int sides = sidesOf(sk, b, lod);
    if (sides == 0) return;
    if (lod == 1 && b.level == 2 && b.nodes.front().radius < sk.farTwigRadius) return;
    // Far detail level: branches only with every second ring (from 45 m on the bend in between cannot be seen; halves
    // their triangles). The trunk keeps all – cut face and root flare hang on its rings
    std::vector<size_t> rings;
    const size_t step = lod == 1 && sk.bare && b.level >= 2                  ? b.nodes.size() - 1
                        : lod == 1 && b.level > 0 && b.nodes.size() > 3 ? 2
                                                                         : 1;
    for (size_t i = 0; i < b.nodes.size(); i += step) rings.push_back(i);
    if (rings.back() != b.nodes.size() - 1) rings.push_back(b.nodes.size() - 1);

    // Periods around the circumference: whole numbers so the bark is seamless at the seam
    const float K = (float)periodsAround(sk, b);
    const bool ridges = modelledRibs(sk, b, lod);
    const float barkCode = 2.0f * (float)sk.bark;
    const size_t n = rings.size();
    const uint32_t base = (uint32_t)mesh.vertices.size();
    const float flarePhase = b.nodes.front().pos.x * 13.0f;

    Vec3 a{};
    for (size_t i = 0; i < n; ++i) {
        const Node& node = b.nodes[rings[i]];
        Vec3 t = normalize(b.nodes[rings[std::min(i + 1, n - 1)]].pos - b.nodes[rings[i > 0 ? i - 1 : 0]].pos);
        // Carry the frame along (parallel transport) so the rings do not twist
        a = i == 0 ? perpendicular(t) : normalize(a - t * dot(a, t));
        Vec3 bb = cross(t, a);
        float h = node.pos.y + 0.4f; // height above the trunk foot (only meaningful for the trunk)
        float exposure = crownExposure(sk, node.pos);
        if (b.level == 0) exposure = std::min(exposure, sk.bare ? 0.75f + 0.25f * smoothstep(0.0f, 0.8f, h)
                                                                : 0.55f + 0.45f * smoothstep(0.0f, 1.8f, h));
        // At a round end the surface turns towards the tip
        float slope = 0;
        if (sk.roundTips) {
            const Node& before = b.nodes[rings[i > 0 ? i - 1 : 0]];
            const Node& after = b.nodes[rings[std::min(i + 1, n - 1)]];
            slope = (after.radius - before.radius) / std::max(length(after.pos - before.pos), 1e-3f);
        }
        for (int j = 0; j <= sides; ++j) {
            float th = 2.0f * kPi * (float)j / (float)sides;
            Vec3 dir = a * std::cos(th) + bb * std::sin(th);
            float r = node.radius;
            if (ridges && j % 2 == 0) r *= 0.86f; // the grooves, where bark.frag draws them
            if (sk.bare && lod == 1 && b.level >= 2) r = std::max(r, 0.014f); // (thinner ones would flicker)
            if (b.level == 0) { // root flare: wider at the bottom, with root ribs
                float flare = std::exp(-std::max(h - 0.2f, 0.0f) * 2.2f) * sk.roots;
                r *= 1.0f + flare * (0.35f + 0.3f * std::sin(5.0f * th + flarePhase));
            }
            float u = (float)j / (float)sides;
            mesh.vertices.push_back({node.pos + dir * r, slope != 0 ? normalize(dir - t * slope) : dir,
                                     Vec3{K + std::min(u, 0.999f), node.v, barkCode + exposure}});
        }
    }
    const uint32_t ring = (uint32_t)sides + 1;
    if (splitRing) *splitRing = base + (uint32_t)std::max(splitNode, 0) * ring;
    for (uint32_t i = 0; i + 1 < n; ++i) {
        std::vector<uint32_t>& out = (int)i < splitNode && lowerIndices ? *lowerIndices : indices;
        for (uint32_t j = 0; j < (uint32_t)sides; ++j) {
            uint32_t p0 = base + i * ring + j, p1 = p0 + 1, q0 = p0 + ring, q1 = q0 + 1;
            out.insert(out.end(), {p0, q0, p1, p1, q0, q1});
        }
    }
}

// Cut face: fan from the vertices of a trunk ring (ring = first vertex, sides + 1 pieces, the last one twice), normal
// up (stump) or down (felled trunk)
void emitCutFace(MeshData& mesh, std::vector<uint32_t>& indices, uint32_t ring, int sides, bool up) {
    Vec3 center{};
    for (int j = 0; j < sides; ++j) center = center + mesh.vertices[ring + (uint32_t)j].position;
    center = center * (1.0f / (float)sides);
    float radius = 0;
    for (int j = 0; j < sides; ++j) radius = std::max(radius, length(mesh.vertices[ring + (uint32_t)j].position - center));

    const Vec3 normal = up ? kUp : -kUp;
    const float code = 2.0f * (float)BarkPattern::Cut + 1.0f;
    const uint32_t base = (uint32_t)mesh.vertices.size();
    mesh.vertices.push_back({center, normal, Vec3{0, radius, code}});
    for (int j = 0; j <= sides; ++j) {
        const Vec3 p = mesh.vertices[ring + (uint32_t)j].position;
        mesh.vertices.push_back({p, normal, Vec3{length(p - center) / radius, radius, code}});
    }
    for (uint32_t j = 0; j < (uint32_t)sides; ++j) {
        const uint32_t a = base + 1 + j, b = a + 1;
        if (up) indices.insert(indices.end(), {base, b, a});
        else indices.insert(indices.end(), {base, a, b});
    }
}

// Inserts a node into the trunk exactly at the height of the cut face; returns its index
int splitTrunk(Branch& trunk, float cutHeight) {
    std::vector<Node>& n = trunk.nodes;
    for (size_t i = 0; i + 1 < n.size(); ++i) {
        if (n[i + 1].pos.y < cutHeight) continue;
        if (std::abs(n[i + 1].pos.y - cutHeight) < 0.02f) return (int)i + 1;
        const float k = (cutHeight - n[i].pos.y) / (n[i + 1].pos.y - n[i].pos.y);
        const Node mid{n[i].pos + (n[i + 1].pos - n[i].pos) * k, std::lerp(n[i].radius, n[i + 1].radius, k),
                       std::lerp(n[i].v, n[i + 1].v, k)};
        n.insert(n.begin() + (ptrdiff_t)i + 1, mid);
        return (int)i + 1;
    }
    return -1;
}

void emitCard(MeshData& mesh, const Skeleton& sk, const Card& c) {
    const Vec3 cardNormal = normalize(cross(c.u, c.v));
    const float kindCode = 2.0f * (float)(kLeafKindBase + (int)c.kind);
    const uint32_t base = (uint32_t)mesh.vertices.size();
    const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (const auto& k : corners) {
        Vec3 p = c.center + c.u * k[0] + c.v * k[1];
        Vec3 out = crownOutward(sk, p);
        Vec3 facing = dot(cardNormal, out) < 0 ? -cardNormal : cardNormal;
        Vec3 n = normalize(out * 0.75f + facing * 0.3f + kUp * 0.15f);
        mesh.vertices.push_back({p, n, Vec3{k[0], k[1], kindCode + crownExposure(sk, p)}});
    }
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

// A frond as a strip of quads along its rib, three points across: the rib lies higher than both edges
void emitFrond(MeshData& mesh, const Skeleton& sk, const Frond& f, int lod) {
    const size_t step = lod == 0 ? 1 : 2, last = f.rib.size() - 1;
    const float code = 2.0f * (float)(kLeafKindBase + (int)LeafShape::Fronds);
    const uint32_t base = (uint32_t)mesh.vertices.size();
    uint32_t rows = 0;
    for (size_t i = 0; i <= last; i += step, ++rows) {
        const float t = (float)i / (float)last;
        const Vec3 along = normalize(f.rib[std::min(i + 1, last)] - f.rib[i > 0 ? i - 1 : 0]);
        const Vec3 side = f.side - along * dot(f.side, along);
        Vec3 lift = normalize(cross(side, along));
        if (dot(lift, crownOutward(sk, f.rib[i]) + kUp) < 0) lift = -lift; // the upper side
        const float light = f.light * std::lerp(0.45f, 1.0f, smoothstep(0.0f, 0.45f, t));
        for (int k = -1; k <= 1; ++k) {
            const Vec3 fold = k == 0 ? Vec3{} : side * (float)k - lift * (length(side) * 0.42f);
            const Vec3 normal = normalize(lift + side * ((float)k * 0.5f / std::max(length(side), 1e-4f)) + kUp * 0.2f);
            mesh.vertices.push_back({f.rib[i] + fold, normal, Vec3{t * 2.0f - 1.0f, (float)k, code + light}});
        }
    }
    for (uint32_t row = 0; row + 1 < rows; ++row)
        for (uint32_t k = 0; k < 2; ++k) {
            const uint32_t a = base + row * 3 + k, b = a + 3;
            mesh.indices.insert(mesh.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
}

TreeModelRanges emitModel(MeshData& mesh, Skeleton& sk) {
    fitCrown(sk);
    TreeModelRanges ranges;
    ranges.cutHeight = kStumpHeight;
    for (Branch& b : sk.branches)
        if (b.level == 0) b.cut = splitTrunk(b, kStumpHeight);

    for (int lod = 0; lod < kTreeLodCount; ++lod) {
        // First all vertices; collect triangles separately so stump and rest lie directly after each other
        // Main trunk above the cut face and branches separately: a felled trunk rolls alone (physics), the branches
        // stay lying with the leaves (TreeData.h) - and with them the other stems of the plant
        struct Cut {
            uint32_t ring;
            int      sides;
            bool     side;
        };
        std::vector<Cut> cuts;
        std::vector<uint32_t> lower, trunkUpper, branches;
        int twig = 0;
        for (const Branch& b : sk.branches) {
            if (lod == 1 && sk.bare && b.level == 3 && twig++ % 2) continue; // of the bare twigs every second is enough
            const bool stem = b.cut >= 0;
            uint32_t ring = 0;
            emitBranch(mesh, b.level == 0 && !b.side ? trunkUpper : branches, sk, b, lod, b.cut,
                       stem ? &lower : nullptr, stem ? &ring : nullptr);
            if (stem) cuts.push_back({ring, sidesOf(sk, b, lod), b.side});
        }
        for (const Cut& c : cuts) {
            emitCutFace(mesh, lower, c.ring, c.sides, true);
            emitCutFace(mesh, c.side ? branches : trunkUpper, c.ring, c.sides, false);
        }
        ranges.stump[lod] = {(uint32_t)mesh.indices.size(), (uint32_t)lower.size(), 0};
        mesh.indices.insert(mesh.indices.end(), lower.begin(), lower.end());
        ranges.trunk[lod] = {(uint32_t)mesh.indices.size(), (uint32_t)trunkUpper.size(), 0};
        mesh.indices.insert(mesh.indices.end(), trunkUpper.begin(), trunkUpper.end());
        ranges.branches[lod] = {(uint32_t)mesh.indices.size(), (uint32_t)branches.size(), 0};
        mesh.indices.insert(mesh.indices.end(), branches.begin(), branches.end());
        ranges.upper[lod] = {ranges.trunk[lod].firstIndex, (uint32_t)(trunkUpper.size() + branches.size()), 0};
        ranges.bark[lod] = {ranges.stump[lod].firstIndex, (uint32_t)(lower.size() + trunkUpper.size() + branches.size()), 0};

        ranges.leaves[lod].firstIndex = (uint32_t)mesh.indices.size();
        for (const Card& c : sk.cards[lod]) emitCard(mesh, sk, c);
        for (const Frond& f : sk.fronds) emitFrond(mesh, sk, f, lod);
        ranges.leaves[lod].indexCount = (uint32_t)mesh.indices.size() - ranges.leaves[lod].firstIndex;
    }
    return ranges;
}

void measure(const MeshData& mesh, size_t firstVertex, TreeModelRanges& ranges) {
    float height = 0;
    for (size_t i = firstVertex; i < mesh.vertices.size(); ++i) height = std::max(height, mesh.vertices[i].position.y);
    float radius = 0;
    const Vec3 center{0, height * 0.5f, 0};
    for (size_t i = firstVertex; i < mesh.vertices.size(); ++i)
        radius = std::max(radius, length(mesh.vertices[i].position - center));
    ranges.height = height;
    ranges.boundRadius = radius;
    float crown = 0;
    for (size_t i = firstVertex; i < mesh.vertices.size(); ++i)
        crown = std::max(crown, std::hypot(mesh.vertices[i].position.x, mesh.vertices[i].position.z));
    ranges.crownRadius = crown;
}

// The seed of a model hangs on the world and on the number its template names, not on its place in the catalog: another
// species before it does not change how it looks
Skeleton growModel(const PlantDef& p, uint32_t seed, int shape) {
    Random rng((uint64_t)seed * 7919u + (uint64_t)(p.shapeSeed + shape) * 104729u + 17u);
    return p.growth == PlantGrowth::Tiers ? growTiers(rng, p) : growForking(rng, p);
}

// Its outline as an impostor (TreeData.h)
void setOutline(const PlantDef& p, TreeModelRanges& ranges) {
    ranges.outline = p.leaf == LeafShape::None                         ? FarOutline::Bare
                     : p.leaf == LeafShape::Fronds && p.branches == 0 ? FarOutline::Fronds
                     : p.growth == PlantGrowth::Tiers                  ? FarOutline::Pointed
                     : p.stems > 1                                     ? FarOutline::Bush
                                                                       : FarOutline::Round;
    if (ranges.outline == FarOutline::Bare || ranges.outline == FarOutline::Fronds)
        ranges.farTrunk = std::clamp(p.trunkRadius / std::max(ranges.crownRadius, 0.01f), 0.03f, 0.95f);
}

// The colors of a species as the shaders get them (PlantLook)
PlantLook lookOf(const PlantDef& p) {
    const auto packed = [](uint32_t rgb, float alpha) {
        return (rgb >> 16 & 0xFF) | (rgb & 0xFF00) | (rgb & 0xFF) << 16 |
               (uint32_t)std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f) << 24;
    };
    return {.leaf = packed(p.leafColor, 0),
            .through = packed(p.throughColor, 0),
            .bark = packed(p.barkColor, p.barkTopFrom / kBarkTopScale),
            .furrow = packed(p.furrowColor, p.moss ? 1.0f : 0.0f),
            .barkTop = packed(p.barkTopColor, p.spines && p.bark == BarkPattern::Ribs ? 1.0f : 0.0f),
            .wood = packed(p.woodColor, 0)};
}

// Radius of the trunk at height h above the trunk foot as in emitBranch: root flare with mean rib height
float flaredRadius(float radius, float h, float roots) {
    return radius * (1.0f + std::exp(-std::max(h - 0.2f, 0.0f) * 2.2f) * roots * 0.35f);
}
// Vertical cylinder around the trunk between the ground and head height (PlantShape)
void fitTrunk(const std::vector<Node>& n, float roots, PlantShape& s) {
    // Center and radius per height between the ground (model y 0.1: trees stand 0.1 m deep) and head height 1.9 m
    struct Slice {
        float x, z, r;
    };
    std::vector<Slice> slices;
    for (float y = 0.15f; y <= 2.0f; y += 0.1f)
        for (size_t k = 0; k + 1 < n.size(); ++k) {
            if (y < n[k].pos.y || y > n[k + 1].pos.y) continue;
            const float t = (y - n[k].pos.y) / std::max(n[k + 1].pos.y - n[k].pos.y, 1e-4f);
            const Vec3 p = n[k].pos + (n[k + 1].pos - n[k].pos) * t;
            const float r = n[k].radius + (n[k + 1].radius - n[k].radius) * t;
            slices.push_back({p.x, p.z, flaredRadius(r, y + 0.4f, roots)});
            break;
        }
    if (slices.empty()) { // hardly out of the ground: its foot
        s.x = n.front().pos.x, s.z = n.front().pos.z;
        s.radius = n.front().radius;
        return;
    }
    float mx = 0, mz = 0;
    for (const Slice& c : slices) {
        mx += c.x;
        mz += c.z;
    }
    s.x = mx / (float)slices.size();
    s.z = mz / (float)slices.size();
    s.radius = 0;
    for (const Slice& c : slices) s.radius = std::max(s.radius, std::hypot(c.x - s.x, c.z - s.z) + c.r);
}

// The rigid part of the trunk as a chain of points (PlantShape::path)
void trunkPoints(const std::vector<Node>& nodes, std::vector<TrunkPoint>& out) {
    // Walk along the nodes and set a point about every kTrunkPathStep m (nodes lie denser)
    float sinceLast = 1e9f;
    for (size_t k = 0; k < nodes.size(); ++k) {
        const Node& n = nodes[k];
        if (n.radius < kTrunkPathMinRadius) {
            if (!out.empty() && k > 0) out.push_back({n.pos, kTrunkPathMinRadius}); // tip of the rigid part
            break;
        }
        if (k > 0) sinceLast += length(n.pos - nodes[k - 1].pos);
        const bool last = k + 1 == nodes.size();
        if (sinceLast >= kTrunkPathStep || out.empty() || last) {
            out.push_back({n.pos, n.radius});
            sinceLast = 0;
        }
    }
}
} // namespace

std::vector<PlantShape> growPlantShapes(const PlantCatalog& plants, uint32_t seed) {
    std::vector<PlantShape> shapes;
    for (const PlantDef& def : plants.plants)
        for (int i = 0; i < std::clamp(def.shapes, 1, kMaxPlantShapes); ++i) {
            const Skeleton sk = growModel(def, seed, i);
            PlantShape& s = shapes.emplace_back();
            float height = 0;
            for (const Branch& b : sk.branches) {
                height = std::max(height, b.nodes.back().pos.y);
                if (b.level != 0 || b.side) continue; // (of several stems the one in the middle)
                fitTrunk(b.nodes, def.roots, s);
                trunkPoints(b.nodes, s.path);
            }
            for (const Card& c : sk.cards[0]) height = std::max(height, c.center.y + std::abs(c.u.y) + std::abs(c.v.y));
            for (const Frond& f : sk.fronds)
                for (const Vec3& p : f.rib) height = std::max(height, p.y);
            s.height = height;
        }
    return shapes;
}

TreeData buildTreeData(std::span<const Tree> trees, const PlantCatalog& plants, uint32_t seed) {
    TreeData data;
    for (const PlantDef& def : plants.plants)
        for (int i = 0; i < std::clamp(def.shapes, 1, kMaxPlantShapes); ++i) {
            Skeleton sk = growModel(def, seed, i);
            const size_t firstVertex = data.mesh.vertices.size();
            TreeModelRanges ranges = emitModel(data.mesh, sk);
            measure(data.mesh, firstVertex, ranges);
            setOutline(def, ranges);
            ranges.look = lookOf(def);
            data.models.push_back(ranges);
        }

    setTreePlacements(data, trees, seed);
    return data;
}

std::vector<uint32_t> plantPicture(const PlantDef& plant, int size) {
    Skeleton sk = growModel(plant, 1337u, 0);
    MeshData mesh;
    TreeModelRanges ranges = emitModel(mesh, sk);
    measure(mesh, 0, ranges);
    // Seen level from the front; the plant fills the picture. Computed three times as fine, then averaged
    constexpr int kFine = 3;
    const int n = size * kFine;
    const float half = std::max(ranges.height * 0.5f, ranges.crownRadius) * 1.04f;
    const float scale = (float)n * 0.5f / half;
    std::vector<float> depth((size_t)n * (size_t)n, -1e9f);
    std::vector<Vec3>  color((size_t)n * (size_t)n);
    const Vec3 sun = normalize(Vec3{-0.45f, 0.7f, 0.55f});
    const auto rgb = [](uint32_t c) { return Vec3{(float)(c >> 16 & 0xFF), (float)(c >> 8 & 0xFF), (float)(c & 0xFF)}; };
    const auto triangles = [&](const TreeMeshRange& range, bool leaves) {
        for (uint32_t i = range.firstIndex; i + 2 < range.firstIndex + range.indexCount; i += 3) {
            const Vertex* v[3];
            float x[3], y[3];
            for (int k = 0; k < 3; ++k) {
                v[k] = &mesh.vertices[mesh.indices[i + (uint32_t)k]];
                x[k] = (float)n * 0.5f + v[k]->position.x * scale;
                y[k] = (float)n * 0.5f - (v[k]->position.y - ranges.height * 0.5f) * scale;
            }
            const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
            if (std::abs(area) < 1e-4f) continue;
            const int x0 = std::max((int)std::floor(std::min({x[0], x[1], x[2]})), 0);
            const int x1 = std::min((int)std::ceil(std::max({x[0], x[1], x[2]})), n - 1);
            const int y0 = std::max((int)std::floor(std::min({y[0], y[1], y[2]})), 0);
            const int y1 = std::min((int)std::ceil(std::max({y[0], y[1], y[2]})), n - 1);
            for (int py = y0; py <= y1; ++py)
                for (int px = x0; px <= x1; ++px) {
                    const float cx = (float)px + 0.5f, cy = (float)py + 0.5f;
                    const float b = ((cx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (cy - y[0])) / area;
                    const float c = ((x[1] - x[0]) * (cy - y[0]) - (cx - x[0]) * (y[1] - y[0])) / area;
                    const float a = 1 - b - c;
                    if (a < 0 || b < 0 || c < 0) continue;
                    const size_t at = (size_t)py * (size_t)n + (size_t)px;
                    const float z = v[0]->position.z * a + v[1]->position.z * b + v[2]->position.z * c;
                    if (z <= depth[at]) continue;
                    const Vec3 k = v[0]->color * a + v[1]->color * b + v[2]->color * c; // (see TreeData.h)
                    const Vec3 normal = normalize(v[0]->normal * a + v[1]->normal * b + v[2]->normal * c);
                    Vec3 tone;
                    if (leaves && plant.leaf == LeafShape::Fronds) { // leaflets on both sides of the rib (leafpattern.glsl)
                        const float along = k.x * 0.5f + 0.5f, side = std::abs(k.y);
                        const float row = along * 12.0f - side * 2.6f;
                        const float reach = smoothstep(0.05f, 0.3f, along) * std::lerp(1.0f, 0.25f, smoothstep(0.4f, 1.0f, along));
                        if (side > 0.07f && (side > reach || std::abs(row - std::floor(row) - 0.5f) > 0.36f)) continue;
                        tone = rgb(plant.leafColor) * (0.9f + 0.3f * hashToUnit((int)std::floor(row), k.y > 0 ? 1 : 0, 7));
                    } else if (leaves) { // single leaves in a grid on the card, the needles as stripes
                        const bool needles = plant.leaf == LeafShape::Twigs || plant.leaf == LeafShape::Tufts;
                        const float cells = plant.leaf == LeafShape::Broad ? 2.5f : 3.5f;
                        const float u = k.x * cells, w = (needles ? k.y * 4.0f + std::abs(k.x) : k.y * cells);
                        const int cu = (int)std::floor(u), cw = (int)std::floor(w);
                        const float fu = u - (float)cu - 0.5f, fw = w - (float)cw - 0.5f;
                        if (needles ? std::abs(fw) > 0.34f || k.y * k.y > 0.9f - 0.4f * k.x
                                    : fu * fu + fw * fw > 0.2f || k.x * k.x + k.y * k.y > 1) continue;
                        tone = rgb(plant.leafColor) * (0.85f + 0.4f * hashToUnit(cu + (int)i, cw, 7));
                    } else {
                        const bool top = plant.barkTopFrom > 0 && k.y > plant.barkTopFrom;
                        tone = rgb(top ? plant.barkTopColor : plant.barkColor);
                        if (plant.bark == BarkPattern::Ribs) { // dark grooves (bark.frag)
                            const float rib = (k.x - std::floor(k.x)) * std::floor(k.x);
                            const float groove = smoothstep(0.55f, 1.0f, std::abs(rib - std::floor(rib) - 0.5f) * 2.0f);
                            tone = tone + (rgb(plant.furrowColor) - tone) * groove;
                        }
                    }
                    const float occlusion = k.z - 2.0f * std::floor(k.z * 0.5f);
                    depth[at] = z;
                    color[at] = tone * ((0.55f + 0.85f * std::max(dot(normal, sun), 0.0f)) * (0.55f + 0.45f * occlusion));
                }
        }
    };
    triangles(ranges.bark[0], false);
    triangles(ranges.leaves[0], true);
    std::vector<uint32_t> out((size_t)size * (size_t)size);
    for (int py = 0; py < size; ++py)
        for (int px = 0; px < size; ++px) {
            Vec3 sum{};
            int count = 0;
            for (int s = 0; s < kFine * kFine; ++s) {
                const size_t at = (size_t)(py * kFine + s / kFine) * (size_t)n + (size_t)(px * kFine + s % kFine);
                if (depth[at] < -1e8f) continue;
                sum = sum + color[at];
                ++count;
            }
            if (!count) continue;
            const auto channel = [&](float v) { return (uint32_t)std::clamp(v / (float)count, 0.0f, 255.0f); };
            out[(size_t)py * (size_t)size + (size_t)px] = channel(sum.x) | channel(sum.y) << 8 | channel(sum.z) << 16 |
                                                          (uint32_t)(count * 255 / (kFine * kFine)) << 24;
        }
    return out;
}

void setTreePlacements(TreeData& data, std::span<const Tree> trees, uint32_t seed) {
    data.trees.clear();
    data.trees.reserve(trees.size());
    for (const Tree& t : trees) {
        float tint = hashToUnit((int32_t)(t.x * 8.0f), (int32_t)(t.z * 8.0f), seed + 400);
        data.trees.push_back({t.x, t.y, t.z, t.rotation, t.scale, tint, t.model});
    }
}
