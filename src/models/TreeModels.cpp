#include "models/TreeModels.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "world/Forest.h" // kStumpHeight
#include "core/Text.h"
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
    int               level = 0; // 0 = trunk
};

struct Card {
    Vec3     center, u, v; // u, v = half edges; for needles u points from the branch to the tip
    LeafKind kind;
};

struct Skeleton {
    std::vector<Branch> branches;
    std::vector<Card>   cards[kTreeLodCount];
    BarkKind            bark = BarkKind::Oak;
    // Crown for occlusion and leaf normals: ellipsoid (from the cards) or cone (spruce)
    bool  cone = false;
    float coneBase = 0, coneTop = 0, coneRadius = 0;
    // Far detail level: twigs (branch level 2) thinner than this radius (m) are dropped. For the spruce all of them –
    // they lie under the needle cards there and were almost 90 % of the triangles of the far tree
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

// Closes a branch with a short tip (otherwise you would look into the open tube)
void closeTip(Branch& b) {
    const Node& last = b.nodes.back();
    const Node& prev = b.nodes[b.nodes.size() - 2];
    Vec3 d = normalize(last.pos - prev.pos);
    float extra = last.radius * 1.5f;
    b.nodes.push_back({last.pos + d * extra, 0.002f, last.v + extra});
}

// Cluster of several cards in different positions; for the far level two large crossed cards
void addCluster(Skeleton& sk, Random& rng, const Vec3& center, const Vec3& outward, float size, int cards,
                LeafKind kind, float lod1Chance) {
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
// Broadleaf trees: recursive growth (trunk -> main branches -> branches -> twigs)
// ---------------------------------------------------------------------------
struct Deciduous {
    float    trunkLength = 4.5f, trunkRadius = 0.3f, lean = 0.04f, trunkTip = 0.35f;
    int      children[3] = {5, 4, 3};
    float    childStart[3] = {0.5f, 0.3f, 0.35f};
    float    childAngle[3] = {0.85f, 0.75f, 0.7f};
    float    childLength[3] = {0.75f, 0.6f, 0.55f};
    float    childRadius = 0.65f;
    float    gnarl[4] = {0.06f, 0.2f, 0.28f, 0.35f};
    float    gravity = 0.25f, upward = 0.06f, apical = 0.4f;
    float    clusterSize = 1.15f;
    int      clusterCards = 7;
    float    lod1Chance = 1.0f;
    bool     leaderCluster = false; // leaves also at the trunk tip (continuous trunk)
    LeafKind leaf = LeafKind::Oak;
    int      segments[4] = {10, 6, 4, 3};
};

void grow(Skeleton& sk, Random& rng, const Deciduous& p, Vec3 pos, Vec3 dir, float length, float radius, float v,
          int level) {
    Branch b;
    b.level = level;
    const int segs = p.segments[level];
    const float tip = level == 0 ? p.trunkTip : 0.25f;
    Vec3 d = dir;
    b.nodes.push_back({pos, radius, v});
    for (int i = 1; i <= segs; ++i) {
        float t = (float)i / segs;
        Vec3 bend = randomUnit(rng) * p.gnarl[level] + kUp * p.upward - kUp * (p.gravity * t * (float)level / 3.0f);
        d = normalize(d + bend);
        pos = pos + d * (length / segs);
        v += length / segs;
        b.nodes.push_back({pos, std::max(radius * (1.0f - t * (1.0f - tip)), 0.006f), v});
    }

    if (level < 3) {
        int n = p.children[level] + (rng.uniform() < 0.5f ? 1 : 0) - (level > 0 && rng.uniform() < 0.3f ? 1 : 0);
        float azimuth = rng.range(0.0f, 2.0f * kPi);
        const float start = p.childStart[level];
        for (int k = 0; k < n; ++k) {
            float t = start + (1.0f - start) * (((float)k + rng.range(0.2f, 0.9f)) / (float)n);
            BranchPoint at = pointOn(b.nodes, t);
            azimuth += 2.39996f + rng.range(-0.3f, 0.3f); // golden angle: branches spread all around
            Vec3 cdir = deflect(at.dir, p.childAngle[level] * rng.range(0.8f, 1.2f), azimuth);
            float clen = length * p.childLength[level] * (1.0f - p.apical * (t - start)) * rng.range(0.8f, 1.15f);
            float crad = at.radius * p.childRadius * rng.range(0.85f, 1.1f);
            grow(sk, rng, p, at.pos, cdir, clen, crad, at.v, level + 1);
        }
    }

    // Leaves on the outer twigs
    const Vec3 tipPos = b.nodes.back().pos;
    const Vec3 outward = horizontal(tipPos + d * 0.01f);
    if (level == 3) {
        addCluster(sk, rng, tipPos, outward, p.clusterSize, p.clusterCards, p.leaf, p.lod1Chance);
        BranchPoint mid = pointOn(b.nodes, 0.45f);
        addCluster(sk, rng, mid.pos, outward, p.clusterSize * 0.8f, std::max(2, p.clusterCards - 3), p.leaf,
                   p.lod1Chance * 0.5f);
    } else if (level == 2) {
        addCluster(sk, rng, tipPos, outward, p.clusterSize * 0.9f, p.clusterCards, p.leaf, p.lod1Chance);
    } else if (level == 0 && p.leaderCluster) {
        addCluster(sk, rng, tipPos, kUp, p.clusterSize, p.clusterCards + 2, p.leaf, 1.0f);
    }
    if (level <= 1) closeTip(b);
    sk.branches.push_back(std::move(b));
}

Skeleton growDeciduous(Random& rng, const Deciduous& p, BarkKind bark) {
    Skeleton sk;
    sk.bark = bark;
    Vec3 dir = normalize(kUp + Vec3{rng.range(-1.0f, 1.0f), 0, rng.range(-1.0f, 1.0f)} * p.lean);
    grow(sk, rng, p, Vec3{0, -0.4f, 0}, dir, p.trunkLength + 0.4f, p.trunkRadius, 0.0f, 0);
    return sk;
}

Skeleton makeOak(Random& rng) {
    Deciduous p;
    p.trunkLength = 4.4f * rng.range(0.9f, 1.15f);
    p.trunkRadius = 0.32f;
    return growDeciduous(rng, p, BarkKind::Oak);
}

Skeleton makeBirch(Random& rng) {
    Deciduous p;
    p.trunkLength = 11.0f * rng.range(0.9f, 1.1f);
    p.trunkRadius = 0.18f;
    p.lean = 0.07f;
    p.trunkTip = 0.2f;
    p.children[0] = 10;
    p.children[1] = 3;
    p.children[2] = 2;
    p.childStart[0] = 0.35f;
    p.childStart[1] = 0.25f;
    p.childStart[2] = 0.3f;
    p.childAngle[0] = 0.75f;
    p.childAngle[1] = 0.6f;
    p.childAngle[2] = 0.5f;
    p.childLength[0] = 0.32f;
    p.childLength[1] = 0.55f;
    p.childLength[2] = 0.6f;
    p.childRadius = 0.55f;
    p.gnarl[0] = 0.03f;
    p.gravity = 0.6f; // hanging twigs
    p.upward = 0.05f;
    p.apical = 0.75f; // shorter branches at the top: narrow crown
    p.clusterSize = 0.85f;
    p.leaderCluster = true;
    p.leaf = LeafKind::Birch;
    p.segments[0] = 12;
    return growDeciduous(rng, p, BarkKind::Birch);
}

// ---------------------------------------------------------------------------
// Conifers
// ---------------------------------------------------------------------------
Branch straightTrunk(Random& rng, float height, float radius, float curve) {
    Branch trunk;
    const int segs = 14;
    const float lx = rng.range(-0.03f, 0.03f), lz = rng.range(-0.03f, 0.03f);
    const float phase = rng.range(0.0f, 2.0f * kPi);
    for (int i = 0; i <= segs; ++i) {
        float t = (float)i / segs;
        float y = -0.4f + (height + 0.4f) * t;
        Vec3 pos{lx * y + std::sin(t * kPi * 1.3f + phase) * curve * t, y,
                 lz * y + std::cos(t * kPi * 1.1f + phase) * curve * t};
        trunk.nodes.push_back({pos, radius * std::pow(1.0f - t, 0.85f) + 0.008f, y + 0.4f});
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

Skeleton makeSpruce(Random& rng) {
    Skeleton sk;
    sk.bark = BarkKind::Spruce;
    const float H = 13.0f * rng.range(0.9f, 1.1f);
    const float base = 1.2f + rng.range(0.0f, 0.3f);
    sk.branches.push_back(straightTrunk(rng, H, 0.26f, 0.05f));
    const Branch trunk = sk.branches.front();

    float phase = rng.range(0.0f, 2.0f * kPi);
    int whorl = 0;
    for (float y = base; y < H - 0.35f; y += 0.32f * rng.range(0.85f, 1.15f), ++whorl) {
        const float rel = (H - y) / (H - base); // 1 at the bottom, 0 at the top
        const int n = rel > 0.15f ? 5 + (int)(rng.uniform() * 3.0f) : 4;
        phase += 0.6f;
        float trunkRadius = 0, trunkV = 0;
        const Vec3 origin = trunkAt(trunk, y, &trunkRadius, &trunkV);
        for (int k = 0; k < n; ++k) {
            const float az = phase + (float)k * 2.0f * kPi / (float)n + rng.range(-0.25f, 0.25f);
            const float L = (0.35f + 2.9f * std::pow(rel, 0.9f)) * rng.range(0.85f, 1.1f);
            const float droop = 0.05f + 0.4f * rel; // lower branches hang more
            Vec3 d = normalize(Vec3{std::cos(az), 0.25f - 0.45f * rel, std::sin(az)});

            Branch b;
            b.level = 2;
            const float r0 = 0.012f + 0.03f * std::sqrt(L / 3.0f);
            Vec3 pos = origin;
            float v = trunkV;
            b.nodes.push_back({pos, r0, v});
            for (int i = 1; i <= 4; ++i) {
                d = normalize(d + kUp * (i == 4 ? 0.25f : -droop * 0.35f) + randomUnit(rng) * 0.06f);
                pos = pos + d * (L / 4.0f);
                v += L / 4.0f;
                b.nodes.push_back({pos, std::max(r0 * (1.0f - 0.2f * i), 0.005f), v});
            }

            // Needle cards along the branch, flat with a slight tilt, a second steeper one on long branches
            const int m = std::max(1, (int)std::round(L / 0.75f));
            for (int i = 0; i < m; ++i) {
                BranchPoint at = pointOn(b.nodes, ((float)i + 0.5f) / (float)m);
                Vec3 side = normalize(cross(kUp, at.dir));
                Vec3 lift = cross(at.dir, side);
                float roll = rng.range(-0.35f, 0.35f);
                Vec3 across = side * std::cos(roll) + lift * std::sin(roll);
                float halfLen = L / (2.0f * (float)m) * 1.25f + 0.12f;
                float halfWid = 0.38f + 0.2f * rel;
                sk.cards[0].push_back({at.pos + at.dir * 0.05f, at.dir * halfLen, across * halfWid, LeafKind::Spruce});
                if (L > 0.6f) {
                    for (float tilt : {1.1f, -1.1f}) {
                        Vec3 steep = side * std::cos(tilt) + lift * std::sin(tilt);
                        sk.cards[0].push_back({at.pos - lift * 0.08f, at.dir * halfLen * 0.9f, steep * halfWid * 0.6f,
                                               LeafKind::Spruce});
                    }
                }
            }
            // Far level: one card over the whole branch, only for every second branch (wider instead)
            {
                BranchPoint at = pointOn(b.nodes, 0.55f);
                Vec3 side = normalize(cross(kUp, at.dir));
                Vec3 lift = cross(at.dir, side);
                Vec3 across = side * std::cos(0.25f) + lift * std::sin(0.25f);
                const float halfWid = 0.65f + 0.35f * rel;
                sk.cards[1].push_back({at.pos, at.dir * (L * 0.6f + 0.2f), across * halfWid, LeafKind::Spruce});
                if (k % 2 == (whorl & 1) && L > 0.8f) { // crossed diagonally so the tree looks dense from the side
                    Vec3 steep = side * std::cos(1.1f) + lift * std::sin(1.1f);
                    sk.cards[1].push_back({at.pos, at.dir * (L * 0.55f + 0.2f), steep * halfWid * 0.6f, LeafKind::Spruce});
                }
            }
            sk.branches.push_back(std::move(b));
        }
    }

    // Tip: two crossed upright cards
    const Vec3 top = trunkAt(trunk, H - 0.45f);
    for (int lod = 0; lod < kTreeLodCount; ++lod) {
        sk.cards[lod].push_back({top, kUp * 0.6f, Vec3{0.3f, 0, 0}, LeafKind::Spruce});
        sk.cards[lod].push_back({top, kUp * 0.6f, Vec3{0, 0, 0.3f}, LeafKind::Spruce});
    }

    sk.farTwigRadius = 0.06f;
    sk.cone = true;
    sk.coneBase = base;
    sk.coneTop = H;
    sk.coneRadius = 3.2f;
    return sk;
}

Skeleton makePine(Random& rng) {
    Skeleton sk;
    sk.bark = BarkKind::Pine;
    const float H = 15.0f * rng.range(0.9f, 1.1f);
    sk.branches.push_back(straightTrunk(rng, H, 0.28f, 0.3f));
    const Branch trunk = sk.branches.front();
    const float crownStart = H * rng.range(0.5f, 0.6f);

    float az = rng.range(0.0f, 2.0f * kPi);
    for (float y = crownStart; y < H - 0.5f; y += 0.8f * rng.range(0.8f, 1.2f)) {
        const float rel = (H - y) / (H - crownStart);
        const int n = 3 + (int)(rng.uniform() * 3.0f);
        float trunkRadius = 0, trunkV = 0;
        const Vec3 origin = trunkAt(trunk, y, &trunkRadius, &trunkV);
        for (int k = 0; k < n; ++k) {
            az += 2.39996f + rng.range(-0.3f, 0.3f);
            const float L = (0.8f + 2.6f * std::pow(rel, 0.7f)) * rng.range(0.8f, 1.15f);
            Vec3 d = deflect(kUp, 0.6f + 0.65f * rel, az);

            Branch b;
            b.level = 1;
            const float r0 = 0.02f + 0.07f * std::sqrt(L / 3.0f);
            Vec3 pos = origin;
            float v = trunkV;
            b.nodes.push_back({pos, r0, v});
            for (int i = 1; i <= 5; ++i) {
                d = normalize(d + randomUnit(rng) * 0.25f + kUp * 0.08f);
                pos = pos + d * (L / 5.0f);
                v += L / 5.0f;
                b.nodes.push_back({pos, std::max(r0 * (1.0f - 0.15f * i), 0.008f), v});
            }
            // Side twigs with needle clusters
            const int subs = 2 + (int)(rng.uniform() * 2.0f);
            for (int s = 0; s < subs; ++s) {
                BranchPoint at = pointOn(b.nodes, rng.range(0.4f, 0.9f));
                Vec3 sd = deflect(at.dir, 0.7f, rng.range(0.0f, 2.0f * kPi));
                Branch sb;
                sb.level = 2;
                Vec3 sp = at.pos;
                float sv = at.v;
                float sl = L * 0.45f * rng.range(0.7f, 1.1f);
                sb.nodes.push_back({sp, at.radius * 0.6f, sv});
                for (int i = 1; i <= 3; ++i) {
                    sd = normalize(sd + randomUnit(rng) * 0.3f + kUp * 0.1f);
                    sp = sp + sd * (sl / 3.0f);
                    sv += sl / 3.0f;
                    sb.nodes.push_back({sp, std::max(at.radius * 0.6f * (1.0f - 0.25f * i), 0.006f), sv});
                }
                addCluster(sk, rng, sp, horizontal(sp), 1.1f, 6, LeafKind::Pine, 1.0f);
                sk.branches.push_back(std::move(sb));
            }
            addCluster(sk, rng, pos, horizontal(pos), 1.2f, 7, LeafKind::Pine, 1.0f);
            closeTip(b);
            sk.branches.push_back(std::move(b));
        }
    }
    const Vec3 top = trunk.nodes.back().pos;
    addCluster(sk, rng, top, kUp, 1.1f, 5, LeafKind::Pine, 1.0f);

    // Dead branch stubs below the crown
    const int stubs = 6 + (int)(rng.uniform() * 5.0f);
    for (int i = 0; i < stubs; ++i) {
        float y = rng.range(2.5f, crownStart - 0.3f);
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
    return sk;
}

// ---------------------------------------------------------------------------
// Mesh generation
// ---------------------------------------------------------------------------
void fitCrown(Skeleton& sk) {
    if (sk.cards[0].empty()) return;
    Vec3 lo = sk.cards[0].front().center, hi = lo;
    for (const Card& c : sk.cards[0]) {
        lo = {std::min(lo.x, c.center.x), std::min(lo.y, c.center.y), std::min(lo.z, c.center.z)};
        hi = {std::max(hi.x, c.center.x), std::max(hi.y, c.center.y), std::max(hi.z, c.center.z)};
    }
    sk.crownCenter = (lo + hi) * 0.5f;
    Vec3 r = (hi - lo) * 0.5f;
    sk.crownRadius = {std::max(r.x, 0.8f), std::max(r.y, 0.8f), std::max(r.z, 0.8f)};
}

// 0 = deep in the crown (dark), 1 = outside
float crownExposure(const Skeleton& sk, const Vec3& p) {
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
constexpr float kFurrowSpacing = 0.12f; // m between two bark furrows

// Appends the rings of a branch to mesh.vertices and the triangles to indices. For the trunk (splitNode >= 0) the
// sections below node splitNode go to lowerIndices instead, and *splitRing is the first vertex of the ring at this node
// (for the cut faces).
void emitBranch(MeshData& mesh, std::vector<uint32_t>& indices, const Skeleton& sk, const Branch& b, int lod,
                int splitNode = -1, std::vector<uint32_t>* lowerIndices = nullptr, uint32_t* splitRing = nullptr) {
    const int sides = kSides[lod][b.level];
    if (sides == 0) return;
    if (lod == 1 && b.level == 2 && b.nodes.front().radius < sk.farTwigRadius) return;
    // Far detail level: branches only with every second ring (from 45 m on the bend in between cannot be seen; halves
    // their triangles). The trunk keeps all – cut face and root flare hang on its rings
    std::vector<size_t> rings;
    const size_t step = lod == 1 && b.level > 0 && b.nodes.size() > 3 ? 2 : 1;
    for (size_t i = 0; i < b.nodes.size(); i += step) rings.push_back(i);
    if (rings.back() != b.nodes.size() - 1) rings.push_back(b.nodes.size() - 1);

    // Periods around the circumference: whole numbers so the bark is seamless at the seam
    const float K = std::max(1.0f, std::round(2.0f * kPi * b.nodes.front().radius / kFurrowSpacing));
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
        if (b.level == 0) exposure = std::min(exposure, 0.55f + 0.45f * smoothstep(0.0f, 1.8f, h));
        for (int j = 0; j <= sides; ++j) {
            float th = 2.0f * kPi * (float)j / (float)sides;
            Vec3 dir = a * std::cos(th) + bb * std::sin(th);
            float r = node.radius;
            if (b.level == 0) { // root flare: wider at the bottom, with root ribs
                float flare = std::exp(-std::max(h - 0.2f, 0.0f) * 2.2f);
                r *= 1.0f + flare * (0.35f + 0.3f * std::sin(5.0f * th + flarePhase));
            }
            float u = (float)j / (float)sides;
            mesh.vertices.push_back({node.pos + dir * r, dir, Vec3{K + std::min(u, 0.999f), node.v, barkCode + exposure}});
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
    const float code = 2.0f * (float)BarkKind::Cut + 1.0f;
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

TreeModelRanges emitModel(MeshData& mesh, Skeleton& sk) {
    fitCrown(sk);
    TreeModelRanges ranges;
    ranges.cutHeight = kStumpHeight;
    int splitNode = -1;
    for (Branch& b : sk.branches)
        if (b.level == 0) splitNode = splitTrunk(b, kStumpHeight);

    for (int lod = 0; lod < kTreeLodCount; ++lod) {
        // First all vertices; collect triangles separately so stump and rest lie directly after each other
        // Main trunk above the cut face and branches separately: a felled trunk rolls alone (physics), the branches
        // stay lying with the leaves (TreeData.h)
        std::vector<uint32_t> lower, trunkUpper, branches;
        uint32_t splitRing = 0;
        for (const Branch& b : sk.branches) {
            const bool trunk = b.level == 0 && splitNode >= 0;
            emitBranch(mesh, b.level == 0 ? trunkUpper : branches, sk, b, lod, trunk ? splitNode : -1,
                       trunk ? &lower : nullptr, trunk ? &splitRing : nullptr);
        }
        if (splitNode >= 0) {
            emitCutFace(mesh, lower, splitRing, kSides[lod][0], true);
            emitCutFace(mesh, trunkUpper, splitRing, kSides[lod][0], false);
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

enum class Species { Oak, Birch, Spruce, Pine };

// Order of the models; the assignment in buildTreeData relies on it
constexpr Species kModels[] = {Species::Oak,    Species::Oak,    Species::Oak,  Species::Birch, Species::Birch,
                               Species::Spruce, Species::Spruce, Species::Spruce, Species::Pine, Species::Pine};
constexpr uint32_t kFirstOak = 0, kOakCount = 3, kFirstBirch = 3, kBirchCount = 2;
constexpr uint32_t kFirstSpruce = 5, kSpruceCount = 3, kFirstPine = 8, kPineCount = 2;

uint32_t pick(float variant, float from, float to, uint32_t first, uint32_t count) {
    float t = (variant - from) / (to - from);
    return first + std::min(count - 1, (uint32_t)(std::max(t, 0.0f) * (float)count));
}

uint32_t modelFor(const Tree& t) {
    if (t.type == TreeType::Broadleaf)
        return t.variant < 0.3f ? pick(t.variant, 0.0f, 0.3f, kFirstBirch, kBirchCount)
                                : pick(t.variant, 0.3f, 1.0f, kFirstOak, kOakCount);
    return t.variant < 0.35f ? pick(t.variant, 0.0f, 0.35f, kFirstPine, kPineCount)
                             : pick(t.variant, 0.35f, 1.0f, kFirstSpruce, kSpruceCount);
}

} // namespace

namespace {
Skeleton growModel(uint32_t seed, size_t i) {
    Random rng((uint64_t)seed * 7919u + i * 104729u + 17u);
    switch (kModels[i]) {
    case Species::Oak: return makeOak(rng);
    case Species::Birch: return makeBirch(rng);
    case Species::Spruce: return makeSpruce(rng);
    case Species::Pine: return makePine(rng);
    }
    return makeOak(rng);
}

// Radius of the trunk at height h above the trunk foot as in emitBranch: root flare with mean rib height
float flaredRadius(float radius, float h) { return radius * (1.0f + std::exp(-std::max(h - 0.2f, 0.0f) * 2.2f) * 0.35f); }
} // namespace

std::vector<TrunkShape> treeTrunkShapes(uint32_t seed) {
    std::vector<TrunkShape> shapes;
    for (size_t i = 0; i < std::size(kModels); ++i) {
        const Skeleton sk = growModel(seed, i);
        const Branch* trunk = nullptr;
        for (const Branch& b : sk.branches)
            if (b.level == 0) trunk = &b;
        if (!trunk) {
            shapes.push_back({});
            continue;
        }
        // Center and radius per height between the ground (model y 0.1: trees stand 0.1 m deep) and head height 1.9 m
        struct Slice {
            float x, z, r;
        };
        std::vector<Slice> slices;
        const std::vector<Node>& n = trunk->nodes;
        for (float y = 0.15f; y <= 2.0f; y += 0.1f)
            for (size_t k = 0; k + 1 < n.size(); ++k) {
                if (y < n[k].pos.y || y > n[k + 1].pos.y) continue;
                const float t = (y - n[k].pos.y) / std::max(n[k + 1].pos.y - n[k].pos.y, 1e-4f);
                const Vec3 p = n[k].pos + (n[k + 1].pos - n[k].pos) * t;
                const float r = n[k].radius + (n[k + 1].radius - n[k].radius) * t;
                slices.push_back({p.x, p.z, flaredRadius(r, y + 0.4f)});
                break;
            }
        TrunkShape s;
        if (!slices.empty()) {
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
        shapes.push_back(s);
    }
    return shapes;
}

std::vector<std::vector<TrunkPoint>> treeTrunkPaths(uint32_t seed) {
    std::vector<std::vector<TrunkPoint>> paths;
    for (size_t i = 0; i < std::size(kModels); ++i) {
        const Skeleton sk = growModel(seed, i);
        std::vector<TrunkPoint>& out = paths.emplace_back();
        for (const Branch& b : sk.branches) {
            if (b.level != 0) continue;
            // Walk along the nodes and set a point about every kTrunkPathStep m (nodes lie denser)
            float sinceLast = 1e9f;
            for (size_t k = 0; k < b.nodes.size(); ++k) {
                const Node& n = b.nodes[k];
                if (n.radius < kTrunkPathMinRadius) {
                    if (!out.empty() && k > 0) out.push_back({n.pos, kTrunkPathMinRadius}); // tip of the rigid part
                    break;
                }
                if (k > 0) sinceLast += length(n.pos - b.nodes[k - 1].pos);
                const bool last = k + 1 == b.nodes.size();
                if (sinceLast >= kTrunkPathStep || out.empty() || last) {
                    out.push_back({n.pos, n.radius});
                    sinceLast = 0;
                }
            }
            break;
        }
    }
    return paths;
}

uint32_t treeModelIndex(const Tree& tree) { return modelFor(tree); }

namespace {
struct SpeciesName {
    Species     species;
    const char* key;  // command line (--viewer oak)
    const char* name; // displayed
};
constexpr SpeciesName kSpeciesNames[] = {{Species::Oak, "oak", trKey("Oak")},
                                         {Species::Birch, "birch", trKey("Birch")},
                                         {Species::Spruce, "spruce", trKey("Spruce")},
                                         {Species::Pine, "pine", trKey("Pine")}};
} // namespace

const char* treeSpeciesName(const Tree& tree) {
    for (const SpeciesName& s : kSpeciesNames)
        if (s.species == kModels[modelFor(tree)]) return s.name;
    return trKey("Tree");
}

const char* treeSpeciesNameForKey(std::string_view key) {
    for (const SpeciesName& s : kSpeciesNames)
        if (key == s.key) return s.name;
    return nullptr;
}

TreeData buildTreeData(std::span<const Tree> trees, uint32_t seed) {
    TreeData data;
    for (size_t i = 0; i < std::size(kModels); ++i) {
        Skeleton sk = growModel(seed, i);
        const size_t firstVertex = data.mesh.vertices.size();
        TreeModelRanges ranges = emitModel(data.mesh, sk);
        measure(data.mesh, firstVertex, ranges);
        ranges.species = (int)kModels[i]; // order of Species = species in leafpattern.glsl
        data.models.push_back(ranges);
    }

    setTreePlacements(data, trees, seed);
    return data;
}

void setTreePlacements(TreeData& data, std::span<const Tree> trees, uint32_t seed) {
    data.trees.clear();
    data.trees.reserve(trees.size());
    for (const Tree& t : trees) {
        const uint32_t model = modelFor(t);
        float tint = hashToUnit((int32_t)(t.x * 8.0f), (int32_t)(t.z * 8.0f), seed + 400);
        data.trees.push_back({t.x, t.y, t.z, t.rotation, t.scale, tint, model});
    }
}
