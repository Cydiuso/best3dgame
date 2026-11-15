#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "math/Math.h"

// Liest Modelle im glTF-2.0-Format (Export aus Blender: "glTF Separate" = .gltf + .bin + Bilder, "glTF Embedded" =
// .gltf mit eingebetteten Daten, "glTF Binary" = .glb). Eigener kleiner Leser ohne Bibliothek: nur, was Modelle für
// dieses Spiel brauchen – Dreiecke mit Lage, Normale, Tangente, Texturkoordinaten, Indizes, Knoten-Hierarchie
// (Verschieben, Drehen, Strecken bzw. Matrix) und je Material Grundfarbe, Rauheit, Metall und die Texturen für
// Grundfarbe, Normalen und Verdeckung/Rauheit/Metall.
// Nicht unterstützt (wird übersprungen bzw. gemeldet): Animationen, Skinning, Morph Targets, Sparse Accessors,
// andere Primitive als Dreiecke, Erweiterungen (z. B. KHR_materials_sheen).
// Einheiten wie in Blender: 1 = 1 m, Y oben (der Exporter dreht Blenders Z-oben schon um).

struct GltfMaterial {
    std::string name;
    Vec3        baseColor{1, 1, 1}; // linear (glTF speichert Grundfarben linear)
    float       roughness = 1;      // 0 glatt .. 1 rau
    float       metallic = 0;       // 0 .. 1
    // Texturen: Index in GltfScene::images, -1 = keine
    int         baseColorImage = -1;
    int         normalImage = -1;            // Normal Map (Tangentenraum, +Y = Bitangente wie in glTF)
    float       normalScale = 1;             // Stärke der Normal Map
    int         occlusionImage = -1;         // Verdeckung im Rotkanal
    float       occlusionStrength = 1;
    int         metallicRoughnessImage = -1; // Rauheit im Grün-, Metall im Blaukanal (Faktoren oben multipliziert)
};

struct GltfImage {
    std::string          name;
    std::vector<uint8_t> encoded; // Dateiinhalt (PNG oder JPG), noch nicht dekodiert
};

// Ein Teil des Modells mit einem Material, schon in Modellkoordinaten (Knoten-Transformationen angewandt)
struct GltfPrimitive {
    std::string           nodeName;
    std::vector<Vec3>     positions;
    std::vector<Vec3>     normals; // leer = keine im File (dann flach aus den Dreiecken rechnen)
    std::vector<float>    tangents; // 4 je Vertex (xyz Tangente, w = ±1 Richtung der Bitangente), leer = keine
    std::vector<float>    uvs;     // 2 je Vertex, leer = keine Texturkoordinaten
    std::vector<uint32_t> indices; // Dreiecksliste
    int                   material = -1; // Index in GltfScene::materials, -1 = Standardmaterial
};

struct GltfScene {
    std::vector<GltfPrimitive> primitives;
    std::vector<GltfMaterial>  materials;
    std::vector<GltfImage>     images;
    std::vector<std::string>   warnings; // Übersprungenes (für die Ausgabe)
};

// Liest .gltf oder .glb samt Puffern und Bildern. Leer bei Fehler; error sagt dann, was nicht stimmt.
std::optional<GltfScene> loadGltf(const std::filesystem::path& path, std::string& error);
