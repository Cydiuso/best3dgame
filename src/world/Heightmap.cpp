#include "world/Heightmap.h"

#include <algorithm>
#include <cmath>
#include <thread>

#include "math/Math.h"
#include "math/Noise.h"

namespace {

// Gradientenrauschen (Perlin-Art) etwa -1..1 mit Ableitungen. Wertrauschen wäre billiger, gibt aber bei Graten
// rechteckige, am Gitter ausgerichtete Formen; hier hat jeder Gitterpunkt eine Steigung in zufälliger Richtung.
struct NoiseD {
    float v, dx, dz;
};

NoiseD gradientNoiseD(float x, float z, uint32_t seed) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int32_t ix = (int32_t)fx, iz = (int32_t)fz;
    const float tx = x - fx, tz = z - fz;
    // Quintische Kurve: glatt bis zur zweiten Ableitung (sonst sieht man das Gitter in den Hängen)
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

// Erodiertes Rauschen (-1..1): jede feinere Lage wird um so schwächer, je steiler die gröberen schon sind. Steile
// Hänge bleiben glatt (wie abgetragen), flache Stellen bekommen Details – das ergibt Rinnen und weite Täler.
float erodedNoise(float x, float z, uint32_t seed, int octaves) {
    float sum = 0.0f, amp = 0.5f, dx = 0.0f, dz = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        const NoiseD n = gradientNoiseD(x, z, seed + (uint32_t)i * 31u);
        dx += n.dx;
        dz += n.dz;
        sum += amp * n.v / (1.0f + 1.5f * (dx * dx + dz * dz));
        amp *= 0.47f;
        // nächste Lage: doppelt so fein und gedreht (sonst richten sich alle Lagen am selben Gitter aus)
        const float nx = 1.6f * x - 1.2f * z, nz = 1.2f * x + 1.6f * z;
        x = nx;
        z = nz;
    }
    return sum;
}

// Grat-Rauschen (0..1): 1 - |Rauschen| hat scharfe Kämme dort, wo das Rauschen 0 kreuzt – zusammenhängende Ketten.
// Jede feinere Lage wirkt nur dort stark, wo die gröbere schon hoch ist (Grate bekommen Zacken, Täler bleiben ruhig).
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

float cubic(float p0, float p1, float p2, float p3, float t) { // Catmull-Rom
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

} // namespace

Heightmap::Heightmap(uint32_t seed) : seed_(seed), values_((size_t)kCells * kCells) {
    // Zeilenweise auf alle Kerne verteilt (das Ergebnis hängt nicht davon ab, wer welche Zeile rechnet)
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
}

float Heightmap::formula(float x, float z) const {
    const float r = std::hypot(x, z);
    if (r < kCoreRadius) return 0.0f;

    // Vorhügel im Tal: ein paar zehn Meter, erst ab dem Kern
    const float foothills = (fbm(x / 380.0f, z / 380.0f, 4, seed_ + 501) - 0.5f) * 80.0f * smoothstep(kCoreRadius, 700.0f, r);

    // Talrand: wo die Berge beginnen, schwankt um 900 m (mal Bucht, mal vorspringender Rücken)
    const float edge = 900.0f + 500.0f * (valueNoise(x / 900.0f, z / 900.0f, seed_ + 502) - 0.5f);
    const float mountains = smoothstep(edge - 150.0f, edge + 1100.0f, r);
    if (mountains <= 0.0f) return foothills;

    // Bergland: Ketten aus Grat-Rauschen, darüber erodiertes Rauschen für Rinnen und Täler; großräumig mal höhere,
    // mal niedrigere Ketten
    const float ridges = ridgedNoise(x / 4500.0f, z / 4500.0f, seed_ + 503, 5);                 // 0..1
    const float eroded = erodedNoise(x / 2600.0f, z / 2600.0f, seed_ + 505, 5) * 0.5f + 0.5f;   // etwa 0..1
    const float ranges = 0.6f + 0.8f * fbm(x / 8000.0f, z / 8000.0f, 2, seed_ + 504);
    const float shape = std::clamp(0.75f * ridges + 0.4f * eroded - 0.2f, 0.0f, 1.2f);
    const float peaks = std::pow(shape, 2.2f) * 2600.0f * ranges;
    // Der Fuß steigt mit der Entfernung an: hinten liegen die Täler höher, die Ketten wirken gestaffelt
    const float base = 80.0f + 220.0f * smoothstep(1000.0f, 6000.0f, r);

    // Feinere Formen auf den Bergen, je höher desto kräftiger (am Fuß und im Tal ruhig):
    // - Felsrippen und Grate: Grat-Rauschen (~500 m bis ~60 m), scharfe Kämme
    // - Runsen: umgedrehtes Grat-Rauschen (~320 m bis ~40 m) schneidet V-förmige Rinnen ein
    // - Buckel: erodiertes Rauschen bis ~30 m (an steilen Stellen glatter)
    const float rugged = smoothstep(40.0f, 600.0f, peaks);
    const float crags = (ridgedNoise(x / 500.0f, z / 500.0f, seed_ + 506, 4) - 0.4f) * 200.0f;
    const float gullies = (ridgedNoise(z / 320.0f, -x / 320.0f, seed_ + 508, 4) - 0.4f) * -120.0f;
    const float bumps = erodedNoise(x / 260.0f, z / 260.0f, seed_ + 507, 4) * 40.0f;
    const float detail = rugged * (crags + gullies + bumps) + smoothstep(0.0f, 150.0f, peaks) * bumps * 0.5f;
    return foothills + mountains * (base + peaks + detail);
}

float Heightmap::at(int ix, int iz) const {
    ix = std::clamp(ix, 0, kCells - 1);
    iz = std::clamp(iz, 0, kCells - 1);
    return values_[(size_t)iz * kCells + ix];
}

float Heightmap::heightAt(float x, float z) const {
    // Im Kern exakt 0 (auch nicht durch die Interpolation von außen angehoben)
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
