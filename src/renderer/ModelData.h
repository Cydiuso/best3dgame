#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

// Fertige Modelle aus Dateien (glTF aus Blender, siehe models/ImportedModels.h) mit Texturen: einmal auf die GPU
// geladen und je Aufstellung als Instanz gezeichnet (ModelRenderer). Reine CPU-Daten ohne Vulkan.

// Welche Texturen ein Vertex nutzt (ModelVertex::maps, Bits; model.frag)
constexpr uint32_t kMapBaseColor = 1; // Grundfarbe mal Textur
constexpr uint32_t kMapNormal = 2;    // Normal Map (braucht die Tangente)
constexpr uint32_t kMapOrm = 4;       // Verdeckung (R), Rauheit (G), Metall (B)

// Vertex eines Modells (model.vert). Muss zu ModelRenderer (Vertex-Input) passen.
struct ModelVertex {
    Vec3  position; // m, Modellkoordinaten (Fußpunkt im Ursprung, Y oben, vorn = -z)
    Vec3  normal;
    Vec3  color;    // Grundfarbe linear, Material im Rotkanal wie character.frag (rot + 2 * Material)
    float u = 0, v = 0;   // Texturkoordinaten
    float maps = 0;       // kMap*-Bits als Zahl (innerhalb eines Teils überall gleich, Interpolation ändert nichts)
    float tinted = 0;     // 1 = Grundfarbe aus der Instanz (z. B. Decke in der Spielerfarbe)
    float tangent[4] = {1, 0, 0, 1}; // xyz Tangente (Richtung von u), w = ±1 Richtung der Bitangente (v)
};
static_assert(sizeof(ModelVertex) == 68, "ModelVertex muss dicht gepackt sein");

// Bild einer Textur: RGBA, 4 Byte je Pixel, Zeilen von oben; leer = keine
struct ModelTexture {
    int                  width = 0, height = 0;
    std::vector<uint8_t> pixels;

    bool empty() const { return pixels.empty(); }
};

// Teil eines Modells mit eigenen Texturen (ein Material aus Blender, z. B. Gestell, Decke, Kissen): ein Draw je Teil.
// Die Dreiecke eines Teils liegen in ModelData::indices zusammen
struct ModelPart {
    uint32_t     firstIndex = 0, indexCount = 0;
    ModelTexture baseColor; // sRGB
    ModelTexture normal;    // linear, Tangentenraum (0..255 -> -1..1)
    ModelTexture orm;       // linear: R Verdeckung, G Rauheit, B Metall (Faktoren des Materials schon eingerechnet)
};

struct ModelData {
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t>    indices;
    std::vector<ModelPart>   parts;
    // Kugel um alle Vertices (Modellkoordinaten), zum Aussortieren außerhalb des Bildes
    Vec3                     center;
    float                    radius = 0;

    bool empty() const { return indices.empty(); }
};

// Welche Modelle es gibt (Index in die Liste beim Hochladen, Renderer::uploadModels). Ab Count folgen die Modelle des
// Projekts (eigene Gegner, models/ImportedModels.h loadProjectModels) – ihr Index ist Count + Nummer im Projekt
enum class ModelId : uint32_t { Bed, Count };

// Ein aufgestelltes Modell in diesem Frame
struct ModelInstance {
    ModelId model = ModelId::Bed;
    Vec3    position; // Fußpunkt (m)
    float   yaw = 0;  // Drehung um die Hochachse wie die Blickrichtung (Bogenmaß; Modell-vorn -z zeigt dorthin)
    Vec3    tint{1, 1, 1}; // Farbe (linear) für Vertices mit tinted = 1
    float   scale = 1;     // Größe (Faktor um den Fußpunkt)
};
