#include "world/Heightmap.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <thread>

#include "core/Log.h"
#include "core/System.h"

#include "math/Math.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {

// Gradient noise (Perlin style) about -1..1 with derivatives. Value noise would be cheaper but gives rectangular,
// grid-aligned shapes on ridges; here every grid point has a slope in a random direction.
struct NoiseD {
    float v, dx, dz;
};

NoiseD gradientNoiseD(float x, float z, uint32_t seed) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int32_t ix = (int32_t)fx, iz = (int32_t)fz;
    const float tx = x - fx, tz = z - fz;
    // Quintic curve: smooth up to the second derivative (otherwise the grid shows in the slopes)
    const float u = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
    const float w = tz * tz * tz * (tz * (tz * 6.0f - 15.0f) + 10.0f);
    const float du = 30.0f * tx * tx * (tx - 1.0f) * (tx - 1.0f);
    const float dw = 30.0f * tz * tz * (tz - 1.0f) * (tz - 1.0f);
    auto grad = [&](int32_t gx, int32_t gz, float& cx, float& cz) {
        const float a = hashToUnit(gx, gz, seed) * 2.0f * kPi;
        cx = std::cos(a);
        cz = std::sin(a);
    };
    float ax, az, bx, bz, cx, cz, dx, dz;
    grad(ix, iz, ax, az);
    grad(ix + 1, iz, bx, bz);
    grad(ix, iz + 1, cx, cz);
    grad(ix + 1, iz + 1, dx, dz);
    const float va = ax * tx + az * tz, vb = bx * (tx - 1.0f) + bz * tz;
    const float vc = cx * tx + cz * (tz - 1.0f), vd = dx * (tx - 1.0f) + dz * (tz - 1.0f);
    const float k = va - vb - vc + vd;
    const float v = va + u * (vb - va) + w * (vc - va) + u * w * k;
    const float ddx = ax + u * (bx - ax) + w * (cx - ax) + u * w * (ax - bx - cx + dx) + du * (vb - va + w * k);
    const float ddz = az + u * (bz - az) + w * (cz - az) + u * w * (az - bz - cz + dz) + dw * (vc - va + u * k);
    return {v * 1.4f, ddx * 1.4f, ddz * 1.4f};
}

// Eroded noise (-1..1): every finer octave gets weaker the steeper the coarser ones already are. Steep slopes stay
// smooth (as if worn away), flat spots get details – this gives gullies and wide valleys.
float erodedNoise(float x, float z, uint32_t seed, int octaves) {
    float sum = 0.0f, amp = 0.5f, dx = 0.0f, dz = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        const NoiseD n = gradientNoiseD(x, z, seed + (uint32_t)i * 31u);
        dx += n.dx;
        dz += n.dz;
        sum += amp * n.v / (1.0f + 1.5f * (dx * dx + dz * dz));
        amp *= 0.47f;
        // next octave: twice as fine and rotated (otherwise all octaves align to the same grid)
        const float nx = 1.6f * x - 1.2f * z, nz = 1.2f * x + 1.6f * z;
        x = nx;
        z = nz;
    }
    return sum;
}

// Ridge noise (0..1): 1 - |noise| has sharp crests where the noise crosses 0 – connected chains.
// Every finer octave only has a strong effect where the coarser one is already high (ridges get jags, valleys stay
// calm).
float ridgedNoise(float x, float z, uint32_t seed, int octaves) {
    float sum = 0.0f, amp = 0.55f, weight = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        float r = 1.0f - std::abs(gradientNoiseD(x, z, seed + (uint32_t)i * 17u).v);
        r *= r;
        sum += amp * r * weight;
        norm += amp;
        weight = std::clamp(r * 1.6f, 0.0f, 1.0f);
        amp *= 0.5f;
        const float nx = 1.6f * x + 1.2f * z, nz = -1.2f * x + 1.6f * z;
        x = nx;
        z = nz;
    }
    return sum / norm;
}

// Gullies running downhill: the mountains stand all around the valley, so their slopes fall roughly towards the center.
// In polar coordinates (arc around the center, distance from it) a noise is narrow across the arc and stretched long
// along the radius – its zeros are long, narrow gullies from top to bottom. The angle jumps at ±180°: a second reading
// offset by 180° takes over there (crossfaded smoothly), so there is no seam.
// Returns 0..1 (1 = middle of a gully). spacing = distance of the gullies (m), length = length (m).
float radialChannels(float x, float z, float spacing, float length, uint32_t seed) {
    const float r = std::hypot(x, z);
    const float a = std::atan2(z, x); // -pi..pi
    const float a2 = a < 0.0f ? a + 2.0f * kPi : a; // 0..2pi: jump at 0 instead of at ±pi
    auto at = [&](float angle, uint32_t s) {
        // Meandering: the arc is shifted slightly with the distance
        const float arc = angle * r + 0.35f * spacing * gradientNoiseD(r / (length * 0.5f), angle * 3.0f, s + 7).v;
        const float n = gradientNoiseD(arc / spacing, r / length, s).v;
        return 1.0f - smoothstep(0.0f, 0.3f, std::abs(n));
    };
    const float w = smoothstep(0.5f * kPi, 0.8f * kPi, std::abs(a)); // near ±180° the second reading
    return (1.0f - w) * at(a, seed) + w * at(a2, seed + 101);
}

// Rock steps: height in steps of step m, each with a flat ledge (band on which grass and snow lie) and a steep wall
// above it. Mixed into the smooth height via strength (0..1)
float terraced(float h, float step, float strength) {
    const float k = h / step, f = k - std::floor(k);
    const float stepped = (std::floor(k) + smoothstep(0.45f, 1.0f, f)) * step;
    return h + (stepped - h) * strength;
}

float cubic(float p0, float p1, float p2, float p3, float t) { // Catmull-Rom
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

} // namespace

Heightmap::Heightmap(uint32_t seed, const WorldSettings& settings)
    : seed_(seed),
      mountainScale_(kMountainScale[settings.mountains % WorldSettings::kLevels] * ((float)settings.form.mountainHeight / 100.0f)),
      foot_(std::min((float)settings.form.mountainHeight / 100.0f, 1.0f)),
      mountainsFrom_((float)settings.form.mountainsFrom), values_((size_t)kCells * kCells) {
    const int valleyMountains = settings.innerMountains;
    // Mountains in the valley: massifs (large mountains) and knolls, outside the core (start, camps) and before the
    // valley rim.
    // Level 1 only knolls, 2 plus single mountains, 3 many and higher ones
    if (valleyMountains > 0) {
        Random rng(((uint64_t)seed << 8) ^ 0xA55Eu);
        struct Kind {
            int   count;
            float minRadius, maxRadius, minHeight, maxHeight;
        };
        const Kind hills{valleyMountains == 1 ? 10 : 7, 90.0f, 220.0f, 25.0f, 70.0f};
        const Kind peaks{valleyMountains == 2 ? 3 : valleyMountains == 3 ? 7 : 0, 200.0f, 420.0f, 160.0f,
                         valleyMountains == 3 ? 650.0f : 450.0f};
        for (const Kind& kind : {peaks, hills})
            for (int i = 0; i < kind.count; ++i)
                for (int attempt = 0; attempt < 40; ++attempt) {
                    Massif m;
                    m.radius = rng.range(kind.minRadius, kind.maxRadius);
                    m.height = rng.range(kind.minHeight, kind.maxHeight);
                    const float minDist = kCoreRadius + 80.0f + m.radius, maxDist = mountainsFrom_ + 150.0f;
                    if (minDist >= maxDist) break;
                    const float angle = rng.range(0.0f, 2.0f * kPi), dist = rng.range(minDist, maxDist);
                    m.x = std::cos(angle) * dist;
                    m.z = std::sin(angle) * dist;
                    bool free = true;
                    for (const Massif& o : massifs_)
                        free &= std::hypot(m.x - o.x, m.z - o.z) > (m.radius + o.radius) * 0.6f;
                    if (!free) continue;
                    massifs_.push_back(m);
                    // Secondary peaks: a massif is not a cone but several peaks on a shared foot
                    const int satellites = m.height > 100.0f ? 3 : 1;
                    for (int k = 0; k < satellites; ++k) {
                        const float a = rng.range(0.0f, 2.0f * kPi), d = m.radius * rng.range(0.25f, 0.55f);
                        massifs_.push_back({m.x + std::cos(a) * d, m.z + std::sin(a) * d, m.radius * rng.range(0.4f, 0.65f),
                                            m.height * rng.range(0.45f, 0.8f)});
                    }
                    break;
                }
    }
    // The grid of this world from the last time it was computed (the formula takes about a second on all cores)
    const auto start = std::chrono::steady_clock::now();
    auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
    const std::filesystem::path cache = cacheFile(valleyMountains);
    if (loadCache(cache)) {
        logInfo("Heights of the terrain from the cache in {:.0f} ms", ms());
        return;
    }
    // Spread over all cores row by row (the result does not depend on who computes which row)
    const int threads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([this, t, threads] {
            for (int iz = t; iz < kCells; iz += threads)
                for (int ix = 0; ix < kCells; ++ix)
                    values_[(size_t)iz * kCells + ix] =
                        formula(-kHalfExtent + (float)ix * kSpacing, -kHalfExtent + (float)iz * kSpacing);
        });
    for (std::thread& t : pool) t.join();
    const double computed = ms();
    saveCache(cache);
    logInfo("Heights of the terrain computed in {:.0f} ms (kept for the next start)", computed);
}

// --- The grid on disk: userDataDir()/best3dgame/cache/heightmap-SEED-SCALE-BEGIN-MOUNTAINS.bin, the newest kCacheFiles ---
namespace {
constexpr char   kCacheMagic[8] = {'B', '3', 'D', 'H', 'G', 'T', '0', '1'};
constexpr int    kCacheProbes = 256; // points computed anew to check a file
constexpr size_t kCacheFiles = 4;    // worlds kept (16 MB each)
} // namespace

std::filesystem::path Heightmap::cacheFile(int valleyMountains) const {
    return userDataDir() / "best3dgame" / "cache" /
           std::format("heightmap-{}-{:08x}-{}-{}.bin", seed_, std::bit_cast<uint32_t>(mountainScale_), (int)mountainsFrom_,
                       valleyMountains);
}

// A file is only taken if points spread over the grid, computed anew, are exactly what it holds: a formula that
// changed (another version of the program) or a damaged file is noticed, and server and client keep the same heights
bool Heightmap::loadCache(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    char magic[sizeof(kCacheMagic)] = {};
    if (!in.read(magic, sizeof(magic)) || std::memcmp(magic, kCacheMagic, sizeof(magic)) != 0) return false;
    std::vector<float> values(values_.size());
    const std::streamsize bytes = (std::streamsize)(values.size() * sizeof(float));
    if (!in.read((char*)values.data(), bytes) || in.gcount() != bytes || in.peek() != std::ifstream::traits_type::eof())
        return false;
    for (int k = 0; k < kCacheProbes; ++k) {
        const size_t i = ((size_t)k * 2654435761u + 12345u) % values.size();
        const int ix = (int)(i % kCells), iz = (int)(i / kCells);
        const float now = formula(-kHalfExtent + (float)ix * kSpacing, -kHalfExtent + (float)iz * kSpacing);
        if (std::bit_cast<uint32_t>(now) != std::bit_cast<uint32_t>(values[i])) return false;
    }
    values_ = std::move(values);
    return true;
}

void Heightmap::saveCache(const std::filesystem::path& file) const {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    // (written beside it and renamed: another program - a server next to the game - never reads half a file)
    std::filesystem::path part = file;
    part += std::format(".{}.part", std::hash<std::thread::id>{}(std::this_thread::get_id()));
    {
        std::ofstream out(part, std::ios::binary);
        out.write(kCacheMagic, sizeof(kCacheMagic));
        out.write((const char*)values_.data(), (std::streamsize)(values_.size() * sizeof(float)));
        if (!out) {
            out.close();
            std::filesystem::remove(part, ec);
            return;
        }
    }
    std::filesystem::rename(part, file, ec);
    if (ec) std::filesystem::remove(part, ec);
    // Only the worlds used last stay
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
    for (const auto& entry : std::filesystem::directory_iterator(file.parent_path(), ec))
        if (entry.path().filename().string().starts_with("heightmap-") && entry.path().extension() == ".bin")
            files.push_back({entry.last_write_time(ec), entry.path()});
    std::ranges::sort(files, [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = kCacheFiles; i < files.size(); ++i) std::filesystem::remove(files[i].second, ec);
}

float Heightmap::valleyMassifs(float x, float z) const {
    // One bell with a wide foot per peak (main and secondary peaks share the foot, the highest counts); the position is
    // warped (not a circle). On top, ridges and gullies structure the slopes as with the surrounding mountains: ridge
    // noise raises ribs, eroded noise digs hollows – the higher, the stronger.
    float body = 0;
    for (const Massif& m : massifs_) {
        const float dx = x - m.x, dz = z - m.z;
        if (std::abs(dx) > m.radius * 1.4f || std::abs(dz) > m.radius * 1.4f) continue;
        const float wx = dx + m.radius * 0.5f * (fbm(x / 350.0f, z / 350.0f, 2, seed_ + 520) - 0.5f);
        const float wz = dz + m.radius * 0.5f * (fbm(x / 350.0f, z / 350.0f, 2, seed_ + 521) - 0.5f);
        const float t = 1.0f - std::min(std::sqrt(wx * wx + wz * wz) / m.radius, 1.0f);
        if (t <= 0.0f) continue;
        const float bell = t * t * (3.0f - 2.0f * t);
        body = std::max(body, m.height * std::pow(bell, 1.3f));
    }
    if (body <= 0.0f) return 0.0f;
    const float ridges = ridgedNoise(x / 260.0f, z / 260.0f, seed_ + 522, 4);           // 0..1
    const float eroded = erodedNoise(x / 180.0f, z / 180.0f, seed_ + 523, 4) * 0.5f + 0.5f; // about 0..1
    const float rugged = smoothstep(20.0f, 300.0f, body);
    return body * (0.55f + 0.45f * ridges * (0.5f + 0.5f * rugged)) + (eroded - 0.5f) * 60.0f * rugged;
}

float Heightmap::formula(float x, float z) const {
    const float r = std::hypot(x, z);
    if (r < kCoreRadius) return 0.0f;
    const float valley = massifs_.empty() ? 0.0f : valleyMassifs(x, z);

    // Foothills in the valley: a few tens of meters, only beyond the core
    const float foothills = (fbm(x / 380.0f, z / 380.0f, 4, seed_ + 501) - 0.5f) * 80.0f * std::min(mountainScale_, 1.0f)
                            * smoothstep(kCoreRadius, 700.0f, r);

    // Valley rim: where the mountains begin, varies around it (sometimes a bay, sometimes a protruding ridge)
    if (foot_ <= 0.0f) return foothills + valley; // (none around)
    const float edge = mountainsFrom_ + 500.0f * (valueNoise(x / 900.0f, z / 900.0f, seed_ + 502) - 0.5f);
    const float mountains = smoothstep(std::max(edge - 150.0f, kCoreRadius), edge + 1100.0f, r);
    if (mountains <= 0.0f) return foothills + valley;

    // Mountain land: chains from ridge noise, eroded noise on top for gullies and valleys; on a large scale sometimes
    // higher, sometimes lower chains. The position is warped (domain warping, up to ~±700 m): chains and ridges bend
    // and swing out instead of running evenly
    const float wx = x + 1400.0f * (fbm(x / 3000.0f, z / 3000.0f, 3, seed_ + 510) - 0.5f);
    const float wz = z + 1400.0f * (fbm(x / 3000.0f, z / 3000.0f, 3, seed_ + 511) - 0.5f);
    const float ridges = ridgedNoise(wx / 4500.0f, wz / 4500.0f, seed_ + 503, 5);                 // 0..1
    const float eroded = erodedNoise(wx / 2600.0f, wz / 2600.0f, seed_ + 505, 5) * 0.5f + 0.5f;   // about 0..1
    const float ranges = 0.6f + 0.8f * fbm(x / 8000.0f, z / 8000.0f, 2, seed_ + 504);
    const float shape = std::clamp(0.75f * ridges + 0.4f * eroded - 0.2f, 0.0f, 1.2f);
    // Higher exponent: wider, calmer feet and sharper, steeper peaks
    // World setting "Berge" scales the peaks (the finer shapes follow via rugged)
    const float peaks = std::pow(shape, 2.5f) * 2900.0f * ranges * mountainScale_;
    // The foot rises with the distance: the valleys lie higher at the back, the chains look staggered
    const float base = (80.0f + 220.0f * smoothstep(1000.0f, 6000.0f, r)) * foot_;

    // Finer shapes on the mountains, the higher the stronger (calm at the foot and in the valley):
    // - Rock ribs and ridges: ridge noise (~500 m to ~60 m), sharp crests
    // - Ravines: inverted ridge noise (~320 m to ~40 m) cuts V-shaped gullies
    // - Bumps: eroded noise down to ~30 m (smoother at steep spots)
    // - Gullies: long, narrow furrows downhill (radialChannels), two sizes, deeper in the rock
    const float rugged = smoothstep(40.0f, 600.0f, peaks);
    const float crags = (ridgedNoise(wx / 500.0f, wz / 500.0f, seed_ + 506, 4) - 0.4f) * 220.0f;
    const float gullies = -(radialChannels(x, z, 260.0f, 900.0f, seed_ + 508) * 55.0f
                            + radialChannels(x, z, 90.0f, 350.0f, seed_ + 509) * 22.0f);
    const float bumps = erodedNoise(x / 260.0f, z / 260.0f, seed_ + 507, 4) * 40.0f;
    const float detail = rugged * (crags + gullies + bumps) + smoothstep(0.0f, 150.0f, peaks) * (bumps * 0.5f + gullies * 0.3f);
    float h = base + peaks + detail;
    // Rock steps (layered rock): only in places (large-scale noise) and only in the rock, not on the meadows at the
    // foot. Step height per area 45-90 m, the bands are slightly tilted (the layers lie at an angle)
    const float layered = smoothstep(0.45f, 0.7f, fbm(x / 2200.0f, z / 2200.0f, 2, seed_ + 512)) * rugged;
    if (layered > 0.0f) {
        const float step = 45.0f + 45.0f * valueNoise(x / 3000.0f, z / 3000.0f, seed_ + 513);
        const float dip = 0.04f * (x * 0.6f + z * 0.8f) * (valueNoise(x / 4000.0f, z / 4000.0f, seed_ + 514) - 0.5f);
        h = terraced(h + dip, step, 0.75f * layered) - dip;
    }
    return foothills + mountains * h + valley;
}

float Heightmap::at(int ix, int iz) const {
    ix = std::clamp(ix, 0, kCells - 1);
    iz = std::clamp(iz, 0, kCells - 1);
    return values_[(size_t)iz * kCells + ix];
}

float Heightmap::heightAt(float x, float z) const {
    // Exactly 0 in the core (not even raised by the interpolation from outside)
    if (x * x + z * z < (kCoreRadius - 2.0f * kSpacing) * (kCoreRadius - 2.0f * kSpacing)) return 0.0f;
    const float gx = (x + kHalfExtent) / kSpacing, gz = (z + kHalfExtent) / kSpacing;
    const float fx = std::floor(gx), fz = std::floor(gz);
    const int ix = (int)fx, iz = (int)fz;
    const float tx = gx - fx, tz = gz - fz;
    float rows[4];
    for (int j = 0; j < 4; ++j)
        rows[j] = cubic(at(ix - 1, iz - 1 + j), at(ix, iz - 1 + j), at(ix + 1, iz - 1 + j), at(ix + 2, iz - 1 + j), tx);
    return cubic(rows[0], rows[1], rows[2], rows[3], tz);
}
