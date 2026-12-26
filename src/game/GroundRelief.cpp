// The body of a ground of pixels in depth (see GroundRelief.h)
#include "game/GroundRelief.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <optional>
#include <thread>

#include "core/Log.h"

namespace {

constexpr int   kTile = 2 * PixelGround::kChunk; // pixels per side of a tile
constexpr float kCell = 0.25f;                   // m, side of a cell of the lattice the surface is found in
constexpr float kFar = 3.0f;                     // m, distances to the edge are known up to here
constexpr int   kMargin = 4;                     // cells of the neighbours around a tile (for normals and shade)
constexpr float kMaxFront = 2.0f;                // m, the lattice ends here in front of the plane
constexpr float kFoot = 0.75f;                   // m: the foot of a printed picture is rock, so it stands on something

// --- Random numbers and plates: relief.frag computes the same ones ---

uint32_t mix(uint32_t h) {
    h = h * 747796405u + 2891336453u;
    h = ((h >> ((h >> 28) + 4u)) ^ h) * 277803737u;
    return (h >> 22) ^ h;
}
uint32_t hashOf(int x, int y, int z) {
    return mix((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u);
}
float unit(uint32_t h) { return (float)(h & 0xFFFFu) / 65535.0f; }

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

// The rock is made of slabs that lie at different depths and lean different ways: where two meet there is a ledge, no
// groove. Their outlines wander (noise), so no two look alike
struct Plate {
    uint32_t id = 0;   // random number of the slab the point lies in
    float    rise = 0; // how far its face stands out there, 0..1
};
Vec3 wandered(const Vec3& p, float width) {
    const Vec3 n = noises(p * (1.1f / width));
    return p + Vec3{n.x - 0.5f, (n.y - 0.5f) * 0.7f, n.z - 0.5f} * (width * 0.9f);
}
Plate plateAt(const Vec3& p, float width) {
    const Vec3 q{p.x / (width * 1.25f), p.y / (width * 0.75f), p.z / (width * 1.1f)};
    const int cx = (int)std::floor(q.x), cy = (int)std::floor(q.y), cz = (int)std::floor(q.z);
    float best = 1e9f;
    Vec3  near;
    Plate plate;
    for (int k = -1; k <= 1; ++k)
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                const uint32_t h = hashOf(cx + i, cy + j, cz + k);
                const Vec3 r{(float)(cx + i) + 0.1f + 0.8f * (float)(h & 1023u) / 1023.0f - q.x,
                             (float)(cy + j) + 0.1f + 0.8f * (float)(h >> 10 & 1023u) / 1023.0f - q.y,
                             (float)(cz + k) + 0.1f + 0.8f * (float)(h >> 20 & 1023u) / 1023.0f - q.z};
                const float d = dot(r, r);
                if (d < best) best = d, near = r, plate.id = h;
            }
    const uint32_t lean = mix(plate.id);
    plate.rise = std::clamp(unit(plate.id) * 0.62f + 0.19f + (unit(lean) - 0.5f) * 0.9f * near.x + (0.25f + 0.55f * unit(mix(lean))) * near.y, 0.0f, 1.0f);
    return plate;
}

// --- A window of the ground as the builders read it, made on their thread from a copy of the ground ---

struct Mask {
    int   c0 = 0, r0 = 0, width = 0, height = 0; // pixels
    float pixel = 0.0625f, left = 0, top = 0;    // m, of the whole ground
    std::vector<uint8_t> rock;                   // per pixel: 1 = rock (not what the model of a picture stands for)
    std::vector<uint8_t> solid;                  // per pixel: 1 = solid at all

    Mask(const PixelGround& g, const GroundRelief::Covers& covers, int col, int row, int w, int h)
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
    }
    bool isRock(int c, int r) const { return at(rock, c, r); }
    bool isSolid(int c, int r) const { return at(solid, c, r); }

private:
    bool at(const std::vector<uint8_t>& of, int c, int r) const {
        c -= c0, r -= r0;
        return c >= 0 && r >= 0 && c < width && r < height && of[(size_t)r * (size_t)width + (size_t)c];
    }
};

// How far around a tile its builder looks (pixels)
int reachOf(float pixel) {
    return (int)std::ceil((kFar + 0.5f) / pixel) + kMargin * std::max(1, (int)std::lround(kCell / pixel));
}

// Takes from the pixels of a picture those where rock was before it: in a column everything under solid ground that is not
// drawn by a picture, down to the next air. Rock stays rock once found, so a crater on top of it changes nothing.
// True if there were any
bool findRock(const PixelGround& g, const GroundRelief::Covers& covers, GroundRelief::Cover& p) {
    const int wide = std::abs((int)p.stamp.width);
    auto drawn = [&](int c, int r) { // by any picture with a model
        for (const GroundRelief::Cover& o : covers) {
            const int x = c - o.stamp.x, y = r - o.stamp.y;
            if (x >= 0 && y >= 0 && x < std::abs((int)o.stamp.width) && y < o.stamp.height &&
                g.brush().mask[(size_t)g.brush().sample(o.stamp, x, y)]) return true;
        }
        return false;
    };
    bool found = false;
    for (int c = 0; c < wide; ++c) {
        bool under = g.solid(p.stamp.x + c, p.stamp.y - 1) && !drawn(p.stamp.x + c, p.stamp.y - 1);
        for (int r = 0; r < p.stamp.height; ++r) {
            uint8_t& own = p.own[(size_t)r * (size_t)wide + (size_t)c];
            if (!g.solid(p.stamp.x + c, p.stamp.y + r)) under = false;
            else if (own) {
                if (under) own = 0, found = true;
            } else if (!under) under = !drawn(p.stamp.x + c, p.stamp.y + r);
        }
    }
    return found;
}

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

// Distance of the pixels of a window to the edge of the rock (m, positive inside), up to kFar
struct Distances {
    int c0 = 0, r0 = 0, w = 0, h = 0;
    std::vector<float> value;

    Distances(const Mask& m, int col, int row, int width, int height) : c0(col), r0(row), w(width), h(height) {
        const float far = 1e6f;
        std::vector<float> in((size_t)(w * h)), out(in.size()), line((size_t)std::max(w, h)), done(line.size()), z(line.size() + 1);
        std::vector<int>   v(line.size());
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c) {
                const bool rock = m.isRock(c0 + c, r0 + r);
                in[(size_t)(r * w + c)] = rock ? far : 0;
                out[(size_t)(r * w + c)] = rock ? 0 : far;
            }
        for (std::vector<float>* f : {&in, &out}) {
            for (int c = 0; c < w; ++c) {
                for (int r = 0; r < h; ++r) line[(size_t)r] = (*f)[(size_t)(r * w + c)];
                lineDistance(line.data(), done.data(), h, v.data(), z.data());
                for (int r = 0; r < h; ++r) (*f)[(size_t)(r * w + c)] = std::min(done[(size_t)r], far);
            }
            for (int r = 0; r < h; ++r) {
                lineDistance(f->data() + r * w, done.data(), w, v.data(), z.data());
                std::copy(done.begin(), done.begin() + w, f->begin() + r * w);
            }
        }
        value.resize(in.size());
        for (size_t i = 0; i < value.size(); ++i) {
            const float d = in[i] > 0 ? std::sqrt(in[i]) - 0.5f : 0.5f - std::sqrt(out[i]);
            value[i] = std::clamp(d * m.pixel, -kFar, kFar);
        }
    }
    // Around a corner between pixels, over about 0.3 m: the steps of the pixels go, the outline stays
    float around(float col, float row, int reach) const {
        const int c = (int)std::floor(col) - c0, r = (int)std::floor(row) - r0;
        float sum = 0, weight = 0;
        for (int j = -reach; j < reach; ++j)
            for (int i = -reach; i < reach; ++i) {
                const int x = std::clamp(c + i, 0, w - 1), y = std::clamp(r + j, 0, h - 1);
                const float k = (float)((reach - std::abs(2 * i + 1) / 2) * (reach - std::abs(2 * j + 1) / 2));
                sum += value[(size_t)(y * w + x)] * k;
                weight += k;
            }
        return sum / weight;
    }
};

int8_t  snorm(float v) { return (int8_t)std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f); }
uint8_t unorm(float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); }

ReliefVertex vertexOf(const Vec3& p, const Vec3& n, float sway, uint32_t rgb, ReliefVertex::Kind kind, float light, float along,
                      float random) {
    return {p, {snorm(n.x), snorm(n.y), snorm(n.z), snorm(sway)},
            {(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255}, {kind, unorm(light), unorm(along), unorm(random)}};
}

// A color a little lighter or darker, warmer or cooler
uint32_t varied(uint32_t rgb, float light, float warm) {
    auto channel = [&](int shift, float k) { return (uint32_t)std::clamp((float)(rgb >> shift & 255u) * light * k, 0.0f, 255.0f) << shift; };
    return channel(16, 1 + warm) | channel(8, 1.0f) | channel(0, 1 - warm);
}

void finish(ReliefMesh& mesh) {
    mesh.number = nextReliefNumber();
    mesh.lo = {1e9f, 1e9f, 1e9f}, mesh.hi = {-1e9f, -1e9f, -1e9f};
    for (const ReliefVertex& v : mesh.vertices) {
        mesh.lo = {std::min(mesh.lo.x, v.position.x), std::min(mesh.lo.y, v.position.y), std::min(mesh.lo.z, v.position.z)};
        mesh.hi = {std::max(mesh.hi.x, v.position.x), std::max(mesh.hi.y, v.position.y), std::max(mesh.hi.z, v.position.z)};
    }
}

// --- What grows: blades on open ground, leaves over its edge ---

void addBlade(ReliefMesh& mesh, const Vec3& foot, const Vec3& up, const GroundRelief::Look& look, uint32_t seed, float light) {
    const float a = unit(seed), b = unit(mix(seed)), c = unit(mix(seed + 7)), d = unit(mix(seed + 13));
    const float turn = a * 6.2831853f, high = look.bladeHeight * (0.45f + 0.85f * b * b + 0.25f * c), wide = 0.034f + 0.030f * d;
    const Vec3  side{std::cos(turn) * wide, 0, std::sin(turn) * wide * 0.6f};
    const Vec3  lean{(c - 0.5f) * high * 0.9f, 0, (d - 0.35f) * high * 0.6f};
    const Vec3  n = normalize(up + Vec3{(a - 0.5f) * 0.5f, 0.25f, 0.45f});
    const uint32_t rgb = varied(look.bladeColor, 0.78f + 0.42f * c, (d - 0.5f) * 0.22f);
    const uint32_t at = (uint32_t)mesh.vertices.size();
    const Vec3 middle = foot + up * (high * 0.55f) + lean * 0.35f, tip = foot + up * high + lean;
    mesh.vertices.push_back(vertexOf(foot - side, n, 0, rgb, ReliefVertex::Plant, light, 0, a));
    mesh.vertices.push_back(vertexOf(foot + side, n, 0, rgb, ReliefVertex::Plant, light, 0, a));
    mesh.vertices.push_back(vertexOf(middle - side * 0.75f, n, 0.35f, rgb, ReliefVertex::Plant, light, 0.55f, a));
    mesh.vertices.push_back(vertexOf(middle + side * 0.75f, n, 0.35f, rgb, ReliefVertex::Plant, light, 0.55f, a));
    mesh.vertices.push_back(vertexOf(tip, n, 1, rgb, ReliefVertex::Plant, light, 1, a));
    for (uint32_t i : {0u, 1u, 2u, 1u, 3u, 2u, 2u, 3u, 4u}) mesh.indices.push_back(at + i);
}

void addLeaf(ReliefMesh& mesh, const Vec3& at, const Vec3& out, const GroundRelief::Look& look, uint32_t seed, float light) {
    const float a = unit(seed), b = unit(mix(seed)), c = unit(mix(seed + 7)), d = unit(mix(seed + 13));
    const float size = 0.17f + 0.17f * b;
    // It hangs down along the rock and stands off it with its tip
    const Vec3 n = normalize(out + Vec3{(a - 0.5f) * 0.9f, 0.45f + 0.5f * c, 0.35f});
    Vec3 down = normalize(Vec3{(d - 0.5f) * 1.5f, -1.0f, 0.25f});
    down = normalize(down - n * dot(down, n));
    const Vec3 side = cross(n, down), base = at + out * (0.03f + 0.09f * c);
    const uint32_t rgb = varied(look.leafColor, 0.72f + 0.55f * c, (a - 0.5f) * 0.25f);
    const uint32_t first = (uint32_t)mesh.vertices.size();
    const Vec3 middle = base + down * (size * 0.45f) + n * (size * 0.10f);
    mesh.vertices.push_back(vertexOf(base, n, 0.05f, rgb, ReliefVertex::Plant, light, 0.35f, a));
    mesh.vertices.push_back(vertexOf(middle - side * (size * 0.42f), normalize(n - side * 0.35f), 0.15f, rgb, ReliefVertex::Plant, light, 0.65f, a));
    mesh.vertices.push_back(vertexOf(middle + side * (size * 0.42f), normalize(n + side * 0.35f), 0.15f, rgb, ReliefVertex::Plant, light, 0.65f, a));
    mesh.vertices.push_back(vertexOf(base + down * size, n, 0.3f, rgb, ReliefVertex::Plant, light, 1, a));
    for (uint32_t i : {0u, 1u, 2u, 1u, 3u, 2u}) mesh.indices.push_back(first + i);
}

// --- A tile of the rock ---

std::shared_ptr<const ReliefMesh> buildTile(const Mask& m, const GroundRelief::Look& look, int tileCol, int tileRow) {
    auto mesh = std::make_shared<ReliefMesh>();
    const int perCell = std::max(1, (int)std::lround(kCell / m.pixel)), cells = kTile / perCell;
    const int col = tileCol * kTile, row = tileRow * kTile;
    const int pad = reachOf(m.pixel);
    bool any = false;
    for (int r = row - perCell; r < row + kTile + perCell && !any; ++r)
        for (int c = col - perCell; c < col + kTile + perCell && !any; ++c) any = m.isRock(c, r);
    if (!any) {
        finish(*mesh);
        return mesh;
    }
    const Distances edge(m, col - pad, row - pad, kTile + 2 * pad, kTile + 2 * pad);

    // The lattice: nodes at the corners of the cells, x and y as the pixels (y down), z from the back to the front
    const int   nodes = cells + 1 + 2 * kMargin;
    const float back = -look.depth - 0.75f;
    const int   layers = (int)std::ceil((kMaxFront - back) / kCell) + 1;
    auto worldX = [&](float i) { return m.left + ((float)col + (i - kMargin) * (float)perCell) * m.pixel; };
    auto worldY = [&](float j) { return m.top - ((float)row + (j - kMargin) * (float)perCell) * m.pixel; };
    auto worldZ = [&](float k) { return back + k * kCell; };
    auto index = [&](int i, int j, int k) { return ((size_t)j * (size_t)nodes + (size_t)i) * (size_t)layers + (size_t)k; };
    std::vector<float> flat((size_t)(nodes * nodes)), under(flat.size()), field(flat.size() * (size_t)layers);
    for (int j = 0; j < nodes; ++j)
        for (int i = 0; i < nodes; ++i) {
            const int c = col + (i - kMargin) * perCell, r = row + (j - kMargin) * perCell;
            const float d = edge.around((float)c, (float)r, std::max(2, perCell / 2));
            flat[(size_t)(j * nodes + i)] = d;
            // How much rock lies above it (m): the edge of what grows on top hangs over the front
            int run = 0;
            while (run < (int)(2.0f / m.pixel) && m.isRock(c, r - run)) ++run;
            under[(size_t)(j * nodes + i)] = (float)run * m.pixel;
            const float x = worldX((float)i), y = worldY((float)j);
            const float round = 1 - std::pow(1 - std::clamp(d / 1.7f, 0.0f, 1.0f), 2.0f);
            const float deep = std::clamp(d / 2.0f, 0.0f, 1.0f);
            const float front = look.bulge * round + (noise3({x * 0.33f, y * 0.42f, 3.7f}) - 0.5f) * 1.3f * look.bulge * deep;
            const float rear = -look.depth * (0.62f + 0.38f * noise3({x * 0.21f, y * 0.30f, 11.3f}));
            for (int k = 0; k < layers; ++k) {
                const float z = worldZ((float)k);
                float f = -kFar;
                if (d > -0.6f) {
                    // Behind the plane the outline draws back a little, each layer another way
                    const float behind = smoothstep(0.3f, 2.5f, -z);
                    const float drawn = d - behind * 0.7f * noise3({x * 0.45f, y * 0.55f, z * 0.6f});
                    f = std::min({drawn, (front - z) * 0.8f, (z - rear) * 0.8f});
                    if (f > -0.6f && f < 1.9f && look.roughness > 0) {
                        const Vec3  place{x, y, z};
                        const Plate plate = plateAt(wandered(place, look.plates), look.plates);
                        const Plate small = plateAt(wandered(place + Vec3{57.1f, 13.7f, 5.9f}, look.plates * 0.42f), look.plates * 0.42f);
                        const float inner = std::max(smoothstep(0.15f, 0.8f, std::abs(z)), smoothstep(0.35f, 1.0f, d));
                        f -= look.roughness * inner * (1.15f * (1 - plate.rise) + 0.34f * (1 - small.rise));
                    }
                }
                field[index(i, j, k)] = f;
            }
        }
    auto at = [&](int i, int j, int k) {
        return field[index(std::clamp(i, 0, nodes - 1), std::clamp(j, 0, nodes - 1), std::clamp(k, 0, layers - 1))];
    };

    // Surface nets: a vertex in every cell the surface passes, a square around every edge it crosses
    const int first = kMargin - 1, last = kMargin + cells; // cells of this tile and the row before it
    const int side = last - first;
    std::vector<uint32_t> vertexOfCell((size_t)(side * side * layers), UINT32_MAX);
    auto cellIndex = [&](int i, int j, int k) { return (size_t)(((j - first) * side + (i - first)) * layers + k); };
    for (int j = first; j < last; ++j)
        for (int i = first; i < last; ++i)
            for (int k = 0; k + 1 < layers; ++k) {
                float corner[8];
                int   inside = 0;
                for (int q = 0; q < 8; ++q) {
                    corner[q] = field[index(i + (q & 1), j + (q >> 1 & 1), k + (q >> 2))];
                    inside += corner[q] > 0;
                }
                if (inside == 0 || inside == 8) continue;
                Vec3 sum{};
                int  crossings = 0;
                for (int q = 0; q < 8; ++q)
                    for (int axis = 0; axis < 3; ++axis) {
                        const int o = q | 1 << axis;
                        if (o == q || (corner[q] > 0) == (corner[o] > 0)) continue;
                        const float t = corner[q] / (corner[q] - corner[o]);
                        sum = sum + Vec3{(float)(q & 1) + (axis == 0 ? t : 0), (float)(q >> 1 & 1) + (axis == 1 ? t : 0),
                                         (float)(q >> 2) + (axis == 2 ? t : 0)};
                        ++crossings;
                    }
                const Vec3 in = sum * (1.0f / (float)crossings); // within the cell, 0..1
                // The normal from the field over a wider stretch: rounded, not faceted
                auto slope = [&](int di, int dj, int dk) {
                    float s = 0;
                    for (int q = 0; q < 8; ++q) {
                        const int a = i + (q & 1), b = j + (q >> 1 & 1), c = k + (q >> 2);
                        const float share = ((q & 1) ? in.x : 1 - in.x) * ((q >> 1 & 1) ? in.y : 1 - in.y) * ((q >> 2) ? in.z : 1 - in.z);
                        s += share * (at(a + di, b + dj, c + dk) - at(a - di, b - dj, c - dk));
                    }
                    return s;
                };
                Vec3 n{-slope(1, 0, 0), slope(0, 1, 0), -slope(0, 0, 1)}; // (y of the lattice points down)
                n = dot(n, n) > 1e-8f ? normalize(n) : Vec3{0, 0, 1};
                const Vec3 p{worldX((float)i + in.x), worldY((float)j + in.y), worldZ((float)k + in.z)};
                // Shade: how much rock stands around the point on its open side
                float open = 0;
                for (const float reach : {2.0f, 4.0f})
                    open += std::clamp(-at((int)std::lround((float)i + in.x + n.x * reach), (int)std::lround((float)j + in.y - n.y * reach),
                                           (int)std::lround((float)k + in.z + n.z * reach)) / (reach * kCell) * 0.9f + 0.1f, 0.0f, 1.0f);
                // What grows: on open ground that lies flat, and from there over the edge
                const size_t column = (size_t)((j + (in.y > 0.5f)) * nodes + i + (in.x > 0.5f));
                // (with the columns beside it: down a wall nothing hangs, though rock begins right there)
                const float above = (under[column - 1] + 2 * under[column] + under[column + 1]) / 4;
                const float fringe = look.overhang * (0.3f + 4.2f * std::pow(noise3({p.x * 0.8f, 5.1f, p.z * 0.6f}), 2.5f));
                const float hangs = p.z > -0.4f && fringe > 0.05f ? 1 - smoothstep(fringe * 0.55f, fringe, above - 0.35f * std::max(p.z, 0.0f)) : 0.0f;
                const float grows = std::max(smoothstep(0.42f, 0.72f, n.y), hangs * smoothstep(-0.45f, 0.1f, n.y));
                ReliefVertex v = vertexOf(p, n, 0, 0, ReliefVertex::Rock, open * 0.5f, 0, 0);
                v.color[0] = unorm(grows);
                v.color[1] = unorm(smoothstep(0.0f, 1.0f, -n.y));
                v.color[2] = unorm(hangs);
                vertexOfCell[cellIndex(i, j, k)] = (uint32_t)mesh->vertices.size();
                mesh->vertices.push_back(v);
            }
    auto quad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d, bool turned) {
        if (a == UINT32_MAX || b == UINT32_MAX || c == UINT32_MAX || d == UINT32_MAX) return;
        // (what looks straight away from the eye is never seen)
        if (mesh->vertices[a].normal[2] < -110 && mesh->vertices[c].normal[2] < -110) return;
        if (turned) std::swap(b, d);
        for (uint32_t i : {a, b, c, a, c, d}) mesh->indices.push_back(i);
    };
    for (int j = kMargin; j < last; ++j)
        for (int i = kMargin; i < last; ++i)
            for (int k = 1; k + 1 < layers; ++k) {
                const bool here = field[index(i, j, k)] > 0;
                auto cell = [&](int a, int b, int c) { return vertexOfCell[cellIndex(a, b, c)]; };
                if (here != (field[index(i + 1, j, k)] > 0))
                    quad(cell(i, j - 1, k - 1), cell(i, j, k - 1), cell(i, j, k), cell(i, j - 1, k), here);
                if (here != (field[index(i, j + 1, k)] > 0))
                    quad(cell(i - 1, j, k - 1), cell(i - 1, j, k), cell(i, j, k), cell(i, j, k - 1), here);
                if (here != (field[index(i, j, k + 1)] > 0))
                    quad(cell(i - 1, j - 1, k), cell(i, j - 1, k), cell(i, j, k), cell(i - 1, j, k), here);
            }

    // Blades and leaves, strewn over the triangles they grow on
    const size_t rockIndices = mesh->indices.size();
    mesh->casters = (uint32_t)rockIndices;
    for (size_t t = 0; t + 2 < rockIndices; t += 3) {
        const ReliefVertex a = mesh->vertices[mesh->indices[t]], b = mesh->vertices[mesh->indices[t + 1]], c = mesh->vertices[mesh->indices[t + 2]];
        const float covered = (float)(a.color[0] + b.color[0] + c.color[0]) / 765.0f;
        if (covered < 0.3f) continue;
        const float hanging = (float)(a.color[2] + b.color[2] + c.color[2]) / 765.0f;
        const float area = 0.5f * length(cross(b.position - a.position, c.position - a.position));
        const float flatness = (float)(a.normal[1] + b.normal[1] + c.normal[1]) / 381.0f;
        const Vec3  out = normalize(Vec3{(float)(a.normal[0] + b.normal[0] + c.normal[0]), (float)(a.normal[1] + b.normal[1] + c.normal[1]),
                                         (float)(a.normal[2] + b.normal[2] + c.normal[2])});
        const float light = (float)(a.extra[1] + b.extra[1] + c.extra[1]) / 765.0f;
        const uint32_t seed = hashOf((int)std::lround((a.position.x + b.position.x + c.position.x) * 64), (int)std::lround((a.position.y + b.position.y + c.position.y) * 64),
                                     (int)std::lround((a.position.z + b.position.z + c.position.z) * 64));
        auto strew = [&](float perArea, uint32_t salt, auto&& add) {
            const float count = area * perArea * covered;
            const int   whole = (int)(count + unit(mix(seed ^ salt)));
            for (int n = 0; n < whole; ++n) {
                const uint32_t s = mix(seed ^ (salt + (uint32_t)n * 977u));
                float u = unit(s), v = unit(mix(s + 3));
                if (u + v > 1) u = 1 - u, v = 1 - v;
                add(a.position + (b.position - a.position) * u + (c.position - a.position) * v, mix(s + 11));
            }
        };
        if (flatness > 0.45f)
            strew(look.blades * smoothstep(0.45f, 0.75f, flatness), 0x51u, [&](const Vec3& p, uint32_t s) {
                addBlade(*mesh, p, normalize(Vec3{out.x * 0.35f, 1, out.z * 0.35f}), look, s, light);
            });
        if (hanging > 0.2f) {
            const float patch = smoothstep(0.25f, 0.55f, noise3({a.position.x * 0.55f, a.position.y * 0.3f, 21.0f}));
            strew(look.leaves * hanging * patch * 2, 0xA7u, [&](const Vec3& p, uint32_t s) { addLeaf(*mesh, p, out, look, s, light); });
        }
    }
    finish(*mesh);
    return mesh;
}

// --- The model in the place of a printed picture: without the triangles whose ground was blown away ---

std::shared_ptr<const ReliefMesh> buildPrint(const Mask& m, const GroundStamp& p, const ModelData& model, const GroundRelief::Look& look) {
    auto mesh = std::make_shared<ReliefMesh>();
    const float high = (float)p.height * m.pixel, scale = look.modelHeight > 0 ? high / look.modelHeight : 1.0f;
    const float wide = (float)std::abs((int)p.width) * m.pixel, flip = p.width < 0 ? -1.0f : 1.0f;
    const Vec3  foot{m.left + (float)p.x * m.pixel + wide / 2, m.top - (float)(p.y + p.height) * m.pixel, 0};
    const int   near = std::max(1, (int)std::lround(0.28f / m.pixel));
    auto stands = [&](const Vec3& at) { // whether solid ground is left within 0.28 m
        const int c = (int)std::floor((at.x - m.left) / m.pixel), r = (int)std::floor((m.top - at.y) / m.pixel);
        for (int j = -near; j <= near; j += 2)
            for (int i = -near; i <= near; i += 2)
                if (i * i + j * j <= near * near && m.isSolid(c + i, r + j)) return true;
        return m.isSolid(c, r);
    };
    std::vector<uint32_t> moved(model.vertices.size(), UINT32_MAX);
    for (const ModelPart& part : model.parts) {
        const ReliefVertex::Kind kind = reliefKindOf(part.material);
        const bool leaf = kind == ReliefVertex::Foliage;
        for (uint32_t t = part.firstIndex; t + 2 < part.firstIndex + part.indexCount; t += 3) {
            Vec3 middle{};
            for (int q = 0; q < 3; ++q) middle = middle + model.vertices[model.indices[t + (uint32_t)q]].position * (1.0f / 3);
            if (!stands(foot + Vec3{middle.x * flip, middle.y, middle.z} * scale)) continue;
            for (int q = 0; q < 3; ++q) {
                // (mirrored: the corners the other way round, so its front stays the front)
                const uint32_t from = model.indices[t + (uint32_t)(flip < 0 ? 2 - q : q)];
                if (moved[from] == UINT32_MAX) {
                    const ModelVertex& v = model.vertices[from];
                    auto srgb = [](float c) { return unorm(c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f); };
                    const float red = v.color.x - 2 * std::floor(v.color.x * 0.5f);
                    const Vec3  at = foot + Vec3{v.position.x * flip, v.position.y, v.position.z} * scale;
                    moved[from] = (uint32_t)mesh->vertices.size();
                    mesh->vertices.push_back(vertexOf(at, {v.normal.x * flip, v.normal.y, v.normal.z}, leaf ? 0.5f : 0.0f,
                        (uint32_t)srgb(red) << 16 | (uint32_t)srgb(v.color.y) << 8 | srgb(v.color.z), kind == ReliefVertex::Image ? ReliefVertex::Gloss : kind,
                        1, 1, unit(hashOf((int)(at.x * 2), (int)(at.y * 2), (int)(at.z * 2)))));
                }
                mesh->indices.push_back(moved[from]);
            }
        }
    }
    mesh->casters = (uint32_t)mesh->indices.size();
    finish(*mesh);
    return mesh;
}

} // namespace

void GroundRelief::clear() {
    for (std::vector<Tile>* list : {&tiles_, &prints_}) {
        for (Tile& t : *list)
            if (t.job.valid()) t.job.wait();
        list->clear();
    }
    meshes_.clear();
    stamps_.clear();
    covers_ = std::make_shared<const Covers>();
    snapshot_.reset();
    models_.clear();
    changes_ = 0, width_ = height_ = 0;
    pending_ = false;
}

const std::vector<std::shared_ptr<const ReliefMesh>>& GroundRelief::update(const PixelGround& ground, const Look& look,
                                                                          const ModelSource& models, bool wait) {
    if (ground.empty()) {
        clear();
        return meshes_;
    }
    const bool fresh = !(look == look_) || width_ != ground.width() || height_ != ground.height();
    if (fresh) {
        clear();
        look_ = look, width_ = ground.width(), height_ = ground.height();
        tiles_.resize((size_t)((width_ + kTile - 1) / kTile) * (size_t)((height_ + kTile - 1) / kTile));
    }
    const int across = (width_ + kTile - 1) / kTile, down = (height_ + kTile - 1) / kTile;
    const auto began = std::chrono::steady_clock::now();
    int started = 0;
    auto modelOf = [&](const GroundStamp& p) -> std::shared_ptr<const ModelData> { // null: there is none
        if (look.models.empty()) return nullptr;
        std::string file = look.models;
        if (const size_t mark = file.find('#'); mark != std::string::npos) file.replace(mark, 1, std::to_string(p.frame));
        const auto known = models_.find(file);
        if (known != models_.end()) return known->second;
        ModelData model = models(file);
        return models_[file] = model.indices.empty() ? nullptr : std::make_shared<const ModelData>(std::move(model));
    };

    if (fresh || changes_ != ground.changes()) {
        changes_ = ground.changes();
        pending_ = true;
        snapshot_.reset();
        // What the chunks hold, not their revisions: those begin anew with every ground
        std::vector<uint64_t> held((size_t)ground.chunkCount(), 1469598103934665603ull);
        for (size_t i = 0; i < held.size(); ++i)
            for (const uint64_t row : ground.chunkBits((int)i)) held[i] = (held[i] ^ row ^ row >> 29) * 1099511628211ull;
        // (only what a tile or picture sees of the chunks around it counts)
        auto stateOf = [&](int c0, int r0, int c1, int r1) {
            uint64_t h = 1469598103934665603ull;
            auto add = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 31; };
            for (int r = std::max(r0, 0) / PixelGround::kChunk; r <= std::min(r1, height_ - 1) / PixelGround::kChunk; ++r)
                for (int c = std::max(c0, 0) / PixelGround::kChunk; c <= std::min(c1, width_ - 1) / PixelGround::kChunk; ++c)
                    add(held[(size_t)(r * ground.chunkCols() + c)]);
            for (const Cover& p : *covers_)
                if (p.stamp.x <= c1 && p.stamp.x + std::abs((int)p.stamp.width) >= c0 && p.stamp.y <= r1 && p.stamp.y + p.stamp.height >= r0) {
                    add((uint64_t)p.stamp.x << 48 | (uint64_t)p.stamp.y << 32 | (uint64_t)(uint16_t)p.stamp.width << 16 | p.stamp.frame);
                    add(p.version);
                }
            return h | 1;
        };
        if (!look.models.empty() && !ground.brush().mask.empty()) {
            if (stamps_ != ground.prints()) {
                for (Tile& t : prints_)
                    if (t.job.valid()) t.job.wait();
                prints_.clear();
                stamps_ = ground.prints();
                prints_.resize(stamps_.size());
                auto covers = std::make_shared<Covers>();
                const int foot = (int)std::lround(kFoot * (float)ground.pixelsPerMeter());
                for (const GroundStamp& p : stamps_) {
                    if (!modelOf(p)) continue; // (without a model it is rock like the rest)
                    const int wide = std::abs((int)p.width);
                    Cover cover{.stamp = p, .own = std::vector<uint8_t>((size_t)wide * p.height)};
                    for (int r = 0; r < p.height - foot; ++r)
                        for (int c = 0; c < wide; ++c)
                            cover.own[(size_t)r * (size_t)wide + (size_t)c] = ground.brush().mask[(size_t)ground.brush().sample(p, c, r)] != 0;
                    covers->push_back(std::move(cover));
                }
                covers_ = std::move(covers);
            }
            std::shared_ptr<Covers> next;
            for (size_t i = 0; i < covers_->size(); ++i) {
                const GroundStamp& p = (*covers_)[i].stamp;
                const uint64_t     state = stateOf(p.x, p.y, p.x + std::abs((int)p.width), p.y + p.height);
                if ((*covers_)[i].seen == state) continue;
                if (!next) next = std::make_shared<Covers>(*covers_); // (the builders may still read the old one)
                (*next)[i].version += findRock(ground, *next, (*next)[i]);
                (*next)[i].seen = state;
            }
            if (next) covers_ = std::move(next);
            for (size_t i = 0; i < stamps_.size(); ++i) {
                const GroundStamp& p = stamps_[i];
                prints_[i].wanted = stateOf(p.x, p.y, p.x + std::abs((int)p.width), p.y + p.height);
            }
        }
        const int reach = reachOf(ground.pixelSize());
        for (int r = 0; r < down; ++r)
            for (int c = 0; c < across; ++c)
                tiles_[(size_t)(r * across + c)].wanted = stateOf(c * kTile - reach, r * kTile - reach, (c + 1) * kTile + reach, (r + 1) * kTile + reach);
    }
    if (!pending_) return meshes_;

    // Take what is done, start what is missing. The first build waits: there is nothing to show before it
    const size_t limit = std::max(2u, std::thread::hardware_concurrency()) - 1;
    const bool   all = wait || fresh || meshes_.empty();
    bool changed = false;
    do {
        size_t running = 0;
        pending_ = false;
        auto pass = [&](std::vector<Tile>& list, auto&& build) {
            for (size_t i = 0; i < list.size(); ++i) {
                Tile& t = list[i];
                if (t.job.valid() && (all && running >= limit ? (t.job.wait(), true) : t.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
                    t.mesh = t.job.get();
                    t.shown = t.building;
                    changed = true;
                }
                if (!t.job.valid() && t.shown != t.wanted && running < limit) {
                    if (!snapshot_) snapshot_ = std::make_shared<const PixelGround>(ground); // (it may be dug meanwhile)
                    t.building = t.wanted;
                    t.job = std::async(std::launch::async, build(i));
                    ++started;
                }
                running += t.job.valid();
                pending_ |= t.job.valid() || t.shown != t.wanted;
            }
        };
        pass(tiles_, [&](size_t i) {
            return [ground = snapshot_, covers = covers_, look, c = (int)i % across, r = (int)i / across] {
                const int reach = reachOf(ground->pixelSize());
                return buildTile(Mask(*ground, *covers, c * kTile - reach, r * kTile - reach, kTile + 2 * reach, kTile + 2 * reach), look, c, r);
            };
        });
        pass(prints_, [&](size_t i) {
            return [ground = snapshot_, covers = covers_, look, model = modelOf(stamps_[i]), p = stamps_[i]] {
                if (!model) return std::make_shared<const ReliefMesh>();
                const int reach = (int)std::ceil(kFar / ground->pixelSize()); // (a model may stand out over its picture)
                return buildPrint(Mask(*ground, *covers, p.x - reach, p.y - reach, std::abs((int)p.width) + 2 * reach, p.height + 2 * reach),
                                  p, *model, look);
            };
        });
        if (all && pending_)
            for (std::vector<Tile>* list : {&tiles_, &prints_})
                for (Tile& t : *list)
                    if (t.job.valid()) {
                        t.job.wait();
                        break;
                    }
    } while (all && pending_);
    if (!pending_) snapshot_.reset();
    if (changed) {
        meshes_.clear();
        for (const std::vector<Tile>* list : {&tiles_, &prints_})
            for (const Tile& t : *list)
                if (t.mesh && !t.mesh->indices.empty()) meshes_.push_back(t.mesh);
    }
    if (fresh) {
        size_t triangles = 0;
        for (const auto& mesh : meshes_) triangles += mesh->indices.size() / 3;
        logInfo("Ground in depth: {} pieces, {} triangles, built in {:.0f} ms", meshes_.size(), triangles,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    }
    return meshes_;
}
