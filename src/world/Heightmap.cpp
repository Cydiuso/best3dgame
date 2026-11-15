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

// Rinnen, die hangabwärts laufen: die Berge stehen ringsum ums Tal, ihre Hänge fallen daher grob zur Mitte hin ab.
// In Polarkoordinaten (Bogen um die Mitte, Abstand von ihr) ist ein Rauschen quer zum Bogen eng und entlang des
// Radius lang gestreckt – seine Nullstellen sind lange, schmale Rinnen von oben nach unten. Der Winkel springt bei
// ±180°: dort übernimmt eine zweite, um 180° versetzte Lesart (weich überblendet), damit keine Naht entsteht.
// Liefert 0..1 (1 = Mitte einer Rinne). spacing = Abstand der Rinnen (m), length = Länge (m).
float radialChannels(float x, float z, float spacing, float length, uint32_t seed) {
    const float r = std::hypot(x, z);
    const float a = std::atan2(z, x); // -pi..pi
    const float a2 = a < 0.0f ? a + 2.0f * kPi : a; // 0..2pi: Sprung bei 0 statt bei ±pi
    auto at = [&](float angle, uint32_t s) {
        // Mäandern: der Bogen wird mit dem Abstand leicht verschoben
        const float arc = angle * r + 0.35f * spacing * gradientNoiseD(r / (length * 0.5f), angle * 3.0f, s + 7).v;
        const float n = gradientNoiseD(arc / spacing, r / length, s).v;
        return 1.0f - smoothstep(0.0f, 0.3f, std::abs(n));
    };
    const float w = smoothstep(0.5f * kPi, 0.8f * kPi, std::abs(a)); // nahe ±180° die zweite Lesart
    return (1.0f - w) * at(a, seed) + w * at(a2, seed + 101);
}

// Felsstufen: Höhe in Stufen von step m, jede mit flachem Absatz (Band, auf dem Gras und Schnee liegen) und steiler
// Wand darüber. Über strength (0..1) zur glatten Höhe gemischt
float terraced(float h, float step, float strength) {
    const float k = h / step, f = k - std::floor(k);
    const float stepped = (std::floor(k) + smoothstep(0.45f, 1.0f, f)) * step;
    return h + (stepped - h) * strength;
}

float cubic(float p0, float p1, float p2, float p3, float t) { // Catmull-Rom
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

} // namespace

Heightmap::Heightmap(uint32_t seed, float mountainScale)
    : seed_(seed), mountainScale_(mountainScale), values_((size_t)kCells * kCells) {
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
    const float foothills = (fbm(x / 380.0f, z / 380.0f, 4, seed_ + 501) - 0.5f) * 80.0f * std::min(mountainScale_, 1.0f)
                            * smoothstep(kCoreRadius, 700.0f, r);

    // Talrand: wo die Berge beginnen, schwankt um 900 m (mal Bucht, mal vorspringender Rücken)
    const float edge = 900.0f + 500.0f * (valueNoise(x / 900.0f, z / 900.0f, seed_ + 502) - 0.5f);
    const float mountains = smoothstep(edge - 150.0f, edge + 1100.0f, r);
    if (mountains <= 0.0f) return foothills;

    // Bergland: Ketten aus Grat-Rauschen, darüber erodiertes Rauschen für Rinnen und Täler; großräumig mal höhere,
    // mal niedrigere Ketten. Die Lage ist verbogen (Domain Warping, bis ~±700 m): Ketten und Grate knicken ab und
    // schwingen aus, statt gleichmäßig zu verlaufen
    const float wx = x + 1400.0f * (fbm(x / 3000.0f, z / 3000.0f, 3, seed_ + 510) - 0.5f);
    const float wz = z + 1400.0f * (fbm(x / 3000.0f, z / 3000.0f, 3, seed_ + 511) - 0.5f);
    const float ridges = ridgedNoise(wx / 4500.0f, wz / 4500.0f, seed_ + 503, 5);                 // 0..1
    const float eroded = erodedNoise(wx / 2600.0f, wz / 2600.0f, seed_ + 505, 5) * 0.5f + 0.5f;   // etwa 0..1
    const float ranges = 0.6f + 0.8f * fbm(x / 8000.0f, z / 8000.0f, 2, seed_ + 504);
    const float shape = std::clamp(0.75f * ridges + 0.4f * eroded - 0.2f, 0.0f, 1.2f);
    // Höherer Exponent: breitere, ruhigere Füße und schärfere, steilere Gipfel
    // Welteinstellung "Berge" skaliert die Gipfel (die feineren Formen folgen über rugged)
    const float peaks = std::pow(shape, 2.5f) * 2900.0f * ranges * mountainScale_;
    // Der Fuß steigt mit der Entfernung an: hinten liegen die Täler höher, die Ketten wirken gestaffelt
    const float base = 80.0f + 220.0f * smoothstep(1000.0f, 6000.0f, r);

    // Feinere Formen auf den Bergen, je höher desto kräftiger (am Fuß und im Tal ruhig):
    // - Felsrippen und Grate: Grat-Rauschen (~500 m bis ~60 m), scharfe Kämme
    // - Runsen: umgedrehtes Grat-Rauschen (~320 m bis ~40 m) schneidet V-förmige Rinnen ein
    // - Buckel: erodiertes Rauschen bis ~30 m (an steilen Stellen glatter)
    // - Rinnen: lange, schmale Furchen hangabwärts (radialChannels), zwei Größen, im Fels tiefer
    const float rugged = smoothstep(40.0f, 600.0f, peaks);
    const float crags = (ridgedNoise(wx / 500.0f, wz / 500.0f, seed_ + 506, 4) - 0.4f) * 220.0f;
    const float gullies = -(radialChannels(x, z, 260.0f, 900.0f, seed_ + 508) * 55.0f
                            + radialChannels(x, z, 90.0f, 350.0f, seed_ + 509) * 22.0f);
    const float bumps = erodedNoise(x / 260.0f, z / 260.0f, seed_ + 507, 4) * 40.0f;
    const float detail = rugged * (crags + gullies + bumps) + smoothstep(0.0f, 150.0f, peaks) * (bumps * 0.5f + gullies * 0.3f);
    float h = base + peaks + detail;
    // Felsstufen (Schichtgestein): nur stellenweise (großflächiges Rauschen) und nur im Fels, nicht an den Matten am Fuß.
    // Stufenhöhe je Gebiet 45-90 m, die Bänder sind leicht geneigt (die Schichten liegen schräg)
    const float layered = smoothstep(0.45f, 0.7f, fbm(x / 2200.0f, z / 2200.0f, 2, seed_ + 512)) * rugged;
    if (layered > 0.0f) {
        const float step = 45.0f + 45.0f * valueNoise(x / 3000.0f, z / 3000.0f, seed_ + 513);
        const float dip = 0.04f * (x * 0.6f + z * 0.8f) * (valueNoise(x / 4000.0f, z / 4000.0f, seed_ + 514) - 0.5f);
        h = terraced(h + dip, step, 0.75f * layered) - dip;
    }
    return foothills + mountains * h;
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
