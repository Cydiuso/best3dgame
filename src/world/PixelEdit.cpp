// The tools that draw the map of a ground of pixels and what undo keeps of them (see PixelEdit.h)
#include "world/PixelEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

#include "math/Noise.h"

namespace pixeledit {
namespace {

// The material of the map at a pixel (0 = air, also outside)
int cellAt(const PixelGround& g, int col, int row) {
    if (col < 0 || row < 0 || col >= g.width() || row >= g.mapHeight()) return 0;
    return g.mapPixels()[(size_t)row * (size_t)g.width() + (size_t)col];
}

// An empty patch over the rectangle c0..c1 x r0..r1 (inclusive), cut to the ground
Patch blank(const PixelGround& g, int c0, int r0, int c1, int r1) {
    Patch p;
    c0 = std::max(c0, 0), r0 = std::max(r0, 0);
    c1 = std::min(c1, g.width() - 1), r1 = std::min(r1, g.mapHeight() - 1);
    if (c1 < c0 || r1 < r0) return p;
    p.x0 = c0, p.y0 = r0, p.w = c1 - c0 + 1, p.h = r1 - r0 + 1;
    p.value.assign((size_t)p.w * (size_t)p.h, kKeep);
    return p;
}

// The pixels of the ground whose middle lies within radius of the line: fn(col, row) for each, and a patch around them
template <class F> Patch eachNear(const PixelGround& g, float x0, float y0, float x1, float y1, float radius, F&& fn) {
    if (g.empty() || !(radius > 0) || !std::isfinite(x0 + y0 + x1 + y1 + radius)) return {};
    const float size = g.pixelSize(), dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
    Patch p = blank(g, g.colOf(std::min(x0, x1) - radius), g.rowOf(std::max(y0, y1) + radius),
                    g.colOf(std::max(x0, x1) + radius), g.rowOf(std::min(y0, y1) - radius));
    for (int r = p.y0; r < p.y0 + p.h; ++r)
        for (int c = p.x0; c < p.x0 + p.w; ++c) {
            const float px = g.left + ((float)c + 0.5f) * size, py = g.top() - ((float)r + 0.5f) * size;
            const float t = length2 > 0 ? std::clamp(((px - x0) * dx + (py - y0) * dy) / length2, 0.0f, 1.0f) : 0.0f;
            const float ex = px - (x0 + dx * t), ey = py - (y0 + dy * t);
            if (ex * ex + ey * ey <= radius * radius) fn(p.value[(size_t)(r - p.y0) * (size_t)p.w + (size_t)(c - p.x0)], c, r);
        }
    return p;
}

// How many pixels of a square around each pixel are solid, in constant time (a table of sums)
struct Density {
    int c0, r0, w, h, reach;
    std::vector<int> sum; // (w + 1) x (h + 1)
    Density(const PixelGround& g, const Patch& p, int reach) : c0(p.x0 - reach), r0(p.y0 - reach), w(p.w + 2 * reach), h(p.h + 2 * reach), reach(reach) {
        sum.assign((size_t)(w + 1) * (size_t)(h + 1), 0);
        for (int r = 0; r < h; ++r) {
            // (beyond the sides and the bottom the edge row goes on: ground that ends there is not worn away)
            const int row = std::clamp(r0 + r, 0, g.mapHeight() - 1);
            int run = 0;
            for (int c = 0; c < w; ++c) {
                const int col = std::clamp(c0 + c, 0, g.width() - 1);
                run += r0 + r >= 0 && cellAt(g, col, row) != 0;
                sum[(size_t)(r + 1) * (size_t)(w + 1) + (size_t)(c + 1)] = sum[(size_t)r * (size_t)(w + 1) + (size_t)(c + 1)] + run;
            }
        }
    }
    int around(int col, int row) const { // solid pixels in the square of 2 reach + 1 around it
        const int x = col - c0 - reach, y = row - r0 - reach, side = 2 * reach + 1;
        auto at = [&](int i, int j) { return sum[(size_t)j * (size_t)(w + 1) + (size_t)i]; };
        return at(x + side, y + side) - at(x, y + side) - at(x + side, y) + at(x, y);
    }
    int square() const { return (2 * reach + 1) * (2 * reach + 1); }
};

} // namespace

Count count(const PixelGround& ground, const Patch& patch) {
    Count n;
    for (int r = patch.y0; r < patch.y0 + patch.h; ++r)
        for (int c = patch.x0; c < patch.x0 + patch.w; ++c) {
            const uint8_t v = patch.at(c, r);
            if (v == kKeep) continue;
            const int was = cellAt(ground, c, r);
            if (was == v) continue;
            if (!was) ++n.added;
            else if (!v) ++n.removed;
            else ++n.repainted;
        }
    return n;
}

int apply(PixelGround& ground, const Patch& patch) {
    const int width = ground.width(), height = ground.mapHeight();
    const int c0 = std::max(patch.x0, 0), c1 = std::min(patch.x0 + patch.w, width);
    const int r0 = std::max(patch.y0, 0), r1 = std::min(patch.y0 + patch.h, height);
    int changed = 0, minC = width, maxC = 0, minR = height, maxR = 0;
    std::span<uint8_t> pixels; // (taken for writing only once a pixel really changes: a copy may share them)
    const std::span<const uint8_t> now = ground.mapPixels();
    for (int r = r0; r < r1; ++r) {
        const uint8_t* values = patch.value.data() + (size_t)(r - patch.y0) * (size_t)patch.w;
        const size_t   row = (size_t)r * (size_t)width;
        for (int c = c0; c < c1; ++c) {
            const uint8_t v = values[c - patch.x0];
            if (v == kKeep || (pixels.empty() ? now[row + (size_t)c] : pixels[row + (size_t)c]) == v) continue;
            if (pixels.empty()) pixels = ground.mapPixelsToWrite();
            pixels[row + (size_t)c] = v;
            ++changed;
            minC = std::min(minC, c), maxC = std::max(maxC, c), minR = std::min(minR, r), maxR = r;
        }
    }
    if (changed) ground.noteEdit(minC, minR, maxC + 1, maxR + 1);
    return changed;
}

Patch trimmed(const PixelGround& ground, Patch patch) {
    int minC = INT32_MAX, maxC = -1, minR = INT32_MAX, maxR = -1;
    for (int r = 0; r < patch.h; ++r)
        for (int c = 0; c < patch.w; ++c) {
            uint8_t& v = patch.value[(size_t)r * (size_t)patch.w + (size_t)c];
            if (v == kKeep) continue;
            if (cellAt(ground, patch.x0 + c, patch.y0 + r) == v) {
                v = kKeep;
                continue;
            }
            minC = std::min(minC, c), maxC = std::max(maxC, c), minR = std::min(minR, r), maxR = r;
        }
    if (maxC < 0) return {};
    Patch out{patch.x0 + minC, patch.y0 + minR, maxC - minC + 1, maxR - minR + 1, {}};
    out.value.reserve((size_t)out.w * (size_t)out.h);
    for (int r = minR; r <= maxR; ++r) {
        const auto from = patch.value.begin() + (std::ptrdiff_t)((size_t)r * (size_t)patch.w) + minC;
        out.value.insert(out.value.end(), from, from + out.w);
    }
    return out;
}

void merge(Patch& into, const Patch& over) {
    if (over.empty()) return;
    if (into.empty()) {
        into = over;
        return;
    }
    const int x0 = std::min(into.x0, over.x0), y0 = std::min(into.y0, over.y0);
    const int x1 = std::max(into.x0 + into.w, over.x0 + over.w), y1 = std::max(into.y0 + into.h, over.y0 + over.h);
    if (x0 != into.x0 || y0 != into.y0 || x1 - x0 != into.w || y1 - y0 != into.h) {
        Patch grown{x0, y0, x1 - x0, y1 - y0, std::vector<uint8_t>((size_t)(x1 - x0) * (size_t)(y1 - y0), kKeep)};
        for (int r = 0; r < into.h; ++r)
            std::memcpy(grown.value.data() + (size_t)(into.y0 - y0 + r) * (size_t)grown.w + (into.x0 - x0),
                        into.value.data() + (size_t)r * (size_t)into.w, (size_t)into.w);
        into = std::move(grown);
    }
    for (int r = 0; r < over.h; ++r)
        for (int c = 0; c < over.w; ++c)
            if (const uint8_t v = over.value[(size_t)r * (size_t)over.w + (size_t)c]; v != kKeep)
                into.value[(size_t)(over.y0 - into.y0 + r) * (size_t)into.w + (size_t)(over.x0 - into.x0 + c)] = v;
}

Patch stroke(const PixelGround& ground, float x0, float y0, float x1, float y1, float radius, int material) {
    const auto value = (uint8_t)std::clamp(material, 0, PixelGround::kMaxMaterials);
    return eachNear(ground, x0, y0, x1, y1, radius, [&](uint8_t& out, int, int) { out = value; });
}

Patch shape(const PixelGround& ground, std::span<const PixelGround::OutlinePoint> points, int material, float roughness,
            uint32_t seed) {
    const auto value = (uint8_t)std::clamp(material, 0, PixelGround::kMaxMaterials);
    struct Span { int col, first, last; };
    std::vector<Span> spans;
    int c0 = INT32_MAX, c1 = -1, r0 = INT32_MAX, r1 = -1;
    ground.outlineSpans(points, roughness, seed, [&](int col, int first, int last) {
        first = std::max(first, 0), last = std::min(last, ground.mapHeight() - 1);
        if (last < first) return;
        spans.push_back({col, first, last});
        c0 = std::min(c0, col), c1 = std::max(c1, col), r0 = std::min(r0, first), r1 = std::max(r1, last);
    });
    if (spans.empty()) return {};
    Patch p = blank(ground, c0, r0, c1, r1);
    for (const Span& s : spans)
        for (int r = s.first; r <= s.last; ++r) p.value[(size_t)(r - p.y0) * (size_t)p.w + (size_t)(s.col - p.x0)] = value;
    return p;
}

namespace {
// The pixels that hang together with col, row and are solid or air as that one, as runs of rows. False: more than limit
struct Region {
    struct Run { int row, first, last; };
    std::vector<Run> runs;
    int  pixels = 0, c0 = 0, r0 = 0, c1 = 0, r1 = 0;
    bool solid = false, atEdge = false;
};
bool region(const PixelGround& g, int col, int row, int limit, Region& out) {
    const int w = g.width(), h = g.mapHeight();
    const std::span<const uint8_t> pixels = g.mapPixels();
    const bool solid = pixels[(size_t)row * (size_t)w + (size_t)col] != 0;
    // (zeroed only where it is used: in open air a few rows are looked at, of a map of 9 million pixels)
    const std::unique_ptr<uint8_t, decltype(&std::free)> none((uint8_t*)std::calloc((size_t)w * (size_t)h, 1), &std::free);
    uint8_t* const seen = none.get();
    if (!seen) throw std::bad_alloc();
    auto fits = [&](int c, int r) {
        const size_t i = (size_t)r * (size_t)w + (size_t)c;
        return !seen[i] && (pixels[i] != 0) == solid;
    };
    out.solid = solid;
    out.c0 = out.c1 = col, out.r0 = out.r1 = row;
    std::vector<std::pair<int, int>> open{{col, row}};
    while (!open.empty()) {
        const auto [c, r] = open.back();
        open.pop_back();
        if (!fits(c, r)) continue;
        int first = c, last = c;
        while (first > 0 && fits(first - 1, r)) --first;
        while (last + 1 < w && fits(last + 1, r)) ++last;
        std::fill_n(seen + (size_t)r * (size_t)w + (size_t)first, last - first + 1, (uint8_t)1);
        out.runs.push_back({r, first, last});
        out.pixels += last - first + 1;
        out.atEdge |= first == 0 || last == w - 1 || r == 0 || r == h - 1;
        out.c0 = std::min(out.c0, first), out.c1 = std::max(out.c1, last);
        out.r0 = std::min(out.r0, r), out.r1 = std::max(out.r1, r);
        if (out.pixels > limit) return false;
        if (!solid && out.atEdge) return true; // (open air: the rest of it does not matter)
        for (const int next : {r - 1, r + 1}) {
            if (next < 0 || next >= h) continue;
            bool was = false; // (one seed per run of the next row)
            for (int x = first; x <= last; ++x) {
                const bool is = fits(x, next);
                if (is && !was) open.emplace_back(x, next);
                was = is;
            }
        }
    }
    return true;
}
// The pixels that were looked at
Mask maskOf(const Region& found) {
    Mask m{found.c0, found.r0, found.c1 - found.c0 + 1, found.r1 - found.r0 + 1, {}};
    m.in.assign((size_t)m.w * (size_t)m.h, 0);
    for (const Region::Run& run : found.runs)
        std::fill_n(m.in.begin() + (std::ptrdiff_t)((size_t)(run.row - m.y0) * (size_t)m.w + (size_t)(run.first - m.x0)),
                    run.last - run.first + 1, (uint8_t)1);
    return m;
}
} // namespace

Fill flood(const PixelGround& ground, int col, int row, int material, Patch& out, int limit, Mask* reached) {
    out = {};
    if (reached) *reached = {};
    if (ground.empty() || col < 0 || row < 0 || col >= ground.width() || row >= ground.mapHeight()) return Fill::Outside;
    Region found;
    const bool solid = cellAt(ground, col, row) != 0;
    const bool all = region(ground, col, row, solid ? INT32_MAX : limit, found);
    if (!all || (!solid && found.atEdge)) {
        if (reached) *reached = maskOf(found);
        return !all && !found.atEdge ? Fill::TooLarge : Fill::Open;
    }
    out = blank(ground, found.c0, found.r0, found.c1, found.r1);
    const auto value = (uint8_t)std::clamp(material, 0, PixelGround::kMaxMaterials);
    for (const Region::Run& run : found.runs)
        std::fill_n(out.value.begin() + (std::ptrdiff_t)((size_t)(run.row - out.y0) * (size_t)out.w + (size_t)(run.first - out.x0)),
                    run.last - run.first + 1, value);
    return Fill::Done;
}

Patch smooth(const PixelGround& ground, float x0, float y0, float x1, float y1, float radius, int strength) {
    // A solid pixel goes when less than `low` of the square around it is solid, an air pixel fills when more than
    // `high` is. A straight edge has a little more than half on its own side: it stays at every strength. A stronger
    // pass looks at a larger square (bumps of its size go), and also at the small one: what is a few pixels thick is
    // no bump and stays
    static constexpr float kLow[] = {0.36f, 0.44f, 0.46f}, kHigh[] = {0.56f, 0.54f, 0.53f};
    static constexpr float kReach[] = {0.19f, 0.38f, 0.62f}; // m
    strength = std::clamp(strength, 0, 2);
    std::vector<std::pair<int, int>> near;
    Patch p = eachNear(ground, x0, y0, x1, y1, radius, [&](uint8_t&, int c, int r) { near.emplace_back(c, r); });
    if (p.empty()) return p;
    const int fine = ground.pixelsPerMeter() >= 16 ? 3 : 2;
    const int reach = std::max(fine, (int)std::lround(kReach[strength] * (float)ground.pixelsPerMeter()));
    const Density density(ground, p, reach), close(ground, p, fine);
    const float edge = (float)(fine + 1) / (float)(2 * fine + 1); // the share of a pixel of a straight edge
    // In place, one after the other: what the test below looks at is the ground as it is by then
    auto now = [&](int c, int r) {
        c = std::clamp(c, 0, ground.width() - 1);
        if (r >= ground.mapHeight()) r = ground.mapHeight() - 1; // (below the map it goes on)
        const uint8_t v = p.at(c, r);
        return r >= 0 && (v == kKeep ? cellAt(ground, c, r) : v) != 0;
    };
    // Whether taking this solid pixel leaves what hangs together hanging together (its number of connectivity is 1,
    // for pixels that join at their sides; 0: it is alone)
    auto spare = [&](int c, int r) {
        static constexpr int kDx[] = {1, 1, 0, -1, -1, -1, 0, 1}, kDy[] = {0, -1, -1, -1, 0, 1, 1, 1};
        int n[8];
        for (int i = 0; i < 8; ++i) n[i] = now(c + kDx[i], r + kDy[i]);
        int parts = 0;
        for (int i = 0; i < 8; i += 2) parts += n[i] - n[i] * n[i + 1] * n[(i + 2) % 8];
        return parts <= 1;
    };
    auto write = [&](int c, int r, uint8_t v) { p.value[(size_t)(r - p.y0) * (size_t)p.w + (size_t)(c - p.x0)] = v; };
    for (const auto& [c, r] : near) {
        const float share = (float)density.around(c, r) / (float)density.square();
        const int   was = cellAt(ground, c, r);
        const float near3 = (float)close.around(c, r) / (float)close.square();
        if (was && share < kLow[strength] && near3 < edge - 0.01f && spare(c, r)) {
            write(c, r, 0);
        } else if (!was && share > kHigh[strength] && near3 > 1.0f - edge - 0.05f) {
            // The material most of its neighbours have
            int votes[PixelGround::kMaxMaterials + 1] = {}, best = 0;
            for (int j = -fine; j <= fine; ++j)
                for (int i = -fine; i <= fine; ++i)
                    if (const int m = cellAt(ground, c + i, r + j); m > 0 && m <= PixelGround::kMaxMaterials)
                        if (++votes[m] > votes[best] || best == 0) best = m;
            if (best) write(c, r, (uint8_t)best);
        }
    }
    return p;
}

Patch roughen(const PixelGround& from, float x0, float y0, float x1, float y1, float radius, float size, uint32_t seed) {
    size = std::clamp(size, from.pixelSize(), 3.0f);
    std::vector<std::pair<int, int>> near;
    Patch p = eachNear(from, x0, y0, x1, y1, radius, [&](uint8_t&, int c, int r) { near.emplace_back(c, r); });
    if (p.empty()) return p;
    const int reach = (int)std::ceil(size * (float)from.pixelsPerMeter()) + 1;
    const Density density(from, p, reach); // (deep in the ground or in the air nothing can change)
    const float frequency = 0.45f / size;  // (features about two to three times as long as they stick out)
    for (const auto& [c, r] : near) {
        const int solid = density.around(c, r);
        if (solid == 0 || solid == density.square()) continue;
        const float x = from.left + ((float)c + 0.5f) * from.pixelSize(), y = from.top() - ((float)r + 0.5f) * from.pixelSize();
        auto offset = [&](uint32_t s) { return std::clamp((fbm(x * frequency, y * frequency, 4, s) - 0.5f) * 3.2f, -1.0f, 1.0f) * size; };
        const int sc = std::clamp(from.colOf(x + offset(seed)), 0, from.width() - 1);
        const int sr = std::min(from.rowOf(y + offset(seed + 77)), from.mapHeight() - 1);
        p.value[(size_t)(r - p.y0) * (size_t)p.w + (size_t)(c - p.x0)] = (uint8_t)cellAt(from, sc, sr);
    }
    return p;
}

int Mask::count() const { return (int)std::ranges::count_if(in, [](uint8_t v) { return v != 0; }); }

Mask solidIn(const PixelGround& ground, int c0, int r0, int c1, int r1) {
    c0 = std::max(c0, 0), r0 = std::max(r0, 0);
    c1 = std::min(c1, ground.width() - 1), r1 = std::min(r1, ground.mapHeight() - 1);
    int minC = INT32_MAX, maxC = -1, minR = INT32_MAX, maxR = -1;
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c)
            if (cellAt(ground, c, r)) minC = std::min(minC, c), maxC = std::max(maxC, c), minR = std::min(minR, r), maxR = r;
    Mask m;
    if (maxC < 0) return m;
    m = {minC, minR, maxC - minC + 1, maxR - minR + 1, {}};
    m.in.resize((size_t)m.w * (size_t)m.h);
    for (int r = 0; r < m.h; ++r)
        for (int c = 0; c < m.w; ++c) m.in[(size_t)r * (size_t)m.w + (size_t)c] = cellAt(ground, m.x0 + c, m.y0 + r) != 0;
    return m;
}

Mask piece(const PixelGround& ground, int col, int row) {
    if (ground.empty() || !cellAt(ground, col, row)) return {};
    Region found;
    region(ground, col, row, INT32_MAX, found);
    return maskOf(found);
}

Mask united(const Mask& a, const Mask& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    Mask m;
    m.x0 = std::min(a.x0, b.x0), m.y0 = std::min(a.y0, b.y0);
    m.w = std::max(a.x0 + a.w, b.x0 + b.w) - m.x0, m.h = std::max(a.y0 + a.h, b.y0 + b.h) - m.y0;
    m.in.assign((size_t)m.w * (size_t)m.h, 0);
    for (const Mask* from : {&a, &b})
        for (int r = 0; r < from->h; ++r)
            for (int c = 0; c < from->w; ++c)
                m.in[(size_t)(from->y0 - m.y0 + r) * (size_t)m.w + (size_t)(from->x0 - m.x0 + c)] |= from->in[(size_t)r * (size_t)from->w + (size_t)c];
    return m;
}

Piece lift(const PixelGround& ground, const Mask& mask) {
    Piece p{mask.w, mask.h, {}};
    if (mask.empty()) return {};
    p.value.assign((size_t)p.w * (size_t)p.h, 0);
    for (int r = 0; r < p.h; ++r)
        for (int c = 0; c < p.w; ++c)
            if (mask.in[(size_t)r * (size_t)p.w + (size_t)c]) p.value[(size_t)r * (size_t)p.w + (size_t)c] = (uint8_t)cellAt(ground, mask.x0 + c, mask.y0 + r);
    return p;
}

Piece mirrored(const Piece& piece) {
    Piece p = piece;
    for (int r = 0; r < p.h; ++r)
        std::reverse(p.value.begin() + (std::ptrdiff_t)((size_t)r * (size_t)p.w), p.value.begin() + (std::ptrdiff_t)((size_t)(r + 1) * (size_t)p.w));
    return p;
}

Mask maskOf(const Piece& piece, int x0, int y0) {
    Mask m{x0, y0, piece.w, piece.h, piece.value};
    for (uint8_t& v : m.in) v = v != 0;
    return m;
}

Patch place(const PixelGround& ground, const Piece& piece, int x0, int y0, const Mask* take) {
    Patch out;
    if (take && !take->empty()) {
        out = blank(ground, take->x0, take->y0, take->x0 + take->w - 1, take->y0 + take->h - 1);
        for (int r = out.y0; r < out.y0 + out.h; ++r)
            for (int c = out.x0; c < out.x0 + out.w; ++c)
                if (take->at(c, r)) out.value[(size_t)(r - out.y0) * (size_t)out.w + (size_t)(c - out.x0)] = 0;
    }
    Patch put = blank(ground, x0, y0, x0 + piece.w - 1, y0 + piece.h - 1);
    for (int r = put.y0; r < put.y0 + put.h; ++r)
        for (int c = put.x0; c < put.x0 + put.w; ++c)
            if (const uint8_t v = piece.value[(size_t)(r - y0) * (size_t)piece.w + (size_t)(c - x0)])
                put.value[(size_t)(r - put.y0) * (size_t)put.w + (size_t)(c - put.x0)] = v;
    merge(out, put);
    return out;
}

Patch crumbs(const PixelGround& ground, int smallerThan, int* pieces) {
    if (pieces) *pieces = 0;
    if (ground.empty() || smallerThan <= 1) return {};
    // The solid pixels of every row as runs, joined with those they touch in the row above
    struct Run { int row, first, end, piece; };
    std::vector<Run> runs;
    std::vector<int> into; // piece -> the piece it belongs to (itself: the first of them)
    auto root = [&](int p) {
        while (into[(size_t)p] != p) p = into[(size_t)p] = into[(size_t)into[(size_t)p]];
        return p;
    };
    const int width = ground.width(), height = ground.mapHeight();
    size_t above = 0, aboveEnd = 0;
    for (int r = 0; r < height; ++r) {
        const uint8_t* row = ground.mapPixels().data() + (size_t)r * (size_t)width;
        const size_t   begin = runs.size();
        size_t         a = above;
        for (int c = 0; c < width; ++c) {
            if (!row[c]) continue;
            Run run{r, c, c, (int)into.size()};
            while (run.end < width && row[run.end]) ++run.end;
            c = run.end;
            into.push_back(run.piece);
            while (a < aboveEnd && runs[a].end <= run.first) ++a;
            for (size_t k = a; k < aboveEnd && runs[k].first < run.end; ++k) {
                const int p = root(runs[k].piece), q = root(run.piece);
                into[(size_t)std::max(p, q)] = std::min(p, q);
            }
            runs.push_back(run);
        }
        above = begin;
        aboveEnd = runs.size();
    }
    std::vector<int> size(into.size(), 0);
    for (const Run& run : runs) size[(size_t)root(run.piece)] += run.end - run.first;
    int c0 = width, c1 = -1, r0 = height, r1 = -1;
    for (const Run& run : runs)
        if (size[(size_t)root(run.piece)] < smallerThan)
            c0 = std::min(c0, run.first), c1 = std::max(c1, run.end - 1), r0 = std::min(r0, run.row), r1 = std::max(r1, run.row);
    if (c1 < 0) return {};
    Patch out = blank(ground, c0, r0, c1, r1);
    for (const Run& run : runs)
        if (size[(size_t)root(run.piece)] < smallerThan)
            std::fill_n(out.value.begin() + (std::ptrdiff_t)((size_t)(run.row - out.y0) * (size_t)out.w + (size_t)(run.first - out.x0)),
                        run.end - run.first, (uint8_t)0);
    if (pieces)
        for (size_t i = 0; i < into.size(); ++i) *pieces += into[i] == (int)i && size[i] > 0 && size[i] < smallerThan;
    return out;
}

void Kept::keep(const PixelGround& ground) {
    w = ground.width(), h = ground.mapHeight();
    pixels.assign(ground.mapPixels().begin(), ground.mapPixels().end());
}

namespace {
// The pixels of a box of a picture of this width as runs, and back
std::vector<uint32_t> packBox(const uint8_t* pixels, int width, int x, int y, int w, int h) {
    std::vector<uint32_t> runs;
    uint32_t count = 0;
    uint8_t  last = 0;
    for (int r = y; r < y + h; ++r)
        for (int c = x; c < x + w; ++c) {
            const uint8_t v = pixels[(size_t)r * (size_t)width + (size_t)c];
            if (count && (v != last || count == 0xFFFFFF)) runs.push_back(count << 8 | last), count = 0;
            last = v;
            ++count;
        }
    if (count) runs.push_back(count << 8 | last);
    return runs;
}
void unpackBox(const std::vector<uint32_t>& runs, uint8_t* pixels, int width, int x, int y, int w, int h) {
    size_t i = 0, total = (size_t)w * (size_t)h;
    for (const uint32_t run : runs)
        for (uint32_t n = run >> 8; n > 0 && i < total; --n, ++i)
            pixels[(size_t)(y + (int)(i / (size_t)w)) * (size_t)width + (size_t)(x + (int)(i % (size_t)w))] = (uint8_t)run;
}
} // namespace

Undo note(Kept& kept, const PixelGround& ground) {
    Undo u;
    const int w = ground.width(), h = ground.mapHeight();
    const uint8_t* now = ground.mapPixels().data();
    if (w != kept.w || h != kept.h) {
        u = {kept.w, kept.h, w, h, 0, 0, 0, 0, packBox(kept.pixels.data(), kept.w, 0, 0, kept.w, kept.h), packBox(now, w, 0, 0, w, h)};
        kept.keep(ground);
        return u;
    }
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (int r = 0; r < h; ++r) {
        const uint8_t* a = now + (size_t)r * (size_t)w;
        const uint8_t* b = kept.pixels.data() + (size_t)r * (size_t)w;
        if (std::memcmp(a, b, (size_t)w) == 0) continue; // (most rows are untouched)
        int first = 0, last = w - 1;
        while (a[first] == b[first]) ++first;
        while (a[last] == b[last]) --last;
        x0 = std::min(x0, first), x1 = std::max(x1, last), y0 = std::min(y0, r), y1 = r;
    }
    if (x1 < 0) return u;
    u = {w, h, w, h, x0, y0, x1 - x0 + 1, y1 - y0 + 1, {}, {}};
    u.before = packBox(kept.pixels.data(), w, u.x, u.y, u.w, u.h);
    u.after = packBox(now, w, u.x, u.y, u.w, u.h);
    for (int r = u.y; r < u.y + u.h; ++r)
        std::memcpy(kept.pixels.data() + (size_t)r * (size_t)w + u.x, now + (size_t)r * (size_t)w + u.x, (size_t)u.w);
    return u;
}

void replay(Kept& kept, const Undo& undo, bool forward) {
    if (undo.empty()) return;
    const int w = forward ? undo.w1 : undo.w0, h = forward ? undo.h1 : undo.h0;
    const std::vector<uint32_t>& runs = forward ? undo.after : undo.before;
    if (undo.w0 != undo.w1 || undo.h0 != undo.h1) {
        kept.w = w, kept.h = h;
        kept.pixels.assign((size_t)w * (size_t)h, 0);
        unpackBox(runs, kept.pixels.data(), w, 0, 0, w, h);
    } else if (w == kept.w && h == kept.h) {
        unpackBox(runs, kept.pixels.data(), w, undo.x, undo.y, undo.w, undo.h);
    }
}

} // namespace pixeledit
