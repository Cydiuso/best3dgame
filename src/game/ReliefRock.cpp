// The rock of a ground in depth and what grows on it (see ReliefRock.h)
#include "game/ReliefRock.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace relief {

namespace {

constexpr float kCell = 0.25f;     // m, side of a cell of the lattice the surface is found in
constexpr float kFar = 3.0f;       // m, distances to the edge are known up to here
constexpr int   kMargin = 4;       // cells of the neighbours around a tile (for the shade)
constexpr int   kAround = 28;      // cells around a tile where the distance to the edge is known: every stone that reaches
                                   // into the tile must be the same as its neighbours make it
constexpr float kMaxFront = 2.5f;  // m, the lattice ends here in front of the plane
constexpr float kEdgeReach = 0.5f; // m: distances to an edge of a face are told to the shader up to here ...
constexpr float kGapReach = 1.0f;  // m: ... and those to a gap (relief.frag knows both)

// Smooth noise with a lattice spacing of 1: three independent values, 0..1
Vec3 noises(const Vec3& p) {
    const std::vector<uint32_t>& values = reliefNoise();
    const float fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    const int   x = (int)fx, y = (int)fy, z = (int)fz;
    constexpr int kWrap = kReliefNoise - 1;
    auto ease = [](float t) { return t * t * (3 - 2 * t); };
    const float u = ease(p.x - fx), v = ease(p.y - fy), w = ease(p.z - fz);
    Vec3 sum{};
    for (int k = 0; k < 2; ++k)
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i) {
                const uint32_t h = values[(size_t)((((z + k) & kWrap) * kReliefNoise + ((y + j) & kWrap)) * kReliefNoise + ((x + i) & kWrap))];
                const float share = (i ? u : 1 - u) * (j ? v : 1 - v) * (k ? w : 1 - w) / 255.0f;
                sum = sum + Vec3{(float)(h & 255u), (float)(h >> 8 & 255u), (float)(h >> 16 & 255u)} * share;
            }
    return sum;
}
float noise3(const Vec3& p) { return noises(p).x; }

} // namespace
float noiseAt(const Vec3& p) { return noise3(p); }
namespace {

float lerp(float a, float b, float t) { return a + (b - a) * t; }

// A row of random numbers from one
struct Dice {
    uint32_t state;
    float operator()() { return unit(state = mix(state + 0x9E3779B9u)); }
    float operator()(float lo, float hi) { return lerp(lo, hi, (*this)()); }
};

// Squared distance along a line to the nearest zero of f (Felzenszwalb and Huttenlocher)
void lineDistance(const float* f, float* d, int n, int* v, float* z) {
    int k = 0;
    v[0] = 0, z[0] = -1e20f, z[1] = 1e20f;
    for (int q = 1; q < n; ++q) {
        float s;
        do {
            const int p = v[k];
            s = ((f[q] + (float)(q * q)) - (f[p] + (float)(p * p))) / (float)(2 * q - 2 * p);
        } while (s <= z[k] && --k >= 0);
        ++k;
        v[k] = q, z[k] = s, z[k + 1] = 1e20f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < (float)q) ++k;
        d[q] = (float)((q - v[k]) * (q - v[k])) + f[v[k]];
    }
}

// Squared distance in pixels of every pixel of a window to the nearest one where `to` is 1
std::vector<float> squaredDistances(const std::vector<uint8_t>& to, int w, int h) {
    constexpr float kNever = 1e6f;
    std::vector<float> f((size_t)(w * h)), line((size_t)std::max(w, h)), done(line.size()), z(line.size() + 1);
    std::vector<int>   v(line.size());
    for (size_t i = 0; i < f.size(); ++i) f[i] = to[i] ? 0 : kNever;
    for (int r = 0; r < h; ++r) { // (along the rows first: they lie together in memory)
        lineDistance(f.data() + r * w, done.data(), w, v.data(), z.data());
        for (int c = 0; c < w; ++c) f[(size_t)(r * w + c)] = std::min(done[(size_t)c], kNever);
    }
    for (int c = 0; c < w; ++c) {
        for (int r = 0; r < h; ++r) line[(size_t)r] = f[(size_t)(r * w + c)];
        lineDistance(line.data(), done.data(), h, v.data(), z.data());
        for (int r = 0; r < h; ++r) f[(size_t)(r * w + c)] = done[(size_t)r];
    }
    return f;
}

// --- What the rules have built (PixelGround::skin): walls of hewn stone, floors of timber, and a wall behind them ---

constexpr float kWallFront = 0.75f;  // m before the plane: what is built ends there in one flat cut, a ball fits behind it
constexpr float kLip = 0.35f;        // m: from here to the front its edges lean back a little, so one sees what stands on them
constexpr float kBackThick = 0.9f;   // m, of the wall behind: what one sees of it in its windows

using Pattern = ReliefSkin::Pattern;
bool built(const GroundRelief::Look& look, int skin) { return look.skins[(size_t)skin].pattern != Pattern::Rock; }

// Four random numbers of a place in the table the shader has too, 0..1
std::array<float, 4> drawn(int x, int y, int z) {
    constexpr int kWrap = kReliefNoise - 1;
    const uint32_t h = reliefNoise()[(size_t)(((z & kWrap) * kReliefNoise + (y & kWrap)) * kReliefNoise + (x & kWrap))];
    return {(float)(h & 255u) / 255, (float)(h >> 8 & 255u) / 255, (float)(h >> 16 & 255u) / 255, (float)(h >> 24) / 255};
}

// The hewn stone at a place of a wall: rows of uneven height, in them stones of uneven length.
// must match stoneAt of reliefskin.glsl
struct Stone {
    int   column = 0, row = 0;
    float left = 0, right = 0, low = 0, high = 0; // m
};
Stone stoneAt(float x, float y, float wide, float high, int arrangement) {
    const auto row = [&](int k) { return (float)k + 0.24f * (drawn(k, 31, 7)[0] - 0.5f); };
    Stone s;
    const float v = y / high;
    s.row = (int)std::floor(v);
    if (v < row(s.row)) --s.row;
    else if (v >= row(s.row + 1)) ++s.row;
    s.low = row(s.row) * high, s.high = row(s.row + 1) * high;
    const std::array<float, 4> own = drawn(s.row, 47 + 3 * arrangement, 11);
    const float length = wide * (0.75f + 0.5f * own[0]), shift = own[1] * 16;
    const auto end = [&](int i) { return (float)i + 0.56f * (drawn(i, s.row, 5 * arrangement + 19)[0] - 0.5f); };
    const float u = x / length + shift;
    s.column = (int)std::floor(u);
    if (u < end(s.column)) --s.column;
    else if (u >= end(s.column + 1)) ++s.column;
    s.left = (end(s.column) - shift) * length, s.right = (end(s.column + 1) - shift) * length;
    return s;
}

// The plate of a clad wall: rectangles of uneven size without a seam that runs on through the wall.
// must match plateAt of reliefskin.glsl
Stone plateAt(float x, float y, float wide, float high, float uneven, int arrangement) {
    const float u = x / wide, v = y / high;
    Stone s;
    s.column = (int)std::floor(u), s.row = (int)std::floor(v);
    for (int i = 0; i < 4; ++i) {
        const auto moved = [&](int c, int r) { return (drawn(s.column + c, s.row + r, 23 + 9 * arrangement)[0] - 0.5f) * 2 * uneven; };
        const bool even = ((s.column + s.row) & 1) == 0; // (a level seam through its lower left corner)
        s.left = (float)s.column + (even ? moved(0, 1) : moved(0, 0)), s.right = (float)s.column + 1 + (even ? moved(1, 0) : moved(1, 1));
        s.low = (float)s.row + (even ? moved(0, 0) : moved(1, 0)), s.high = (float)s.row + 1 + (even ? moved(1, 1) : moved(0, 1));
        const float to[] = {u - s.left, s.right - u, v - s.low, s.high - v};
        const int   least = (int)(std::min_element(to, to + 4) - to);
        if (to[least] >= 0) break;
        (least < 2 ? s.column : s.row) += least % 2 ? 1 : -1;
    }
    s.left *= wide, s.right *= wide, s.low *= high, s.high *= high;
    return s;
}
// The brick with studs at a place: rows of one height, in them bricks as long as whole studs, two share a cell.
// must match brickAt of reliefcraft.glsl
float studPitch(const GroundRelief::Look::Skin& skin) { return std::max(skin.blockHeight, 0.2f) / 1.2f; } // m, from stud to stud
Stone brickAt(float x, float y, float wide, float high) {
    const float pitch = high / 1.2f, count = 2 * std::max(std::floor(wide / pitch + 0.5f), 2.0f);
    Stone s;
    s.row = (int)std::floor(y / high);
    const float shift = std::floor(drawn(s.row, 3, 51)[0] * count), u = x / pitch + shift, pair = std::floor(u / count);
    const float split = std::floor(count * (0.28f + 0.44f * drawn((int)pair, s.row, 63)[0]) + 0.5f);
    const bool  second = u - pair * count >= split;
    s.column = (int)pair * 2 + second;
    s.left = (pair * count + (second ? split : 0) - shift) * pitch, s.right = (pair * count + (second ? count : split) - shift) * pitch;
    s.low = (float)s.row * high, s.high = (float)(s.row + 1) * high;
    return s;
}
// A field of a board, a window: all of one size
Stone fieldAt(float x, float y, float wide, float high) {
    Stone s;
    s.column = (int)std::floor(x / wide), s.row = (int)std::floor(y / high);
    s.left = (float)s.column * wide, s.right = s.left + wide, s.low = (float)s.row * high, s.high = s.low + high;
    return s;
}
// Soft sheets, of which nothing is missing around a wound: they only bend (m, at its edge; towards the eye)
float sheetBend(Pattern pattern) { return pattern == Pattern::Cardboard ? 0.20f : pattern == Pattern::Paper ? 0.12f : pattern == Pattern::Felt ? -0.14f : 0.0f; }
// How deep the lumps are in what was torn open (m; bars and hoses are cut off)
float lumpsOf(Pattern pattern) {
    switch (pattern) {
    case Pattern::Grating: case Pattern::Casing: case Pattern::Cardboard: case Pattern::Paper: return 0.10f;
    case Pattern::Studs: case Pattern::Felt: return 0.16f;
    case Pattern::Blocks: case Pattern::Board: case Pattern::Glazing: return 0.28f;
    default: return 0.40f;
    }
}
bool clad(const GroundRelief::Look::Skin& skin) { return skin.pattern == Pattern::Panels && std::min(skin.blockWidth, skin.blockHeight) >= 0.8f; } // (kTileSize of reliefskin.glsl)
// A beam, floor or post as a whole: the shader wants to know where in it a place lies
bool beamed(Pattern pattern) { return pattern == Pattern::Planks || pattern == Pattern::Grating || pattern == Pattern::Casing; }

// What the mask says at the nodes of a coarse lattice (kCell) around a tile: the distance to the edge of the rock (m,
// positive inside), smooth over the steps of the pixels, and what follows from it
struct Plan {
    int   nodes = 0;             // per side
    float left = 0, top = 0;     // m, of node 0, 0
    std::vector<float> edge;     // m, up to kFar
    std::vector<float> above;    // m of rock over it, up to 2
    std::vector<float> room;     // m: how far the rock may stand out over its edge behind the plane: walls of holes most
    std::vector<float> broken;   // 0..1: rock lately torn open lies near
    // Only where the rules have built something (otherwise all of them are empty):
    std::vector<uint8_t> skin;   // the skin of the ground nearest to the node, 8: the other arrangement of it
    std::vector<float> stone;    // 1: that is something built, 0: rock
    std::vector<float> back;     // m: as edge, of the wall behind (-kFar: none near)
    std::vector<float> landed;   // m: as edge, of pieces that came to rest in front of it: they keep light out like any wall; empty: none
    std::vector<float> ragged;   // 0..1: its edge was broken there, no window
    std::vector<float> dark;     // 0..1: how little of the daylight comes there indoors

    Plan(const Mask& m, const GroundRelief::Look& look, int col, int row, int perCell) {
        nodes = kTile / perCell + 1 + 2 * kAround;
        const int c0 = col - kAround * perCell, r0 = row - kAround * perCell;
        left = m.left + (float)c0 * m.pixel, top = m.top - (float)r0 * m.pixel;
        std::vector<uint8_t> air(m.rock.size());
        for (size_t i = 0; i < air.size(); ++i) air[i] = !m.rock[i];
        const std::vector<float> in = squaredDistances(air, m.width, m.height), out = squaredDistances(m.rock, m.width, m.height);
        std::vector<float> fine(in.size()), torn;
        for (size_t i = 0; i < fine.size(); ++i)
            fine[i] = std::clamp((in[i] > 0 ? std::sqrt(in[i]) - 0.5f : 0.5f - std::sqrt(out[i])) * m.pixel, -kFar, kFar);
        if (!m.broken.empty()) torn = squaredDistances(m.broken, m.width, m.height);
        edge.resize((size_t)(nodes * nodes));
        above.resize(edge.size()), room.resize(edge.size()), broken.resize(edge.size());
        const int reach = std::max(2, perCell / 2);
        for (int j = 0; j < nodes; ++j)
            for (int i = 0; i < nodes; ++i) {
                const int c = c0 + i * perCell - m.c0, r = r0 + j * perCell - m.r0;
                // Around the corner between pixels, over about 0.3 m: the steps of the pixels go, the outline stays
                float sum = 0, weight = 0;
                for (int b = -reach; b < reach; ++b)
                    for (int a = -reach; a < reach; ++a) {
                        const int x = std::clamp(c + a, 0, m.width - 1), y = std::clamp(r + b, 0, m.height - 1);
                        const float k = (float)((reach - std::abs(2 * a + 1) / 2) * (reach - std::abs(2 * b + 1) / 2));
                        sum += fine[(size_t)(y * m.width + x)] * k;
                        weight += k;
                    }
                const size_t at = (size_t)(j * nodes + i);
                edge[at] = sum / weight;
                int run = 0;
                while (run < (int)(2.0f / m.pixel) && m.isRock(c + m.c0, r + m.r0 - run)) ++run;
                above[at] = (float)run * m.pixel;
                if (!torn.empty()) {
                    const int x = std::clamp(c, 0, m.width - 1), y = std::clamp(r, 0, m.height - 1);
                    broken[at] = 1 - smoothstep(0.5f, 1.3f, std::sqrt(torn[(size_t)(y * m.width + x)]) * m.pixel);
                }
            }
        // Holes: from the air in front of a wall most ways end at rock, or the way up does (floors stay as they are, or
        // what stands in a hole would seem to stand in the ground)
        const int inner = kAround - 19; // (as far as the ways below stay inside)
        for (int j = inner; j < nodes - inner; ++j)
            for (int i = inner; i < nodes - inner; ++i) {
                const size_t at = (size_t)(j * nodes + i);
                if (edge[at] > 0.7f || edge[at] < -2.2f) continue; // (deeper in nothing asks for it)
                const float gx = edge[at + 1] - edge[at - 1], gy = edge[at - (size_t)nodes] - edge[at + (size_t)nodes]; // into the rock
                const float steep = std::max(std::sqrt(gx * gx + gy * gy), 1e-4f);
                const float out0 = (std::max(edge[at], 0.0f) + 0.5f) / kCell;
                const float ax = (float)i - gx / steep * out0, ay = (float)j + gy / steep * out0;
                int blocked = 0, up = 0;
                for (int way = 0; way < 12; ++way) {
                    const float angle = (float)way * kPi / 6, dx = std::cos(angle), dy = -std::sin(angle);
                    for (int step = 2; step <= 14; ++step) {
                        const int x = (int)std::lround(ax + dx * (float)step), y = (int)std::lround(ay + dy * (float)step);
                        if (x < 0 || y < 0 || x >= nodes || y >= nodes) break;
                        if (edge[(size_t)(y * nodes + x)] > 0.1f) {
                            ++blocked, up += way >= 2 && way <= 4;
                            break;
                        }
                    }
                }
                const float floor = smoothstep(0.35f, 0.75f, -gy / steep);
                const float hole = std::max(smoothstep(6.0f, 11.0f, (float)blocked), 0.6f * smoothstep(1.0f, 3.0f, (float)up));
                room[at] = lerp(0.75f, 1.6f, hole) * (1 - floor);
            }
        if (!m.skins.empty()) dress(m, look, fine, c0, r0, perCell);
    }
    // What the skins and the wall behind add to it
    void dress(const Mask& m, const GroundRelief::Look& look, const std::vector<float>& fine, int c0, int r0, int perCell) {
        const auto inside = [&](int c, int r) { return (size_t)(std::clamp(r - m.r0, 0, m.height - 1) * m.width + std::clamp(c - m.c0, 0, m.width - 1)); };
        // Smooth over as few pixels as their steps need: corners of walls stay corners
        const auto sharp = [&](const std::vector<float>& of, int c, int r) {
            float sum = 0;
            for (int b = -2; b < 2; ++b)
                for (int a = -2; a < 2; ++a) sum += of[inside(c + a, r + b)];
            return sum / 16;
        };
        skin.assign(edge.size(), 0), stone.assign(edge.size(), 0);
        for (int j = 0; j < nodes; ++j)
            for (int i = 0; i < nodes; ++i) {
                const size_t at = (size_t)(j * nodes + i);
                const int c = c0 + i * perCell, r = r0 + j * perCell;
                if (edge[at] < -0.42f) { // (rock may stand out this far into a hole, what is built does not)
                    const Vec3  to = room[at] > 0 && edge[at] > -2.6f ? slopeOf(edge, left + (float)i * kCell, top - (float)j * kCell, kCell) : Vec3{};
                    const float steep = length(to);
                    if (steep > 0.2f) {
                        const float pixels = (0.15f - edge[at]) / (steep * m.pixel);
                        if (built(look, nearestSkin(m, c + (int)std::lround(to.x * pixels), r - (int)std::lround(to.y * pixels)) & 7)) room[at] = 0;
                    }
                    // (midway between two of them there is no nearest: what is built on any side keeps the rock out of the gap)
                    if (room[at] > 0 && steep < 0.8f && edge[at] > -2.6f) {
                        const float reach = (0.15f - edge[at]) / m.pixel;
                        for (int way = 0; way < 12 && room[at] > 0; ++way) {
                            const int x = c + (int)std::lround(std::cos((float)way * kPi / 6) * reach), y = r + (int)std::lround(std::sin((float)way * kPi / 6) * reach);
                            if (m.isRock(x, y) && built(look, m.skinAt(x, y) & 7)) room[at] = 0;
                        }
                    }
                    continue;
                }
                skin[at] = nearestSkin(m, c, r);
                if (!built(look, skin[at] & 7)) continue;
                stone[at] = 1, room[at] = 0;
                edge[at] = sharp(fine, c, r);
            }
        bool any = false, holes = false;
        std::vector<uint8_t> is(m.skins.size()), no(m.skins.size()), torn(m.skins.size());
        for (size_t i = 0; i < is.size(); ++i) {
            is[i] = PixelGround::backOf(m.skins[i]) >= 0, no[i] = !is[i], torn[i] = (m.skins[i] >> 3 & 15) == PixelGround::kBroken;
            any |= is[i] != 0, holes |= torn[i] != 0;
        }
        if (!any) return;
        std::vector<float> wall = squaredDistances(no, m.width, m.height);
        {
            const std::vector<float> out = squaredDistances(is, m.width, m.height);
            for (size_t i = 0; i < wall.size(); ++i) {
                const float own = std::clamp((wall[i] > 0 ? std::sqrt(wall[i]) - 0.5f : 0.5f - std::sqrt(out[i])) * m.pixel, -kFar, kFar);
                // (it goes on a little way into the ground beside it: no gap where they meet)
                wall[i] = std::max(own, std::min(fine[i] + 0.15f, 0.6f + own));
            }
        }
        std::vector<float> near;
        if (holes) near = squaredDistances(torn, m.width, m.height);
        back.resize(edge.size()), ragged.assign(edge.size(), 0), dark.assign(edge.size(), 0);
        for (int j = 0; j < nodes; ++j)
            for (int i = 0; i < nodes; ++i) {
                const size_t at = (size_t)(j * nodes + i);
                const int c = c0 + i * perCell, r = r0 + j * perCell;
                back[at] = sharp(wall, c, r);
                if (holes) ragged[at] = 1 - smoothstep(0.3f, 0.9f, std::sqrt(near[inside(c, r)]) * m.pixel);
            }
        if (!m.landed.empty()) {
            const std::vector<float> in = squaredDistances(m.landed, m.width, m.height);
            std::vector<uint8_t>     other(m.landed.size());
            for (size_t i = 0; i < other.size(); ++i) other[i] = !m.landed[i];
            const std::vector<float> out = squaredDistances(other, m.width, m.height);
            landed.resize(edge.size());
            for (int j = 0; j < nodes; ++j)
                for (int i = 0; i < nodes; ++i) {
                    const size_t from = inside(c0 + i * perCell, r0 + j * perCell);
                    landed[(size_t)(j * nodes + i)] = std::clamp((std::sqrt(out[from]) - std::sqrt(in[from])) * m.pixel, -kFar, kFar);
                }
        }
        spreadDaylight();
    }
    // The skin of the solid pixel nearest to this one (within half a metre; further away nothing asks for it)
    static uint8_t nearestSkin(const Mask& m, int c, int r) {
        const int most = (int)std::lround(0.5f / m.pixel);
        for (int ring = 0; ring <= most; ++ring)
            for (int k = -ring; k <= ring; ++k)
                for (const auto& [x, y] : {std::pair{k, -ring}, {k, ring}, {-ring, k}, {ring, k}})
                    if (m.isRock(c + x, r + y)) {
                        const uint8_t byte = m.skinAt(c + x, r + y);
                        return (uint8_t)((byte & 7) | (byte >> 7) << 3);
                    }
        return 0;
    }
    // Daylight comes through every place without a wall behind and spreads through the rooms; solid ground takes it. Each place
    // has the mean of those around it, a little less: large openings light a room, a small one only what is beside it
    void spreadDaylight() {
        constexpr int kStep = 2; // nodes
        const int     n = (nodes + kStep - 1) / kStep;
        std::vector<float> light((size_t)(n * n)), next;
        std::vector<uint8_t> kind(light.size()); // 0 solid, 1 a room, 2 open
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const size_t at = (size_t)(std::min(j * kStep, nodes - 1) * nodes + std::min(i * kStep, nodes - 1)), to = (size_t)(j * n + i);
                kind[to] = std::max(edge[at], landed.empty() ? -kFar : landed[at]) > 0.12f ? 0 : back[at] > 0 ? 1 : 2;
                light[to] = kind[to] == 2;
            }
        for (int round = 0; round < 60; ++round) {
            next = light;
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    const size_t at = (size_t)(j * n + i);
                    if (kind[at] != 1) continue;
                    float sum = 0, all = 0;
                    const auto take = [&](int x, int y) {
                        if (x < 0 || y < 0 || x >= n || y >= n) return;
                        const size_t k = (size_t)(y * n + x);
                        const float  weight = kind[k] ? 1.0f : 0.25f; // (what is solid throws some of it back)
                        sum += weight * (kind[k] ? light[k] : 0), all += weight;
                    };
                    take(i - 1, j), take(i + 1, j), take(i, j - 1), take(i, j + 1);
                    next[at] = all > 0 ? sum / all * 0.975f : 0;
                }
            light.swap(next);
        }
        for (int j = 0; j < nodes; ++j)
            for (int i = 0; i < nodes; ++i) {
                // (what is solid says what the rooms beside it say: the light is asked for on its surface)
                const float u = (float)i / kStep, v = (float)j / kStep;
                const int   x = std::min((int)u, n - 1), y = std::min((int)v, n - 1);
                float sum = 0, all = 0;
                for (int b = 0; b < 2; ++b)
                    for (int a = 0; a < 2; ++a) {
                        const size_t k = (size_t)(std::min(y + b, n - 1) * n + std::min(x + a, n - 1));
                        const float  weight = (a ? u - (float)x : 1 - u + (float)x) * (b ? v - (float)y : 1 - v + (float)y) * (kind[k] ? 1.0f : 1e-4f);
                        sum += weight * (kind[k] ? light[k] : 0.0f), all += weight;
                    }
                const float share = all > 1e-3f ? sum / all : 1.0f;
                dark[(size_t)(j * nodes + i)] = 1 - smoothstep(0.0f, 0.75f, share);
            }
    }
    size_t nodeNear(float x, float y) const {
        const int i = std::clamp((int)std::lround((x - left) / kCell), 0, nodes - 1), j = std::clamp((int)std::lround((top - y) / kCell), 0, nodes - 1);
        return (size_t)(j * nodes + i);
    }
    // Between the nodes, at a place in m
    float at(const std::vector<float>& of, float x, float y) const {
        const float u = std::clamp((x - left) / kCell, 0.0f, (float)nodes - 1.001f), v = std::clamp((top - y) / kCell, 0.0f, (float)nodes - 1.001f);
        const int   i = (int)u, j = (int)v;
        const float s = u - (float)i, t = v - (float)j;
        const float* row = of.data() + j * nodes + i;
        return (row[0] * (1 - s) + row[1] * s) * (1 - t) + (row[nodes] * (1 - s) + row[nodes + 1] * s) * t;
    }
    // Towards the inside of the rock, per m
    Vec3 slope(float x, float y, float step) const { return slopeOf(edge, x, y, step); }
    Vec3 slopeOf(const std::vector<float>& of, float x, float y, float step) const {
        return Vec3{at(of, x + step, y) - at(of, x - step, y), at(of, x, y + step) - at(of, x, y - step), 0} * (0.5f / step);
    }
};

// Where a place of timber lies in the beam, floor or post the rules have outlined: its boards follow from that, also when half of
// it has been shot away
constexpr float kTimberReach = 2.55f; // m: what the shader is told of (1 cm per step)
struct Timber {
    bool  upright = false;
    float below = 0, above = 0; // m to its upper and its lower face; of an upright one: to its left and its right side
};
// narrow: what is wider than 2.5 m never counts as upright. of: the skin it is asked for (-1: the nearest one; where two meet that may
// be the other)
Timber timberAt(const Mask& m, const Vec3& p, bool narrow = false, int of = -1) {
    int c = (int)std::floor((p.x - m.left) / m.pixel), r = (int)std::floor((m.top - p.y) / m.pixel);
    const int skin = of >= 0 ? of : Plan::nearestSkin(m, c, r) & 7;
    const auto same = [&](int x, int y) { return (m.skinAt(x, y) & 7) == skin; };
    // (a place on its surface may lie a pixel outside)
    for (int ring = 0; ring <= 8 && !same(c, r); ++ring)
        for (const auto& [x, y] : {std::pair{0, 1}, {0, -1}, {1, 0}, {-1, 0}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}})
            if (same(c + x * ring, r + y * ring)) {
                c += x * ring, r += y * ring;
                break;
            }
    const int most = (int)std::lround(3.5f / m.pixel);
    const auto run = [&](int dx, int dy) {
        int n = 0;
        while (n < most && same(c + dx * (n + 1), r + dy * (n + 1))) ++n;
        return n;
    };
    const int up = run(0, -1), down = run(0, 1), left = run(-1, 0), right = run(1, 0);
    Timber t;
    t.upright = (float)(up + down) > 1.15f * (float)(left + right) && (!narrow || (float)(left + right + 1) * m.pixel < 2.5f);
    const float x = (p.x - m.left) / m.pixel, y = (m.top - p.y) / m.pixel;
    t.below = (t.upright ? x - (float)(c - left) : y - (float)(r - up)) * m.pixel;
    t.above = (t.upright ? (float)(c + right + 1) - x : (float)(r + down + 1) - y) * m.pixel;
    return t;
}

// A boulder: what lies on the inner side of all its faces
struct Block {
    struct Face { Vec3 n; float d; }; // outwards; m from the middle
    Vec3  middle, across;             // across: the way from its lower to its upper side
    float radius = 0, half = 1;       // m: of a ball around it; from the middle to its upper side
    float angle = 0, random = 0;      // of its long axis, 0..1 = 0..180 degrees; 0..1
    int   count = 0;
    std::array<Face, 13> faces;

    void add(const Vec3& n, const Vec3& through) { // a face with this normal through a point (from the middle)
        const Vec3 to = normalize(n);
        faces[(size_t)count++] = {to, dot(to, through)};
    }
};

// u along it, v across, w towards the eye (at right angles, length 1); half sizes a, b, c (m)
Block blockOf(const Vec3& middle, const Vec3& u, const Vec3& v, const Vec3& w, float a, float b, float c, Dice& dice) {
    Block block;
    block.middle = middle, block.across = v, block.half = b;
    // The front: an upper and a lower face that meet in a ridge along it, and one or two that cut its ends off
    const Vec3 ridge = w * c + v * (b * dice(-0.30f, 0.45f));
    const float skew = dice(-0.16f, 0.16f);
    block.add(w + v * dice(0.40f, 1.05f) + u * skew, ridge);
    block.add(w - v * dice(0.10f, 0.55f) + u * (skew + dice(-0.12f, 0.12f)), ridge);
    const float end = dice() < 0.5f ? -1.0f : 1.0f;
    block.add(w + u * (end * dice(0.45f, 1.1f)) + v * dice(-0.35f, 0.35f), w * c + u * (end * a * dice(0.10f, 0.55f)));
    if (dice() < 0.5f) block.add(w - u * (end * dice(0.6f, 1.2f)) + v * dice(-0.5f, 0.2f), w * c - u * (end * a * dice(0.35f, 0.7f)));
    // Its sides: the upper one leans back, the lower one back under it
    block.add(u + v * dice(-0.35f, 0.35f) + w * dice(0.05f, 0.35f), u * a);
    block.add(-u + v * dice(-0.35f, 0.35f) + w * dice(0.05f, 0.35f), u * -a);
    block.add(v + u * dice(-0.16f, 0.16f) + w * dice(0.10f, 0.35f), v * b);
    block.add(-v + u * dice(-0.16f, 0.16f) - w * dice(0.05f, 0.40f), v * -b);
    // Corners cut off
    for (const auto& [su, sv] : {std::pair{1.0f, 1.0f}, {-1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}}) {
        if (dice() < 0.3f) continue;
        const float share = dice(0.35f, 0.65f); // of the long side it takes
        block.add(u * (su * b * 0.9f) + v * (sv * a * dice(0.55f, 1.0f)) + w * dice(0.0f, 0.2f), u * (su * a * share) + v * (sv * b));
    }
    block.add(-w, w * -1.3f);
    block.radius = std::sqrt(a * a + b * b + std::max(c, 1.3f) * std::max(c, 1.3f)) + 0.05f;
    return block;
}

// Which part of the surface a point belongs to
// (below kEdgeOfMask: block * 16 + face; from there up to kCore: the outline of the mask, one part per dished face of it)
// What is built: its front, its sides (+ Side), steps in its front where stones are missing (+ Side), and the same of the wall behind
enum Part : int {
    kEdgeOfMask = 1 << 28, kCore = 1 << 29, kFront = kCore + 1, kSides = kCore + 8, kStep = kCore + 16, kBackFace = kCore + 32, kBackSides = kCore + 40,
    kBackCut = 3 << 28, kRear = 1 << 30
};
enum Side : int { Right, Up, Left, Down, Slanted };
bool onEdge(int part) { return part >= kEdgeOfMask && part < kCore; }
bool ofBack(int part) { return (part >= kBackFace && part < kBackSides + 8) || (part >= kBackCut && part < kRear); }

// The rock of a tile as a function of the place: positive inside
class Rock {
public:
    Rock(const Plan& plan, const GroundRelief::Look& look, float x0, float y0, float x1, float y1) : plan_(plan), look_(look) {
        strew(x0, y0, x1, y1);
        // Which blocks reach into which cube of 1 m
        bx_ = (int)std::floor(x0), by_ = (int)std::floor(y0), bz_ = (int)std::floor(-look.depth - 1);
        nx_ = (int)std::ceil(x1) - bx_ + 1, ny_ = (int)std::ceil(y1) - by_ + 1, nz_ = 3 - bz_;
        near_.resize((size_t)(nx_ * ny_ * nz_));
        for (size_t i = 0; i < blocks_.size(); ++i) {
            const Block& b = blocks_[i];
            const float  r = b.radius;
            for (int z = std::max((int)std::floor(b.middle.z - r) - bz_, 0); z <= std::min((int)std::floor(b.middle.z + r) - bz_, nz_ - 1); ++z)
                for (int y = std::max((int)std::floor(b.middle.y - r) - by_, 0); y <= std::min((int)std::floor(b.middle.y + r) - by_, ny_ - 1); ++y)
                    for (int x = std::max((int)std::floor(b.middle.x - r) - bx_, 0); x <= std::min((int)std::floor(b.middle.x + r) - bx_, nx_ - 1); ++x) {
                        const Vec3 m = Vec3{(float)(bx_ + x) + 0.5f, (float)(by_ + y) + 0.5f, (float)(bz_ + z) + 0.5f} - b.middle;
                        if (dot(m, m) < (r + 0.9f) * (r + 0.9f)) near_[(size_t)((z * ny_ + y) * nx_ + x)].push_back((uint16_t)i);
                    }
        }
    }

    float value(const Vec3& p, int* part = nullptr) const {
        const Place at = placeOf(p);
        return value(p, at, part);
    }
    // For a whole column: what does not depend on z only once
    struct Place {
        float edge, room, broken, steep; // steep: 1 on the way to an edge, 0 along the middle of the rock
        float stone = 0, front = kWallFront;     // share of what is built, and how far it reaches before the plane (m)
        float back = -kFar, ragged = 0;          // the wall behind
    };
    Place placeOf(const Vec3& p) const {
        Place at{plan_.at(plan_.edge, p.x, p.y), plan_.at(plan_.room, p.x, p.y), plan_.at(plan_.broken, p.x, p.y),
                 std::min(length(plan_.slope(p.x, p.y, kCell)), 1.0f)};
        if (!plan_.stone.empty()) {
            at.stone = plan_.at(plan_.stone, p.x, p.y);
            if (at.stone > 0) at.front = frontAt(p, at);
        }
        if (!plan_.back.empty()) at.back = plan_.at(plan_.back, p.x, p.y), at.ragged = plan_.at(plan_.ragged, p.x, p.y);
        return at;
    }

    float value(const Vec3& p, const Place& at, int* part) const {
        if (at.stone <= 0 && at.back <= -kFar) return rockValue(p, at, part);
        int   which = kRear, other = kRear;
        float f = at.stone > 0.5f ? builtValue(p, at, part ? &which : nullptr) : rockValue(p, at, part ? &which : nullptr);
        if (at.stone > 0 && at.stone < 1) // (between the two: the bulge of the rock runs out on the wall)
            f = at.stone > 0.5f ? lerp(rockValue(p, at, nullptr), f, at.stone) : lerp(f, builtValue(p, at, nullptr), at.stone);
        if (at.back > -kFar)
            if (const float behind = backValue(p, at, part ? &other : nullptr); behind > f) f = behind, which = other;
        if (part) *part = which;
        return f;
    }

    float rockValue(const Vec3& p, const Place& at, int* part) const {
        int   which = kEdgeOfMask;
        float f = edgeValue(p, at, part ? &which : nullptr);
        if (f < -0.35f) {
            if (part) *part = which;
            return f;
        }
        const float rear = p.z + look_.depth * 0.85f;
        if (rear < f) f = rear, which = kRear;
        // (deep inside nothing shows)
        const float core = coreValue(p, at);
        if (core < f) {
            float best = core;
            int   of = kCore;
            for (const uint16_t i : blocksAt(p)) {
                int face = 0;
                const float v = blockValue(blocks_[i], p, best, face);
                if (v > best) best = v, of = i * 16 + face;
                if (best >= f) break;
            }
            if (best < f) f = best, which = of;
        }
        if (part) *part = which;
        return f;
    }

    // The normal of a part at a place on it
    Vec3 normal(const Vec3& p, int part) const {
        if (part == kRear) return {0, 0, -1};
        if ((part >= kFront && part < kBackCut) || (part >= kBackCut && part < kRear)) return builtNormal(p, part);
        if (part < kEdgeOfMask) return blocks_[(size_t)(part / 16)].faces[(size_t)(part % 16)].n;
        const float h = 0.12f;
        const Vec3 dish = onEdge(part) ? dishAt(p, spacing(placeOf(p)), part).at : Vec3{};
        auto f = [&](const Vec3& q) { return part == kCore ? coreValue(q, placeOf(q)) : edgeValue(q, placeOf(q), nullptr, &dish); };
        const Vec3 g{f({p.x + h, p.y, p.z}) - f({p.x - h, p.y, p.z}), f({p.x, p.y + h, p.z}) - f({p.x, p.y - h, p.z}),
                     f({p.x, p.y, p.z + h}) - f({p.x, p.y, p.z - h})};
        const float len = length(g);
        return len > 1e-5f ? g * (-1.0f / len) : Vec3{0, 0, 1};
    }

    struct Rims { float edge, gap; }; // m along the face: to where it ends in the air, to where another part stands out of it
    Rims rims(const Vec3& p, int part, const Vec3& n) const {
        const Place at = placeOf(p);
        Rims r{kEdgeReach, kGapReach};
        if (part >= kBackCut && part < kRear) return {std::min(dishAt(p, kCutSize, part).ridge, kEdgeReach), kGapReach};
        if (part >= kBackFace && part < kBackSides + 8) return {std::clamp(part == kBackFace ? at.back : p.z + look_.backDistance + kBackThick, 0.0f, kEdgeReach), kGapReach};
        if (part >= kFront && part < kBackFace) return {std::clamp(part == kFront ? at.edge - 0.1f : at.front - p.z, 0.0f, kEdgeReach), kGapReach};
        auto along = [&](float value, const Vec3& other) { // how far away along the face the other part is
            const float c = dot(n, other);
            return std::max(value, 0.0f) / std::sqrt(std::max(1 - c * c, 0.02f));
        };
        if (!onEdge(part)) {
            int which = kEdgeOfMask;
            const float v = edgeValue(p, at, &which);
            if (v < kEdgeReach) r.edge = std::min(r.edge, along(v, normal(p, which)));
        } else if (dishes(p, at) > 0.05f) r.edge = std::min(r.edge, dishAt(p, spacing(at), part).ridge);
        const int own = part < kEdgeOfMask ? part / 16 : -1;
        if (own >= 0) {
            const Block& b = blocks_[(size_t)own];
            for (int i = 0; i < b.count; ++i)
                if (i != part % 16) r.edge = std::min(r.edge, along(b.faces[(size_t)i].d - dot(b.faces[(size_t)i].n, p - b.middle), b.faces[(size_t)i].n));
        }
        float inside = -1e9f; // of the blocks and the core together: the wall of the mask ends where they do
        if (part != kCore) {
            const float v = coreValue(p, at);
            inside = v;
            if (own >= 0) r.gap = std::min(r.gap, along(-v, {0, 0, 1}));
        }
        for (const uint16_t i : blocksAt(p)) {
            if (i == own) continue;
            int face = 0;
            const float v = blockValue(blocks_[i], p, -kGapReach, face);
            if (v <= -kGapReach) continue;
            if (!onEdge(part)) r.gap = std::min(r.gap, along(-v, blocks_[i].faces[(size_t)face].n));
            else inside = std::max(inside, v);
        }
        if (onEdge(part)) r.edge = std::min(r.edge, std::max(inside, 0.0f));
        return r;
    }

    // Whether the front there is a soft sheet: it has no steps
    bool bends(const Vec3& p) const { return !plan_.skin.empty() && sheetBend(look_.skins[plan_.skin[plan_.nodeNear(p.x, p.y)] & 7].pattern) != 0; }

    // The side of a step in the front of a wall, seen along an axis of the lattice: the front itself has no such faces
    static int stepTowards(int side) { return kStep + side; }

    const Block* blockOfPart(int part) const { return part < kEdgeOfMask ? &blocks_[(size_t)(part / 16)] : nullptr; }

private:
    static constexpr float kCutSize = 0.7f; // m, of the faces a broken wall shows

    // How far what is built reaches before the plane there
    float frontAt(const Vec3& p, const Place& at) const {
        const size_t node = plan_.nodeNear(p.x, p.y);
        const GroundRelief::Look::Skin& skin = look_.skins[plan_.skin[node] & 7];
        if (skin.pattern == Pattern::Tiles) return 0.15f + std::min(std::max(at.edge, 0.0f) * 0.55f, 0.75f); // (a roof is round or has its hips)
        if (at.broken < 0.03f || beamed(skin.pattern)) return kWallFront;
        if (clad(skin)) return plateFront(p, at, skin, plan_.skin[node] >> 3);
        if (const float bend = sheetBend(skin.pattern); bend != 0) return kWallFront + bend * at.broken * at.broken;
        // Around a crater whole stones are missing in the front, others sit loose
        const Stone stone = skin.pattern == Pattern::Studs ? brickAt(p.x, p.y, std::max(skin.blockWidth, 0.3f), std::max(skin.blockHeight, 0.2f))
                          : skin.pattern == Pattern::Board ? fieldAt(p.x, p.y, std::max(skin.blockWidth, 0.25f), std::max(skin.blockHeight, 0.25f))
                          : skin.pattern == Pattern::Glazing ? fieldAt(p.x, p.y, std::max(skin.blockWidth, 0.5f), std::max(skin.blockHeight, 1.0f))
                          : skin.pattern == Pattern::Blocks ? stoneAt(p.x, p.y, std::max(skin.blockWidth, 0.3f), std::max(skin.blockHeight, 0.15f), plan_.skin[node] >> 3)
                                                            : stoneAt(p.x, p.y, skin.blockWidth, skin.blockHeight, plan_.skin[node] >> 3);
        const float torn = plan_.at(plan_.broken, (stone.left + stone.right) / 2, (stone.low + stone.high) / 2);
        const std::array<float, 4> own = drawn(stone.column, stone.row, 41);
        // (the shader of what is crafted tells from the depth whether one is missing: those that hold sit firmly)
        if (skin.pattern >= Pattern::Cardboard) return kWallFront - (own[0] < torn * 1.5f - 0.25f ? 0.20f + 0.22f * own[1] : 0.0f);
        return kWallFront - (own[0] < torn * 1.5f - 0.25f ? 0.16f + 0.42f * own[1] : 0.07f * own[1] * torn);
    }
    // Around a crater plates are missing, and those that hold are bent away from the wall towards it
    float plateFront(const Vec3& p, const Place& at, const GroundRelief::Look::Skin& skin, int arrangement) const {
        const Stone plate = plateAt(p.x, p.y, skin.blockWidth, skin.blockHeight, std::min(0.72f * skin.roughness, 0.40f), arrangement);
        const float torn = plan_.at(plan_.broken, (plate.left + plate.right) / 2, (plate.low + plate.high) / 2);
        const std::array<float, 4> own = drawn(plate.column, plate.row, 45);
        if (own[1] < torn * 1.15f - 0.35f) return kWallFront - 0.26f - 0.10f * own[2];
        return kWallFront + bendOf(own[2]) * at.broken * at.broken;
    }
    static float bendOf(float random) { return 0.14f + 0.28f * random; } // m, at the edge of the crater
    float builtValue(const Vec3& p, const Place& at, int* which) const {
        float f = at.edge;
        if (p.z > kLip) f -= (p.z - kLip) * 0.30f;
        if (which) *which = kSides + sideOf(plan_.slope(p.x, p.y, 0.15f));
        if (at.broken > 0.02f && f < 0.6f && f > -0.4f) { // torn open: what the wall is filled with, in lumps
            const Pattern pattern = look_.skins[plan_.skin[plan_.nodeNear(p.x, p.y)] & 7].pattern;
            const Dish d = dishAt(p, 0.95f);
            f -= lumpsOf(pattern) * smoothstep(0.02f, 0.5f, at.broken) * std::max(1 - d.away, 0.0f) * lerp(0.35f, 1.0f, smoothstep(0.05f, 0.50f, std::abs(p.z + 0.05f)));
            if (which && at.broken > 0.25f) *which = d.part;
        }
        if (const float front = at.front - p.z; front < f) {
            f = front;
            if (which) *which = kFront;
        }
        if (const float rear = p.z + look_.depth * 0.85f; rear < f) {
            f = rear;
            if (which) *which = kRear;
        }
        return f;
    }
    float backValue(const Vec3& p, const Place& at, int* which) const {
        const float front = -look_.backDistance - p.z, rear = -front + kBackThick;
        // (the walls of a window stand apart towards the room)
        float f = at.back - 0.22f * std::clamp(rear / kBackThick, 0.0f, 1.0f) * smoothstep(1.2f, 0.2f, at.back);
        if (which) *which = kBackSides + sideOf(plan_.slopeOf(plan_.back, p.x, p.y, 0.15f));
        if (at.ragged > 0.02f && std::abs(f) < 0.7f) {
            const Dish d = dishAt(p, kCutSize);
            f -= 0.34f * at.ragged * std::max(1 - d.away, 0.0f);
            if (which && at.ragged > 0.3f) *which = kBackCut + (d.part - kEdgeOfMask);
        }
        if (front < f) {
            f = front;
            if (which) *which = kBackFace;
        }
        if (rear < f) {
            f = rear;
            if (which) *which = kRear;
        }
        return f;
    }
    // Upright and level faces are told apart, so the corner between them stays sharp. inwards: the slope of the distance to the edge
    static int sideOf(const Vec3& inwards) {
        const float x = std::abs(inwards.x), y = std::abs(inwards.y);
        if (x < 0.22f * y) return inwards.y > 0 ? Down : Up;
        if (y < 0.22f * x) return inwards.x > 0 ? Left : Right;
        return Slanted;
    }
    Vec3 builtNormal(const Vec3& p, int part) const {
        if (part == kFront || part == kBackFace) {
            const Place at = placeOf(p);
            const GroundRelief::Look::Skin* skin = part == kBackFace || plan_.skin.empty() ? nullptr : &look_.skins[plan_.skin[plan_.nodeNear(p.x, p.y)] & 7];
            if (skin && (clad(*skin) || sheetBend(skin->pattern) != 0) && at.broken > 0.03f && std::abs(at.front - kWallFront) > 1e-4f && (at.front > kWallFront || !clad(*skin))) {
                const Vec3 to = plan_.slopeOf(plan_.broken, p.x, p.y, 0.2f) * (-2 * (at.front - kWallFront) / at.broken); // (of plateFront and sheetBend)
                return normalize(Vec3{to.x, to.y, 1});
            }
            if (part == kBackFace || plan_.skin.empty() || look_.skins[plan_.skin[plan_.nodeNear(p.x, p.y)] & 7].pattern != Pattern::Tiles) return {0, 0, 1};
            const Vec3 in = plan_.slope(p.x, p.y, 0.3f);
            const float round = at.edge < 1.36f ? 0.55f : 0.0f;
            return normalize(Vec3{-in.x * round, -in.y * round, 1});
        }
        if (part >= kBackCut) {
            const Vec3 dish = dishAt(p, kCutSize, kEdgeOfMask + (part - kBackCut)).at, in = plan_.slopeOf(plan_.back, p.x, p.y, 0.2f);
            return normalize(Vec3{-in.x, -in.y, 0.25f} + (dish - p) * 0.8f);
        }
        const bool of = ofBack(part);
        const int  side = part - (of ? kBackSides : part >= kStep ? kStep : kSides);
        constexpr Vec3 kAxes[] = {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
        Vec3 n{};
        if (side < Slanted) n = kAxes[side];
        else {
            const Vec3 in = plan_.slopeOf(of ? plan_.back : plan_.edge, p.x, p.y, 0.2f);
            n = length(in) > 1e-3f ? normalize(in) * -1.0f : Vec3{0, 1, 0};
        }
        if (part < kStep) n.z = p.z > kLip ? 0.30f : 0.0f;
        else if (of) n.z = 0.24f;
        return normalize(n);
    }

    const Plan&               plan_;
    const GroundRelief::Look& look_;
    std::vector<Block>        blocks_;
    std::vector<std::vector<uint16_t>> near_;
    int bx_ = 0, by_ = 0, bz_ = 0, nx_ = 0, ny_ = 0, nz_ = 0;

    const std::vector<uint16_t>& blocksAt(const Vec3& p) const {
        const int x = std::clamp((int)std::floor(p.x) - bx_, 0, nx_ - 1), y = std::clamp((int)std::floor(p.y) - by_, 0, ny_ - 1);
        const int z = std::clamp((int)std::floor(p.z) - bz_, 0, nz_ - 1);
        return near_[(size_t)((z * ny_ + y) * nx_ + x)];
    }
    static float blockValue(const Block& b, const Vec3& p, float over, int& face) { // over: less is not wanted exactly
        const Vec3 q = p - b.middle;
        float v = 1e9f;
        for (int i = 0; i < b.count; ++i) {
            const float to = b.faces[(size_t)i].d - dot(b.faces[(size_t)i].n, q);
            if (to < v && (v = to, face = i, v <= over)) return v;
        }
        return v;
    }

    // The hard outline: in the plane exactly the mask. In front of it the rim is cut off at a slant (a crater wider: a
    // bowl), behind it the walls and ceilings of holes come in a little, so one sees them; torn rock has dished faces
    // which: the dished face the place belongs to; dish: the middle of the one to go by instead of the nearest
    float edgeValue(const Vec3& p, const Place& at, int* which = nullptr, const Vec3* dish = nullptr) const {
        float f = std::min(at.edge, kMaxFront - 0.3f - p.z); // (the lattice must close in front)
        if (p.z > 0) { // (the slant begins now nearer, now further in front: no straight line along the wall)
            const float begin = 0.05f + 0.40f * smoothstep(0.35f, 0.65f, noise3({p.x * 0.9f, p.y * 0.9f + 5.1f, 12.5f}));
            f -= std::max(p.z - begin, 0.0f) * lerp(0.60f, 1.05f, at.broken);
        }
        else f += comesIn(p, at);
        const float amount = f > -0.4f && f < 0.6f ? dishes(p, at) : 0.0f;
        if (amount > 0) {
            const float size = spacing(at);
            float away;
            if (dish) away = dot(p - *dish, p - *dish) / (size * size);
            else {
                const Dish d = dishAt(p, size);
                away = d.away;
                if (which) *which = d.part;
            }
            f -= amount * std::max(1 - away, 0.0f);
        }
        return f;
    }
    // How deep the dished faces of the outline are there (m): in the plane it stays what the mask says but for some cm
    float dishes(const Vec3& p, const Place& at) const {
        return lerp(p.z < 0 ? 0.42f : 0.55f, 0.42f, at.broken) * lerp(0.22f, 1.0f, smoothstep(0.05f, 0.50f, std::abs(p.z + 0.05f))) * std::min(look_.roughness * 1.6f, 1.0f);
    }
    static float spacing(const Place& at) { return at.broken > 0.02f ? 0.95f : 1.9f; } // m between their middles
    // How far the stones of walls and ceilings may stand out behind the plane (m). Where that begins wanders along the
    // wall, in one place right behind the plane, in the next a meter further back: at one depth everywhere it would draw a
    // straight groove along every wall one looks at from the side
    static float comesIn(const Vec3& p, const Place& at) {
        if (at.room <= 0 || p.z > -0.12f) return 0;
        const float back = smoothstep(0.30f, 0.70f, noise3({p.x * 0.85f + 7.7f, p.y * 0.85f, 91.5f}));
        return at.room * smoothstep(-0.12f - 0.85f * back, -1.0f - 1.3f * back, p.z);
    }
    // The nearest of the points of a jittered lattice (or the one of this part): each is the middle of a dished face
    struct Dish {
        Vec3  at;        // m
        float away = 1e9f;  // squared distance, 1 = the spacing
        float ridge = 0; // m to where the next one is as near
        int   part = kEdgeOfMask;
    };
    static Dish dishAt(const Vec3& p, float size, int wanted = 0) {
        const Vec3 q = p * (1 / size);
        const int  cx = (int)std::floor(q.x), cy = (int)std::floor(q.y), cz = (int)std::floor(q.z);
        std::array<Vec3, 27>  points;
        std::array<float, 27> away;
        size_t best = 0, n = 0;
        int    part = 0;
        for (int k = -1; k <= 1; ++k)
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i, ++n) {
                    const uint32_t h = hashOf(cx + i, cy + j, cz + k);
                    points[n] = {(float)(cx + i) + 0.1f + 0.8f * (float)(h & 1023u) / 1023.0f, (float)(cy + j) + 0.1f + 0.8f * (float)(h >> 10 & 1023u) / 1023.0f,
                                 (float)(cz + k) + 0.1f + 0.8f * (float)(h >> 20 & 1023u) / 1023.0f};
                    const Vec3 r = points[n] - q;
                    away[n] = dot(r, r);
                    const int own = kEdgeOfMask + (int)(h & 0xFFFFFFu);
                    if (own == wanted || n == 0 || (part != wanted && away[n] < away[best])) best = n, part = own;
                }
        Dish dish{points[best] * size, away[best], 1e9f, part};
        for (size_t i = 0; i < n; ++i)
            if (i != best) dish.ridge = std::min(dish.ridge, std::max(away[i] - away[best], 0.0f) / (2 * std::max(length(points[i] - points[best]), 1e-3f)) * size);
        return dish;
    }
    // What fills the gaps between the blocks: deep in them, but up to the plane where the rock ends
    float coreValue(const Vec3& p, const Place& at) const {
        const float front = lerp(0.12f, -0.45f - 0.5f * look_.roughness, smoothstep(0.5f, 1.5f, at.edge));
        float f = front - p.z;
        // (a thin wall stays closed: along its middle the core is left)
        if (p.z < -0.4f) f = std::min(f, at.edge - 0.9f * look_.roughness * at.steep * smoothstep(-0.4f, -1.2f, p.z));
        return f;
    }

    void strew(float x0, float y0, float x1, float y1) {
        const float width = std::max(look_.plates, 0.4f);
        // The big ones in front, small ones behind them where they leave room, and rows of them back into the depth
        // (a stone counts from wherever it still reaches the tile; those behind the plane are moved to the edge of the rock,
        // so as far as the plan knows it around them)
        const float reach = width * 1.75f + 1.5f, deep = 5.2f; // (radius 2.55, moved by up to 2.1)
        const float left = x0, low = y0, right = x1, high = y1;
        x0 -= reach, y0 -= reach, x1 += reach, y1 += reach;
        front(x0, y0, x1, y1, width * 1.22f, width * 0.80f, 1.0f, 0x1F3u);
        front(x0, y0, x1, y1, width * 0.80f, width * 0.62f, 0.55f, 0x8A5u);
        // Smaller ones along upright walls: the core reaches the plane there and would show as a smooth pillar
        const float beside = std::min(width * 0.62f + 1.4f, deep);
        front(left - beside, low - beside, right + beside, high + beside, width * 0.40f, width * 0.27f, 0.30f, 0x6C1u, true);
        for (float z = -1.7f; z > -look_.depth; z -= 1.9f) behind(left - deep, low - deep, right + deep, high + deep, z, width);
    }
    float leaning(float x, float y) const { // the long axis of the blocks there (radians): one way, in places the other
        const float way = noise3({x * 0.055f + 3.3f, y * 0.07f, 40.5f});
        return radians(look_.lean) * (way > 0.36f ? 1.0f : -0.85f);
    }
    void front(float x0, float y0, float x1, float y1, float stepX, float stepY, float size, uint32_t salt, bool walls = false) {
        for (int j = (int)std::floor(y0 / stepY); j <= (int)std::floor(y1 / stepY); ++j)
            for (int i = (int)std::floor(x0 / stepX); i <= (int)std::floor(x1 / stepX); ++i) {
                Dice dice{hashOf(i, j, (int)salt)};
                const float x = ((float)i + ((j & 1) ? 0.5f : 0.0f) + dice(0.12f, 0.88f)) * stepX, y = ((float)j + dice(0.15f, 0.85f)) * stepY;
                if (walls) {
                    const float edge = plan_.at(plan_.edge, x, y);
                    if (edge < 0.1f || edge > 1.6f) continue;
                    const Vec3 inwards = plan_.slope(x, y, 0.4f);
                    if (std::abs(inwards.x) < 0.75f) continue;
                }
                const float grown = dice();
                const float a = look_.plates * size * lerp(0.68f, 1.30f, grown * grown), b = a * dice(0.44f, 0.64f);
                const float out = walls ? dice(0.0f, 0.55f) : size < 1 ? dice(-0.75f, -0.05f) : dice(0.10f, 1.0f); // how far it stands out
                const float turn = leaning(x, y) + radians(dice(-13.0f, 13.0f)), tip = dice(-0.16f, 0.16f);
                const Vec3 u = normalize(Vec3{std::cos(turn), std::sin(turn), tip}), v = normalize(cross({0, 0, 1}, u)), w = cross(u, v);
                const float top = 0.25f + look_.bulge * 0.25f + (look_.bulge * 0.35f + look_.roughness * 0.95f) * out;
                const float c = 1.15f;
                Block block = blockOf({x, y, std::min(top, kMaxFront - 0.7f) - c}, u, v, w, a, b, c, dice);
                put(block, turn, dice());
            }
    }
    void behind(float x0, float y0, float x1, float y1, float z, float width) {
        const float step = width * 0.95f;
        const int   k = (int)std::lround(z * 10);
        for (int j = (int)std::floor(y0 / step); j <= (int)std::floor(y1 / step); ++j)
            for (int i = (int)std::floor(x0 / step); i <= (int)std::floor(x1 / step); ++i) {
                Dice dice{hashOf(i, j, k)};
                float x = ((float)i + dice()) * step, y = ((float)j + dice()) * step;
                const float a = std::min(width * dice(0.55f, 0.95f), 1.7f), b = a * dice(0.5f, 0.75f);
                const float turn = leaning(x, y) + radians(dice(-25.0f, 25.0f)), roll = dice(0.0f, 2 * kPi), tip = dice(-0.5f, 0.5f);
                const float depth = plan_.at(plan_.edge, x, y);
                if (depth < -0.4f || depth > a + 0.6f) continue; // (in the air there is no rock, deep inside nobody sees it)
                // At the edge of the rock, some further out than others
                const Vec3  inwards = plan_.slope(x, y, 0.4f);
                const float out = dice(-0.85f, 0.70f), shift = b * 0.9f - out - depth;
                x += inwards.x * shift, y += inwards.y * shift;
                const Vec3 u = normalize(Vec3{std::cos(turn), std::sin(turn), tip}), side = normalize(cross({0, 0, 1}, u)), front = cross(u, side);
                const Vec3 v = side * std::cos(roll) + front * std::sin(roll), w = cross(u, v);
                Block block = blockOf({x, y, z + dice(-0.5f, 0.5f)}, u, v, w, a, b, b * dice(0.8f, 1.1f), dice);
                if (block.across.y < 0) block.across = -block.across;
                put(block, turn, dice());
            }
    }
    void put(Block& block, float turn, float random) {
        const float half = turn / kPi;
        block.angle = half - std::floor(half), block.random = random;
        if (blocks_.size() < 0xFFFF) blocks_.push_back(block);
    }
};

int8_t snorm(float v) { return (int8_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f); }

// A color a little lighter or darker, warmer or cooler
uint32_t varied(uint32_t rgb, float light, float warm) {
    auto channel = [&](int shift, float k) { return (uint32_t)std::clamp((float)(rgb >> shift & 255u) * light * k, 0.0f, 255.0f) << shift; };
    return channel(16, 1 + warm) | channel(8, 1.0f) | channel(0, 1 - warm);
}

// --- What grows: blades on open ground, strands and leaves over its edge ---

// far: seen from the side only or lying far behind: a single triangle
void addBlade(ReliefMesh& mesh, const Vec3& foot, const Vec3& up, const GroundRelief::Look& look, uint32_t seed, float light, bool far) {
    const float a = unit(seed), b = unit(mix(seed)), c = unit(mix(seed + 7)), d = unit(mix(seed + 13));
    const float turn = a * 2 * kPi, high = look.bladeHeight * (0.40f + 0.75f * b * b + 0.25f * c), wide = (0.040f + 0.034f * d) * (far ? 1.5f : 1.0f);
    const Vec3  side{std::cos(turn) * wide, 0, std::sin(turn) * wide * 0.6f};
    const Vec3  lean{(c - 0.5f) * high * 1.1f, 0, (d - 0.30f) * high * 0.7f};
    const Vec3  n = normalize(up + Vec3{(a - 0.5f) * 0.5f, 0.25f, 0.45f});
    const uint32_t rgb = varied(look.bladeColor, 0.78f + 0.42f * c, (d - 0.5f) * 0.22f);
    const uint32_t at = (uint32_t)mesh.vertices.size();
    const Vec3 tip = foot + up * high + lean;
    mesh.vertices.push_back(vertexOf(foot - side, n, 0, rgb, ReliefVertex::Plant, light, 0, a));
    mesh.vertices.push_back(vertexOf(foot + side, n, 0, rgb, ReliefVertex::Plant, light, 0, a));
    if (!far) {
        const Vec3 middle = foot + up * (high * 0.55f) + lean * 0.35f;
        mesh.vertices.push_back(vertexOf(middle - side * 0.75f, n, 0.35f, rgb, ReliefVertex::Plant, light, 0.55f, a));
        mesh.vertices.push_back(vertexOf(middle + side * 0.75f, n, 0.35f, rgb, ReliefVertex::Plant, light, 0.55f, a));
    }
    mesh.vertices.push_back(vertexOf(tip, n, 1, rgb, ReliefVertex::Plant, light, 1, a));
    if (far)
        for (uint32_t i : {0u, 1u, 2u}) mesh.indices.push_back(at + i);
    else
        for (uint32_t i : {0u, 1u, 2u, 1u, 3u, 2u, 2u, 3u, 4u}) mesh.indices.push_back(at + i);
}

void addLeaf(ReliefMesh& mesh, const Vec3& at, const Vec3& out, const GroundRelief::Look& look, uint32_t seed, float light) {
    const float a = unit(seed), b = unit(mix(seed)), c = unit(mix(seed + 7)), d = unit(mix(seed + 13));
    const float size = 0.17f + 0.17f * b;
    // It hangs down along the rock and stands off it with its tip
    const Vec3 n = normalize(out + Vec3{(a - 0.5f) * 0.9f, 0.45f + 0.5f * c, 0.35f});
    Vec3 down = normalize(Vec3{(d - 0.5f) * 1.5f, -1.0f, 0.25f});
    down = normalize(down - n * dot(down, n));
    const Vec3 side = cross(n, down), base = at + out * (0.08f + 0.12f * c);
    const uint32_t rgb = varied(look.leafColor, 0.72f + 0.55f * c, (a - 0.5f) * 0.25f);
    const uint32_t first = (uint32_t)mesh.vertices.size();
    const Vec3 middle = base + down * (size * 0.45f) + n * (size * 0.10f);
    mesh.vertices.push_back(vertexOf(base, n, 0.05f, rgb, ReliefVertex::Plant, light, 0.35f, a));
    mesh.vertices.push_back(vertexOf(middle - side * (size * 0.42f), normalize(n - side * 0.35f), 0.15f, rgb, ReliefVertex::Plant, light, 0.65f, a));
    mesh.vertices.push_back(vertexOf(middle + side * (size * 0.42f), normalize(n + side * 0.35f), 0.15f, rgb, ReliefVertex::Plant, light, 0.65f, a));
    mesh.vertices.push_back(vertexOf(base + down * size, n, 0.3f, rgb, ReliefVertex::Plant, light, 1, a));
    for (uint32_t i : {0u, 1u, 2u, 1u, 3u, 2u}) mesh.indices.push_back(first + i);
}

// A strand of the carpet over an edge: it leaves the rock, bends over and hangs; `size` m long
void addStrand(ReliefMesh& mesh, const Vec3& at, const Vec3& out, const GroundRelief::Look& look, uint32_t seed, float light, float size) {
    const float a = unit(seed), b = unit(mix(seed)), c = unit(mix(seed + 7)), d = unit(mix(seed + 13));
    const float wide = 0.060f + 0.060f * b, off = 0.12f + 0.20f * c, sideways = (d - 0.5f) * size * 0.5f;
    const Vec3  flat = normalize(Vec3{out.x, 0, std::max(out.z, 0.25f)}), side = normalize(Vec3{flat.z, (a - 0.5f) * 0.6f, -flat.x}) * wide;
    const uint32_t rgb = varied(look.leafColor, 0.70f + 0.50f * c, (a - 0.5f) * 0.22f);
    const uint32_t first = (uint32_t)mesh.vertices.size();
    const Vec3 points[] = {at, at + flat * off + Vec3{sideways * 0.2f, -size * 0.18f, 0}, at + flat * (off * 1.05f) + Vec3{sideways * 0.6f, -size * 0.60f, 0},
                           at + flat * (off * 0.6f) + Vec3{sideways, -size, 0}};
    const float widths[] = {0.7f, 1.0f, 0.8f, 0}, lit[] = {0.55f, 0.95f, 0.80f, 1.0f}, sway[] = {0, 0.1f, 0.35f, 0.6f};
    const Vec3  normals[] = {normalize(flat + Vec3{0, 1.3f, 0}), normalize(flat + Vec3{0, 0.7f, 0}), normalize(flat + Vec3{0, 0.15f, 0}), flat};
    for (int i = 0; i < 4; ++i) {
        if (i < 3) mesh.vertices.push_back(vertexOf(points[i] - side * widths[i], normalize(normals[i] - side * 4.0f), sway[i], rgb, ReliefVertex::Plant, light, lit[i], a));
        mesh.vertices.push_back(vertexOf(points[i] + side * widths[i], normalize(normals[i] + side * 4.0f), sway[i], rgb, ReliefVertex::Plant, light, lit[i], a));
    }
    for (uint32_t i : {0u, 1u, 2u, 1u, 3u, 2u, 2u, 3u, 4u, 3u, 5u, 4u, 4u, 5u, 6u}) mesh.indices.push_back(first + i);
}

// Directions over a ball, evenly spread
const std::array<Vec3, 40>& directions() {
    static const std::array<Vec3, 40> list = [] {
        std::array<Vec3, 40> to;
        for (size_t i = 0; i < to.size(); ++i) {
            const float y = 1 - 2 * ((float)i + 0.5f) / (float)to.size(), r = std::sqrt(1 - y * y), turn = (float)i * 2.399963f;
            to[i] = {std::cos(turn) * r, y, std::sin(turn) * r};
        }
        return to;
    }();
    return list;
}

} // namespace

uint32_t mix(uint32_t h) {
    h = h * 747796405u + 2891336453u;
    h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;
    return (h >> 22) ^ h;
}
uint32_t hashOf(int x, int y, int z) {
    return mix((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u);
}
uint8_t unorm(float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); }

ReliefVertex vertexOf(const Vec3& p, const Vec3& n, float sway, uint32_t rgb, ReliefVertex::Kind kind, float light, float along,
                      float random) {
    return {p, {snorm(n.x), snorm(n.y), snorm(n.z), snorm(sway)},
            {(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255}, {kind, unorm(light), unorm(along), unorm(random)}};
}

void finish(ReliefMesh& mesh) {
    // A ground keeps a few hundred of these: what growing the lists left unused would be a quarter more memory
    mesh.vertices.shrink_to_fit(), mesh.indices.shrink_to_fit();
    mesh.number = nextReliefNumber();
    mesh.lo = {1e9f, 1e9f, 1e9f}, mesh.hi = {-1e9f, -1e9f, -1e9f};
    for (const ReliefVertex& v : mesh.vertices) {
        mesh.lo = {std::min(mesh.lo.x, v.position.x), std::min(mesh.lo.y, v.position.y), std::min(mesh.lo.z, v.position.z)};
        mesh.hi = {std::max(mesh.hi.x, v.position.x), std::max(mesh.hi.y, v.position.y), std::max(mesh.hi.z, v.position.z)};
    }
}

Mask::Mask(const PixelGround& g, const GroundRelief::Covers& covers, const GroundRelief::Whole* whole, int col, int row, int w, int h)
    : c0(col), r0(row), width(w), height(h), pixel(g.pixelSize()), left(g.left), top(g.top()) {
    solid.resize((size_t)width * (size_t)height);
    for (int r = 0; r < height; ++r)
        for (int c = 0; c < width; ++c) solid[(size_t)r * (size_t)width + (size_t)c] = g.solid(c0 + c, r0 + r);
    rock = solid;
    for (const GroundRelief::Cover& p : covers) {
        const int wide = std::abs((int)p.stamp.width), left0 = std::max((int)p.stamp.x, c0), right0 = std::min(p.stamp.x + wide, c0 + width);
        for (int r = std::max((int)p.stamp.y, r0); r < std::min(p.stamp.y + p.stamp.height, r0 + height); ++r)
            for (int c = left0; c < right0; ++c)
                if (p.own[(size_t)(r - p.stamp.y) * (size_t)wide + (size_t)(c - p.stamp.x)])
                    rock[(size_t)(r - r0) * (size_t)width + (size_t)(c - c0)] = 0;
    }
    for (const GroundLayer& l : g.layers()) {
        const GroundMask& m = *l.mask;
        const int x = m.x + l.dx, y = m.y + l.dy;
        for (int r = std::max(y, r0); r < std::min(y + m.height, r0 + height); ++r)
            for (int c = std::max(x, c0); c < std::min(x + m.width, c0 + width); ++c)
                if (m.at(c - l.dx, r - l.dy)) {
                    if (landed.empty()) landed.resize(solid.size());
                    const size_t i = (size_t)(r - r0) * (size_t)width + (size_t)(c - c0);
                    landed[i] = 1, rock[i] = 0;
                }
    }
    readSkins(g, 0xFF);
    if (!whole) {
        markTorn();
        return;
    }
    std::vector<uint8_t> gone(solid.size());
    bool any = false;
    for (int r = std::max(-r0, 0); r < std::min(height, g.height() - r0); ++r)
        for (int c = std::max(-c0, 0); c < std::min(width, g.width() - c0); ++c) {
            const size_t i = (size_t)r * (size_t)width + (size_t)c;
            gone[i] = (!solid[i] || (!landed.empty() && landed[i])) && whole->at(c0 + c, r0 + r);
            any |= gone[i] != 0;
        }
    if (any) broken = std::move(gone);
    markTorn();
}

// What was built and is gone was torn away, for everybody who ever sees it: digging leaves the skin of what it takes
void Mask::markTorn() {
    for (size_t i = 0; i < skins.size(); ++i) {
        if (!(skins[i] & 7) || (solid[i] && (landed.empty() || !landed[i]))) continue;
        if (broken.empty()) broken.assign(solid.size(), 0);
        broken[i] = 1;
    }
}

Mask::Mask(const PixelGround& g, int shrink, float floor) : pixel(1.0f / 16), left(g.left / (float)shrink), top(g.top() / (float)shrink) {
    const int per = std::max((int)std::lround((float)shrink * pixel / g.pixelSize()), 1); // pixels of the ground per side of one here
    width = (g.width() + per - 1) / per, height = (g.height() + per - 1) / per;
    solid.resize((size_t)width * (size_t)height);
    for (int r = 0; r < height; ++r) {
        if (g.top() - (float)(r * per) * g.pixelSize() < floor) break;
        for (int c = 0; c < width; ++c) {
            int held = 0;
            for (int y = 0; y < per; ++y)
                for (int x = 0; x < per; ++x) held += g.solid(c * per + x, r * per + y);
            solid[(size_t)r * (size_t)width + (size_t)c] = held * 2 >= per * per;
        }
    }
    rock = solid;
}

void Mask::readSkins(const PixelGround& g, uint8_t bits) {
    skins.clear(), roofed.clear();
    if (!g.skinned()) return;
    bool any = false;
    for (int r = std::max(-r0, 0); r < std::min(height, g.height() - r0); ++r)
        for (int c = std::max(-c0, 0); c < std::min(width, g.width() - c0); ++c)
            if (const uint8_t byte = g.skinByte(c0 + c, r0 + r) & bits) {
                if (!any) skins.assign((size_t)width * (size_t)height, 0), any = true;
                skins[(size_t)r * (size_t)width + (size_t)c] = byte;
            }
    if (any && !(bits & 0x78))
        for (int r = std::max(-r0, 0); r < std::min(height, g.height() - r0); ++r)
            for (int c = std::max(-c0, 0); c < std::min(width, g.width() - c0); ++c)
                if (g.back(c0 + c, r0 + r) >= 0) {
                    if (roofed.empty()) roofed.assign(skins.size(), 0);
                    roofed[(size_t)r * (size_t)width + (size_t)c] = 1;
                }
}

int reachOf(float pixel) { return (kAround + 2) * std::max(1, (int)std::lround(kCell / pixel)); }

// Bricks have studs wherever their upper side is level and free: in rows from the front to the back, from a tile those that stand in it.
// light: how much of it reaches a place that looks up
static void addStuds(ReliefMesh& mesh, const Mask& m, const Plan& plan, const GroundRelief::Look& look, int col, int row, auto&& light) {
    for (int skin = 1; skin < kReliefSkins; ++skin) {
        const GroundRelief::Look::Skin& of = look.skins[(size_t)skin];
        if (of.pattern != Pattern::Studs || m.skins.empty()) continue;
        const float pitch = studPitch(of), radius = 0.30f * pitch, high = 0.22f * pitch;
        const int   reach = (int)std::ceil(0.42f * pitch / m.pixel), free = (int)std::ceil(0.45f / m.pixel);
        const auto  solid = [&](int c, int r) { return m.isRock(c, r); };
        const int   from = (int)std::floor((m.left + (float)col * m.pixel) / pitch) - 1, to = (int)std::ceil((m.left + (float)(col + kTile) * m.pixel) / pitch) + 1;
        for (int n = from; n <= to; ++n) {
            const float x = ((float)n + 0.5f) * pitch;
            const int   c = (int)std::floor((x - m.left) / m.pixel);
            if (c < col || c >= col + kTile) continue;
            for (int r = row; r < row + kTile; ++r) {
                if (!solid(c, r) || solid(c, r - 1) || (m.skinAt(c, r) & 7) != skin) continue;
                if ((m.skinAt(c, r + reach) & 7) != skin) continue; // (only the last of it lies over the edge of another skin)
                bool level = true;
                for (int i = -reach; i <= reach && level; ++i) level = solid(c + i, r + 1) && !solid(c + i, r - 2);
                for (int i = 2; i <= free && level; ++i) level = !solid(c, r - i);
                const float y = m.top - (float)r * m.pixel;
                if (!level || plan.at(plan.broken, x, y) > 0.25f) continue;
                const bool  room = !plan.back.empty() && plan.at(plan.back, x, y + 0.3f) > -0.2f;
                const float last = room ? -look.backDistance + radius : -look.depth * 0.85f + radius;
                for (int k = 0; k < 4; ++k) { // (those further back are hidden by these)
                    const float z = (0.5f - (float)k) * pitch;
                    if (z < last) break;
                    const Vec3  foot{x, y - 0.04f, z};
                    const int   sides = k ? 10 : 16;
                    const float open = light({x, y + high, z}), dark = plan.dark.empty() ? 0.0f : plan.at(plan.dark, x, y + 0.35f) * smoothstep(0.72f, -0.2f, z);
                    const auto  corner = [&](const Vec3& p, const Vec3& normal, float middle, float up) {
                        ReliefVertex v = vertexOf(p, normal, 0, 0, (ReliefVertex::Kind)(ReliefVertex::Skin + skin), open, 0, 1);
                        v.normal[3] = snorm(dark);
                        v.color[0] = 128, v.color[1] = unorm(middle), v.color[2] = unorm(up), v.color[3] = 0; // (reliefcraft.glsl)
                        mesh.vertices.push_back(v);
                    };
                    const uint32_t first = (uint32_t)mesh.vertices.size();
                    corner({x, y + high, z}, {0, 1, 0}, 1, 1);
                    for (int i = 0; i < sides; ++i) {
                        const float a = (float)i * 6.2831853f / (float)sides;
                        const Vec3  out{std::cos(a), 0, std::sin(a)};
                        corner(Vec3{x, y + high, z} + out * (radius * 0.97f), {0, 1, 0}, 0, 1);
                        corner(Vec3{x, y + high * 0.94f, z} + out * radius, out, 0, 1), corner(foot + out * radius, out, 0, 0);
                    }
                    for (uint32_t i = 0; i < (uint32_t)sides; ++i) {
                        const uint32_t a = first + 1 + 3 * i, b = first + 1 + 3 * ((i + 1) % (uint32_t)sides);
                        for (const uint32_t q : {first, b, a, a, b, b + 1, a, b + 1, a + 1}) mesh.indices.push_back(q);
                        const float turn = ((float)i + 0.5f) * 6.2831853f / (float)sides;
                        if (std::sin(turn) > -0.25f) // (what looks away from the eye is never seen)
                            for (const uint32_t q : {a + 1, b + 1, b + 2, a + 1, b + 2, a + 2}) mesh.indices.push_back(q);
                    }
                }
            }
        }
    }
}

std::shared_ptr<const ReliefMesh> buildTile(const Mask& m, const GroundRelief::Look& look, int tileCol, int tileRow) {
    auto mesh = std::make_shared<ReliefMesh>();
    const int perCell = std::max(1, (int)std::lround(kCell / m.pixel)), cells = kTile / perCell;
    const int col = tileCol * kTile, row = tileRow * kTile, beside = 7 * perCell; // (walls of caves reach a little into the air)
    bool any = false;
    for (int r = row - beside; r < row + kTile + beside && !any; ++r)
        for (int c = col - beside; c < col + kTile + beside && !any; ++c) any = m.isRock(c, r) || PixelGround::backOf(m.skinAt(c, r)) >= 0;
    if (!any) {
        finish(*mesh);
        return mesh;
    }
    const Plan plan(m, look, col, row, perCell);

    // The lattice: nodes at the corners of the cells, x and y as the pixels (y down), z from the back to the front
    const int   nodes = cells + 1 + 2 * kMargin;
    const float back = -look.depth - 0.5f;
    const int   layers = (int)std::ceil((kMaxFront - back) / kCell) + 1;
    auto worldX = [&](float i) { return m.left + ((float)col + (i - kMargin) * (float)perCell) * m.pixel; };
    auto worldY = [&](float j) { return m.top - ((float)row + (j - kMargin) * (float)perCell) * m.pixel; };
    auto worldZ = [&](float k) { return back + k * kCell; };
    auto index = [&](int i, int j, int k) { return ((size_t)j * (size_t)nodes + (size_t)i) * (size_t)layers + (size_t)k; };
    const Rock rock(plan, look, worldX(0), worldY((float)nodes), worldX((float)nodes), worldY(0));
    std::vector<float> field((size_t)(nodes * nodes) * (size_t)layers, -kFar);
    for (int j = 0; j < nodes; ++j)
        for (int i = 0; i < nodes; ++i) {
            const Vec3 foot{worldX((float)i), worldY((float)j), 0};
            const Rock::Place place = rock.placeOf(foot);
            if (place.edge < -1.8f && place.back < -0.5f) continue;
            for (int k = 0; k < layers; ++k) field[index(i, j, k)] = rock.value({foot.x, foot.y, worldZ((float)k)}, place, nullptr);
        }

    // What a place of the surface is made of
    auto kindOf = [&](const Vec3& p, int part) -> int {
        const int c = (int)std::floor((p.x - m.left) / m.pixel), r = (int)std::floor((m.top - p.y) / m.pixel);
        if (ofBack(part)) { // (beside a hole: the pixel next to it)
            for (int ring = 0; ring <= 8; ++ring)
                for (const auto& [x, y] : {std::pair{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}})
                    if (const int skin = PixelGround::backOf(m.skinAt(c + x * ring, r + y * ring)); skin >= 0) return ReliefVertex::Skin + ReliefVertex::Behind + skin;
            return ReliefVertex::Skin + ReliefVertex::Behind;
        }
        const int skin = Plan::nearestSkin(m, c, r) & 7;
        if (!skin) return ReliefVertex::Rock;
        return ReliefVertex::Skin + skin + (beamed(look.skins[(size_t)skin].pattern) && timberAt(m, p, look.skins[(size_t)skin].pattern == Pattern::Casing).upright ? ReliefVertex::Upright : 0);
    };

    // Where the edges of the lattice pass the surface, and on which part of it. An edge belongs to its lower node
    struct Hit { Vec3 at, n; int part, kind; }; // kind: ReliefVertex::Kind
    std::vector<Hit> hits;
    std::vector<int> hitOfEdge(field.size() * 3, -1);
    const int first = kMargin - 1, last = kMargin + cells; // cells of this tile and the row before it
    for (int j = first; j <= last; ++j)
        for (int i = first; i <= last; ++i)
            for (int k = 0; k < layers; ++k) {
                const bool here = field[index(i, j, k)] > 0;
                for (int axis = 0; axis < 3; ++axis) {
                    const int a = i + (axis == 0), b = j + (axis == 1), c = k + (axis == 2);
                    if (c >= layers || here == (field[index(a, b, c)] > 0)) continue;
                    const Vec3 from{worldX((float)i), worldY((float)j), worldZ((float)k)}, to{worldX((float)a), worldY((float)b), worldZ((float)c)};
                    float lo = 0, hi = 1;
                    for (int step = 0; step < 6; ++step) {
                        const float middle = (lo + hi) / 2;
                        ((rock.value(from + (to - from) * middle) > 0) == here ? lo : hi) = middle;
                    }
                    Hit hit;
                    hit.at = from + (to - from) * ((lo + hi) / 2);
                    rock.value(hit.at, &hit.part);
                    if (hit.part == kFront && axis < 2 && !rock.bends(hit.at)) // (up to down: the rows of the lattice run downwards)
                        hit.part = Rock::stepTowards(axis == 0 ? (here ? Right : Left) : here ? Down : Up);
                    hit.n = rock.normal(hit.at, hit.part);
                    hit.kind = m.skins.empty() ? (int)ReliefVertex::Rock : kindOf(hit.at, hit.part);
                    hitOfEdge[index(i, j, k) * 3 + (size_t)axis] = (int)hits.size();
                    hits.push_back(hit);
                }
            }

    // In every cell the surface passes one corner of the mesh, where the faces that meet there cut each other
    const int side = last - first;
    auto cellIndex = [&](int i, int j, int k) { return (size_t)(((j - first) * side + (i - first)) * layers + k); };
    struct Corner {
        Vec3 at, out;      // out: the middle of the normals
        bool seam = false; // rock and what is built, or two skins, meet here: no carpet lifts one of them off the other
        int  first = -1;   // of its vertices (one per part)
    };
    struct Copy { int part, next; uint32_t vertex; int kind; };
    std::vector<int>    cornerOfCell((size_t)(side * side * layers), -1);
    std::vector<Corner> corners;
    std::vector<Copy>   copies;
    for (int j = first; j < last; ++j)
        for (int i = first; i < last; ++i)
            for (int k = 0; k + 1 < layers; ++k) {
                const Hit* met[12];
                int        count = 0;
                for (int axis = 0; axis < 3; ++axis)
                    for (int q = 0; q < 4; ++q) {
                        const int a = q & 1, b = q >> 1; // of the two other axes
                        const int di = axis == 0 ? 0 : a, dj = axis == 1 ? 0 : axis == 0 ? a : b, dk = axis == 2 ? 0 : b;
                        const int hit = hitOfEdge[index(i + di, j + dj, k + dk) * 3 + (size_t)axis];
                        if (hit >= 0) met[count++] = &hits[(size_t)hit];
                    }
                if (!count) continue;
                Vec3 middle{}, out{};
                for (int q = 0; q < count; ++q) middle = middle + met[q]->at, out = out + met[q]->n;
                middle = middle * (1.0f / (float)count);
                // Least squares over the planes, held to the middle where they leave it open
                constexpr float kHold = 0.06f;
                float axx = kHold, ayy = kHold, azz = kHold, axy = 0, axz = 0, ayz = 0;
                Vec3  b{};
                for (int q = 0; q < count; ++q) {
                    const Vec3& n = met[q]->n;
                    const float d = dot(n, met[q]->at - middle);
                    axx += n.x * n.x, ayy += n.y * n.y, azz += n.z * n.z, axy += n.x * n.y, axz += n.x * n.z, ayz += n.y * n.z;
                    b = b + n * d;
                }
                const Vec3  r0{ayy * azz - ayz * ayz, axz * ayz - axy * azz, axy * ayz - axz * ayy};
                const float det = axx * r0.x + axy * r0.y + axz * r0.z;
                const Vec3  r1{r0.y, axx * azz - axz * axz, axy * axz - axx * ayz}, r2{r0.z, r1.z, axx * ayy - axy * axy};
                Vec3 at = middle + Vec3{dot(r0, b), dot(r1, b), dot(r2, b)} * (1 / det);
                at.x = std::clamp(at.x, worldX((float)i), worldX((float)i + 1));
                at.y = std::clamp(at.y, worldY((float)j + 1), worldY((float)j));
                at.z = std::clamp(at.z, worldZ((float)k), worldZ((float)k + 1));
                cornerOfCell[cellIndex(i, j, k)] = (int)corners.size();
                const bool seam = std::any_of(met + 1, met + count, [&](const Hit* h) { return h->kind != met[0]->kind; });
                corners.push_back({at, dot(out, out) > 1e-6f ? normalize(out) : met[0]->n, seam});
            }

    // How much of the light around reaches a place: near by what the lattice says, further out by the plan
    auto openness = [&](const Vec3& p, const Vec3& n) {
        const Vec3 from = p + n * 0.12f;
        float open = 0, all = 0;
        for (const Vec3& d : directions()) {
            const float c = dot(d, n);
            if (c < 0.05f) continue;
            const float weight = c * (0.55f + 0.45f * std::max(d.y, 0.0f) + 0.5f * std::max(d.z, 0.0f));
            float free = 1;
            for (const float t : {0.3f, 0.6f, 1.0f}) {
                const Vec3 q = from + d * t;
                const int  i = (int)std::lround((q.x - worldX(0)) / kCell), j = (int)std::lround((worldY(0) - q.y) / kCell), k = (int)std::lround((q.z - back) / kCell);
                if (i < 0 || j < 0 || k < 0 || i >= nodes || j >= nodes || k >= layers) continue;
                free = std::min(free, 1 - std::clamp(field[index(i, j, k)] / (0.35f * t) + 0.35f, 0.0f, 1.0f) * (1.05f - 0.25f * t));
            }
            for (const float t : {1.6f, 2.6f, 4.2f}) {
                if (free < 0.05f) break;
                const Vec3 q = from + d * t;
                if (q.z > 1.2f) break;
                const float in = plan.landed.empty() ? plan.at(plan.edge, q.x, q.y) : std::max(plan.at(plan.edge, q.x, q.y), plan.at(plan.landed, q.x, q.y));
                free = std::min(free, 1 - std::clamp(std::min(in, 0.8f - q.z) / (0.3f * t) + 0.3f, 0.0f, 1.0f) * (1.1f - 0.13f * t));
                if (!plan.back.empty())
                    free = std::min(free, 1 - std::clamp(std::min(plan.at(plan.back, q.x, q.y), -look.backDistance - q.z) / (0.3f * t) + 0.3f, 0.0f, 1.0f) * (1.1f - 0.13f * t));
            }
            open += weight * std::max(free, 0.0f), all += weight;
        }
        return all > 0 ? open / all : 1.0f;
    };

    auto vertexAt = [&](int corner, int part, int kind) {
        for (int c = corners[(size_t)corner].first; c >= 0; c = copies[(size_t)c].next)
            if (copies[(size_t)c].part == part && copies[(size_t)c].kind == kind) return copies[(size_t)c].vertex;
        Vec3        p = corners[(size_t)corner].at;
        const Vec3  n = rock.normal(p, part);
        const Rock::Rims rims = rock.rims(p, part, n);
        const Block* block = rock.blockOfPart(part);
        const float torn = plan.at(plan.broken, p.x, p.y);
        // What grows: on open ground that lies flat, from there over the edge, and in places on a ledge
        const float above = plan.at(plan.above, p.x, p.y);
        const float inwards = p.z > 0.2f ? (p.z - 0.2f) * 0.6f : 0.0f; // (the rim is slanted: so much of it lies under open air)
        const float fringe = look.overhang * (0.55f + 3.6f * std::pow(noise3({p.x * 0.55f, 5.1f, p.z * 0.5f}), 2.0f));
        const float hangs = p.z > -0.4f && fringe > 0.05f ? 1 - smoothstep(fringe * 0.6f, fringe, above - inwards) : 0.0f;
        const Vec3  out = corners[(size_t)corner].out;
        const float upwards = out.y;
        const float ledge = smoothstep(0.55f, 0.73f, noise3({p.x * 0.35f, p.y * 0.5f, 60.5f})) * smoothstep(0.30f, 0.55f, upwards) * std::min(look.overhang * 1.5f, 1.0f);
        const float top = smoothstep(0.42f, 0.72f, upwards) * (above < 1.2f || p.z < -0.3f ? 1.0f : ledge);
        // (over the edge towards the eye, but not down a wall seen from the side: there it would only be a line)
        const float open = std::max(smoothstep(-0.55f, 0.0f, upwards) * smoothstep(0.15f, 0.5f, out.z), smoothstep(0.1f, 0.45f, upwards));
        const float grows = std::max({top, hangs * open, ledge}) * (1 - smoothstep(0.15f, 0.6f, torn));
        const float light = openness(p, out);
        // Indoors (in front of the wall behind, or that itself) it is the darker the farther the next window is
        const float indoors = plan.dark.empty() ? 0.0f
                                                : plan.at(plan.dark, p.x + n.x * 0.35f, p.y + n.y * 0.35f) * smoothstep(0.72f, -0.2f, p.z) *
                                                      (p.z < -look.backDistance - 0.5f * kBackThick ? smoothstep(-1.0f, -0.5f, (p.z + look.backDistance) / kBackThick) : 1.0f);
        if (kind != ReliefVertex::Rock) {
            const GroundRelief::Look::Skin& skin = look.skins[(size_t)(kind & 7)];
            const bool rough = skin.pattern == Pattern::Rock;
            // Moss and grass: on top, under the open sky, in patches, and hanging a hand's breadth over the front
            const auto  hall = [&](float up) { return m.isRoofed((int)std::floor((p.x - m.left) / m.pixel), (int)std::floor((m.top - p.y - up) / m.pixel)); };
            const float roof = plan.back.empty() ? (!m.roofed.empty() && (hall(0.4f) || hall(1.6f)) ? 1.0f : 0.0f) : std::max(smoothstep(-0.3f, 0.1f, plan.at(plan.back, p.x, p.y + 0.4f)), smoothstep(-0.3f, 0.1f, plan.at(plan.back, p.x, p.y + 1.6f)));
            const float patch = smoothstep(0.62f - 0.62f * skin.cover, 0.80f - 0.62f * skin.cover, noise3({p.x * 0.42f + 3.7f, p.y * 0.35f, p.z * 0.30f + 20.5f}));
            const float rim = std::max(smoothstep(0.42f, 0.72f, upwards) * (above < 1.0f ? 1.0f : 0.0f),
                                       (1 - smoothstep(0.10f, 0.45f, above)) * smoothstep(-0.5f, 0.1f, upwards) * smoothstep(0.15f, 0.5f, out.z));
            const float moss = ofBack(part) ? 0.0f : rim * patch * std::min(skin.cover * 3, 1.0f) * (1 - roof) * (1 - smoothstep(0.15f, 0.6f, torn));
            const float cut = ofBack(part) ? (part >= kBackCut ? 1.0f : 0.0f) : onEdge(part) ? torn : 0.55f * torn * (part >= kStep && part < kBackFace ? 1.0f : 0.0f);
            const bool   whole = beamed(skin.pattern), metal = skin.pattern >= Pattern::Panels; // (and all that is crafted: told the same)
            const Timber beam = whole ? timberAt(m, p, skin.pattern == Pattern::Casing, metal ? kind & 7 : -1) : Timber{};
            if (!corners[(size_t)corner].seam) p = p + out * (0.10f * smoothstep(0.35f, 0.8f, moss) * smoothstep(0.1f, 0.5f, p.z));
            float under = above; // (a plate: beside an upright edge half of the nodes asked lie in the air, where nothing is over them)
            if (metal && !whole && above < 0.5f)
                if (const Vec3 in = plan.slope(p.x, p.y, kCell); std::abs(in.x) > 2.5f * std::abs(in.y)) under = plan.at(plan.above, p.x + std::copysign(0.45f, in.x), p.y);
            ReliefVertex v = vertexOf(p, normalize(n + (out - n) * (0.6f * smoothstep(0.35f, 0.8f, moss))), 0, 0, (ReliefVertex::Kind)kind, light,
                                      rough ? (block ? block->angle : 0.18f) : ofBack(part) ? 1.0f : (float)(Plan::nearestSkin(m, (int)std::floor((p.x - m.left) / m.pixel), (int)std::floor((m.top - p.y) / m.pixel)) >> 3),
                                      block ? block->random : 0.5f);
            v.normal[3] = snorm(indoors);
            v.color[0] = unorm(cut > 0.01f && moss < 0.02f ? 0.5f - 0.5f * cut : 0.5f + 0.5f * moss);
            v.color[1] = unorm(whole ? beam.below / kTimberReach : rims.edge / kEdgeReach);
            v.color[2] = unorm(whole ? beam.above / kTimberReach : metal ? (ofBack(part) ? (-look.backDistance - p.z) / kBackThick : under / 0.5f) : rims.gap / kGapReach); // (plates: how deep under what one walks on, or into the wall behind)
            v.color[3] = unorm(metal ? (ofBack(part) ? plan.ragged.empty() ? 0.0f : plan.at(plan.ragged, p.x, p.y) : torn) : block ? 0.5f + 0.5f * dot(p - block->middle, block->across) / block->half : 0.45f);
            const uint32_t made = (uint32_t)mesh->vertices.size();
            mesh->vertices.push_back(v);
            copies.push_back({part, corners[(size_t)corner].first, made, kind});
            corners[(size_t)corner].first = (int)copies.size() - 1;
            return made;
        }
        // The carpet lies on the rock, thick in front, not in the plane itself: there the balls stand
        const float thick = std::min(0.12f + 0.32f * look.overhang, 0.45f) * smoothstep(0.35f, 0.8f, grows) * smoothstep(0.1f, 0.5f, p.z);
        if (!corners[(size_t)corner].seam) p = p + out * thick;
        // (soft and round, where the rock below has flat faces)
        ReliefVertex v = vertexOf(p, normalize(n + (out - n) * (0.85f * smoothstep(0.35f, 0.8f, grows))), 0, 0, ReliefVertex::Rock, light, block ? block->angle : 0.18f, block ? block->random : 0.5f);
        v.color[0] = unorm(torn > 0.01f && grows < 0.02f ? 0.5f - 0.5f * torn : 0.5f + 0.5f * grows);
        v.color[1] = unorm(rims.edge / kEdgeReach);
        v.color[2] = unorm(rims.gap / kGapReach);
        v.color[3] = unorm(block ? 0.5f + 0.5f * dot(p - block->middle, block->across) / block->half : 0.45f);
        if (indoors > 0) v.normal[3] = snorm(indoors);
        const uint32_t made = (uint32_t)mesh->vertices.size();
        mesh->vertices.push_back(v);
        copies.push_back({part, corners[(size_t)corner].first, made, kind});
        corners[(size_t)corner].first = (int)copies.size() - 1;
        return made;
    };

    // A square around every edge of the lattice that passes the surface; the nearest to the eye first, so what lies behind
    // them costs nothing
    struct Square { uint32_t v[4]; float z, hangs; };
    std::vector<Square> squares;
    squares.reserve(hits.size());
    for (int j = kMargin; j < last; ++j)
        for (int i = kMargin; i < last; ++i)
            for (int k = 1; k + 1 < layers; ++k)
                for (int axis = 0; axis < 3; ++axis) {
                    const int number = hitOfEdge[index(i, j, k) * 3 + (size_t)axis];
                    if (number < 0) continue;
                    const Hit& hit = hits[(size_t)number];
                    if (hit.n.z < -0.72f) continue; // (what looks away from the eye is never seen)
                    auto cell = [&](int a, int b, int c) { return cornerOfCell[cellIndex(a, b, c)]; };
                    int around[4];
                    if (axis == 0) around[0] = cell(i, j - 1, k - 1), around[1] = cell(i, j, k - 1), around[2] = cell(i, j, k), around[3] = cell(i, j - 1, k);
                    else if (axis == 1) around[0] = cell(i - 1, j, k - 1), around[1] = cell(i - 1, j, k), around[2] = cell(i, j, k), around[3] = cell(i, j, k - 1);
                    else around[0] = cell(i - 1, j - 1, k), around[1] = cell(i, j - 1, k), around[2] = cell(i, j, k), around[3] = cell(i - 1, j, k);
                    if (around[0] < 0 || around[1] < 0 || around[2] < 0 || around[3] < 0) continue;
                    if (field[index(i, j, k)] > 0) std::swap(around[1], around[3]);
                    Square s;
                    for (int q = 0; q < 4; ++q) s.v[q] = vertexAt(around[q], hit.part, hit.kind);
                    s.z = hit.at.z;
                    squares.push_back(s);
                }
    std::stable_sort(squares.begin(), squares.end(), [](const Square& a, const Square& b) { return a.z > b.z; });
    mesh->indices.reserve(squares.size() * 6);
    // The front of a house, which one looks through: only the sun knows it. It is the wall behind once more, with the same windows,
    // so the light falls into the rooms in their shape
    if (!plan.back.empty()) {
        const float z = kWallFront + 0.03f;
        for (int j = kMargin; j < kMargin + cells; ++j)
            for (int i = kMargin; i < kMargin + cells; ++i) {
                Vec3  corner[4]; // around the cell, and how far in each of them is
                float in[4];
                float most = 0;
                for (int q = 0; q < 4; ++q) {
                    corner[q] = {worldX((float)(i + (q == 1 || q == 2))), worldY((float)(j + (q >= 2))), z};
                    in[q] = plan.at(plan.back, corner[q].x, corner[q].y);
                    most = std::max(most, -plan.at(plan.edge, corner[q].x, corner[q].y));
                }
                if (most < -0.3f) continue; // (in the middle of a wall there is no room)
                Vec3 shape[8];
                int  count = 0;
                for (int q = 0; q < 4; ++q) {
                    const int next = (q + 1) & 3;
                    if (in[q] > 0) shape[count++] = corner[q];
                    if ((in[q] > 0) != (in[next] > 0)) shape[count++] = corner[q] + (corner[next] - corner[q]) * (in[q] / (in[q] - in[next]));
                }
                if (count < 3) continue;
                const uint32_t at = (uint32_t)mesh->vertices.size();
                for (int q = 0; q < count; ++q) mesh->vertices.push_back(vertexOf(shape[q], {0, 0, 1}, 0, 0, ReliefVertex::Model, 1, 0, 0));
                for (uint32_t q = 2; q < (uint32_t)count; ++q)
                    for (const uint32_t k : {0u, q - 1, q}) mesh->indices.push_back(at + k);
            }
        mesh->unseen = (uint32_t)mesh->indices.size();
    }
    for (const Square& s : squares) {
        // (along the shorter diagonal: an edge of the rock that crosses the square stays straight)
        const Vec3 across = mesh->vertices[s.v[2]].position - mesh->vertices[s.v[0]].position, other = mesh->vertices[s.v[3]].position - mesh->vertices[s.v[1]].position;
        if (dot(across, across) <= dot(other, other))
            for (int q : {0, 1, 2, 0, 2, 3}) mesh->indices.push_back(s.v[q]);
        else
            for (int q : {1, 2, 3, 1, 3, 0}) mesh->indices.push_back(s.v[q]);
    }

    addStuds(*mesh, m, plan, look, col, row, [&](const Vec3& p) { return openness(p, {0, 1, 0}); });

    // Blades, strands and leaves, strewn over the triangles they grow on
    const size_t rockIndices = mesh->indices.size();
    mesh->casters = (uint32_t)rockIndices;
    for (size_t t = mesh->unseen; t + 2 < rockIndices; t += 3) {
        const ReliefVertex a = mesh->vertices[mesh->indices[t]], b = mesh->vertices[mesh->indices[t + 1]], c = mesh->vertices[mesh->indices[t + 2]];
        const float covered = std::max((float)(a.color[0] + b.color[0] + c.color[0]) / 382.5f - 1, 0.0f);
        if (covered < 0.3f) continue;
        const bool  wall = a.extra[0] >= ReliefVertex::Skin;
        const float blades = wall ? look.skins[a.extra[0] & 7].blades : look.blades, leaves = wall ? look.skins[a.extra[0] & 7].leaves : look.leaves;
        const Vec3 out = normalize(Vec3{(float)(a.normal[0] + b.normal[0] + c.normal[0]), (float)(a.normal[1] + b.normal[1] + c.normal[1]),
                                        (float)(a.normal[2] + b.normal[2] + c.normal[2])});
        const Vec3  middle = (a.position + b.position + c.position) * (1.0f / 3);
        const float area = 0.5f * length(cross(b.position - a.position, c.position - a.position));
        const float light = (float)(a.extra[1] + b.extra[1] + c.extra[1]) / 765.0f;
        const uint32_t seed = hashOf((int)std::lround(middle.x * 192), (int)std::lround(middle.y * 192), (int)std::lround(middle.z * 192));
        auto strew = [&](float perArea, uint32_t salt, auto&& add) {
            const float count = area * perArea * covered;
            if (count <= 0) return;
            const int   whole = (int)(count + unit(mix(seed ^ salt)));
            for (int n = 0; n < whole; ++n) {
                const uint32_t s = mix(seed ^ (salt + (uint32_t)n * 977u));
                float u = unit(s), v = unit(mix(s + 3));
                if (u + v > 1) u = 1 - u, v = 1 - v;
                add(a.position + (b.position - a.position) * u + (c.position - a.position) * v, mix(s + 11));
            }
        };
        if (out.y > 0.40f) { // fewer and simpler ones behind, where only their tips show
            const float behind = smoothstep(-0.4f, -3.5f, middle.z);
            strew(blades * smoothstep(0.40f, 0.70f, out.y) * (1 - 0.80f * behind), 0x51u, [&](const Vec3& p, uint32_t s) {
                addBlade(*mesh, p, normalize(Vec3{out.x * 0.35f, 1, out.z * 0.35f}), look, s, light, p.z < -0.9f);
            });
        }
        if (middle.z > -0.3f && out.z > 0.38f && leaves > 0) { // (on a wall seen from the side they are only lines)
            // (in places a thick curtain, elsewhere only a rim)
            const float lip = lerp(0.85f, 1.85f, smoothstep(0.46f, 0.66f, noise3({middle.x * 0.24f, middle.y * 0.30f, 63.0f})));
            strew(leaves * covered * lerp(0.9f, 1.35f, lip - 0.85f), 0xA7u, [&](const Vec3& p, uint32_t s) {
                const float size = look.overhang * lip * (0.60f + 2.2f * unit(mix(s + 29)) * unit(mix(s + 31)));
                addStrand(*mesh, p, out, look, s, light, std::max(size, 0.12f));
            });
            const float patch = smoothstep(0.45f, 0.65f, noise3({middle.x * 0.55f, middle.y * 0.3f, 21.0f}));
            strew(leaves * patch * 0.8f, 0xB3u, [&](const Vec3& p, uint32_t s) { addLeaf(*mesh, p, out, look, s, light); });
        }
    }
    finish(*mesh);
    return mesh;
}

} // namespace relief
