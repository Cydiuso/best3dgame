#pragma once

#include <cstdint>
#include <vector>

// Gelände für den Renderer (Terrain::buildRenderData): zwei Höhengitter, die der Vertex-Shader selbst ausliest, und
// dazu je ein Gitter mit Normalen für die Beleuchtung je Pixel (terrain.frag) – so bleibt die Form der Hänge auch dort
// sichtbar, wo die Eckpunkte weit auseinanderliegen. Normale gepackt: x und z als 2 x 16 Bit (snorm, unpackSnorm2x16),
// y = sqrt(1 - x² - z²) (zeigt immer nach oben).
// Reine CPU-Daten ohne Vulkan (die Welt-Erzeugung liegt in b3d_common).
struct TerrainData {
    // Feines Gitter um das Tal: Terrain::kDetailHalfSize, Abstand Terrain::kDetailSpacing
    int                   detailStride = 0;  // Punkte je Kante
    std::vector<float>    detailHeights;     // m, Zeile für Zeile (z, dann x)
    std::vector<uint32_t> detailInfo;        // Bits 0-7: Verdeckung unter Bäumen (255 = frei), 8-15: Uferschlamm, 16-23/24-31: Grasmaske open/light (grassMask)
    std::vector<uint32_t> detailNormals;     // gepackte Normale je Punkt
    // Grobes Gitter über die ganze Welt: Heightmap::kCells Punkte, Abstand Heightmap::kSpacing
    int                   coarseCells = 0;
    std::vector<float>    coarseHeights;     // m
    std::vector<uint32_t> coarseNormals;     // gepackte Normale je Punkt
    // Mulde/Grat je Punkt (0..255, 128 = eben, mehr = Mulde), vier Punkte je uint (Byte i = Punkt 4k+i)
    std::vector<uint32_t> coarseCavity;
    // Stammfüße für die Abdunklung am Boden (terrain.frag): Raster aus kTrunkCell-m-Zellen über das feine Gebiet, je
    // Zelle zwei Plätze (uint): Bits 0-7 / 8-15 Lage in der Zelle x / z (0..255 = 0..kTrunkCell m), 16-23 Stammradius
    // (je 5 mm, 0 = leer). Zeile für Zeile (z, dann x)
    static constexpr float kTrunkCell = 4.0f;
    int                   trunkSide = 0;
    std::vector<uint32_t> trunkCells;
};
