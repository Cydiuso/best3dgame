#pragma once

#include <cstdint>
#include <vector>

// Gelände für den Renderer (Terrain::buildRenderData): zwei Höhengitter, die der Vertex-Shader selbst ausliest.
// Reine CPU-Daten ohne Vulkan (die Welt-Erzeugung liegt in b3d_common).
struct TerrainData {
    // Feines Gitter um das Tal: Terrain::kDetailHalfSize, Abstand Terrain::kDetailSpacing
    int                   detailStride = 0;  // Punkte je Kante
    std::vector<float>    detailHeights;     // m, Zeile für Zeile (z, dann x)
    std::vector<uint32_t> detailInfo;        // Bits 0-7: Verdeckung unter Bäumen (255 = frei), 8-15: Uferschlamm
    // Grobes Gitter über die ganze Welt: Heightmap::kCells Punkte, Abstand Heightmap::kSpacing
    int                   coarseCells = 0;
    std::vector<float>    coarseHeights;     // m
};
