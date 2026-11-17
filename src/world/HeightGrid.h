#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Selbst geformtes Gelände (Editor, Szene im Modus "eigene Karte"): ein Höhenraster über ±halfSize m um den Ursprung,
// alle kSpacing m ein Punkt – derselbe Abstand wie das feine Gitter des Gelände-Renderers (Terrain::kDetailSpacing),
// so landet jeder Punkt genau auf einem gezeichneten. Außerhalb geht es eben weiter (Höhe am Rand).
struct HeightGrid {
    static constexpr float kSpacing = 2.5f; // m, wie Terrain::kDetailSpacing

    float              halfSize = 256.0f; // m
    int                stride = 0;        // Punkte je Kante
    std::vector<float> heights;           // m, Zeile für Zeile (z, dann x)

    void reset(float half, float base) {
        halfSize = std::clamp(half, 32.0f, 1200.0f);
        stride = (int)std::lround(2.0f * halfSize / kSpacing) + 1;
        halfSize = (float)(stride - 1) * kSpacing * 0.5f;
        heights.assign((size_t)stride * (size_t)stride, base);
    }
    float& at(int ix, int iz) { return heights[(size_t)iz * (size_t)stride + (size_t)ix]; }
    float  at(int ix, int iz) const { return heights[(size_t)iz * (size_t)stride + (size_t)ix]; }
    // Gitterpunkt (gebrochen) zu einer Lage in m
    float gridX(float x) const { return (x + halfSize) / kSpacing; }

    // Höhe an (x, z), bilinear zwischen den Punkten
    float sample(float x, float z) const {
        if (stride < 2) return 0.0f;
        const float gx = std::clamp(gridX(x), 0.0f, (float)(stride - 1));
        const float gz = std::clamp(gridX(z), 0.0f, (float)(stride - 1));
        const int ix = std::min((int)gx, stride - 2), iz = std::min((int)gz, stride - 2);
        const float fx = gx - (float)ix, fz = gz - (float)iz;
        const float a = at(ix, iz) + (at(ix + 1, iz) - at(ix, iz)) * fx;
        const float b = at(ix, iz + 1) + (at(ix + 1, iz + 1) - at(ix, iz + 1)) * fx;
        return a + (b - a) * fz;
    }
};
