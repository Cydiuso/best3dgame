#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "models/ModelGrid.h"
#include "math/Math.h"

// Reads models in glTF 2.0 format (export from Blender: "glTF Separate" = .gltf + .bin + images, "glTF Embedded" =
// .gltf with embedded data, "glTF Binary" = .glb). Own small reader without a library: only what models for this game
// need – triangles with position, normal, tangent, texture coordinates, indices, node hierarchy (translate, rotate,
// scale or matrix) and per material base color, roughness, metal and the textures for base color, normals and
// occlusion/roughness/metal.
// Not supported (skipped or reported): animations, skinning, morph targets, sparse accessors, primitives other than
// triangles, extensions (e.g. KHR_materials_sheen).
// Units as in Blender: 1 = 1 m, Y up (the exporter already turns Blender's Z-up around).

struct GltfMaterial {
    // Opt-in lighting response, independent of texture maps and material names.
    enum class Surface { Default, Skin, Hair };
    Surface surface = Surface::Default;
    std::string name;
    bool        unlit = false; // KHR_materials_unlit
    Vec3        baseColor{1, 1, 1}; // linear (glTF stores base colors linearly)
    std::optional<float> blendOpacity; // BLEND only: alpha of baseColorFactor
    float       roughness = 1;      // 0 smooth .. 1 rough
    float       metallic = 0;       // 0 .. 1
    // Textures: index into GltfScene::images, -1 = none
    int         baseColorImage = -1;
    int         normalImage = -1;            // normal map (tangent space, +Y = bitangent as in glTF)
    float       parallaxScale = 0;           // depth in UV units, normal map alpha stores height (0 = not said)
    float       normalScale = 1;             // strength of the normal map
    int         occlusionImage = -1;         // occlusion in the red channel
    float       occlusionStrength = 1;
    int         metallicRoughnessImage = -1; // roughness in the green, metal in the blue channel (factors above multiplied)
};

struct GltfImage {
    std::string          name;
    std::vector<uint8_t> encoded; // file content (PNG or JPG), not decoded yet
};

// A part of the model with one material, already in model coordinates (node transforms applied)
struct GltfPrimitive {
    std::string           nodeName;
    Vec3                  pivot; // node origin in model space
    size_t                spin = 0; // 1-based index into GltfScene::spins, or stationary
    std::vector<Vec3>     positions;
    std::vector<Vec3>     normals; // empty = none in the file (then compute flat from the triangles)
    std::vector<Vec3>     colors; // linear RGB of COLOR_0 (VEC3 or VEC4)
    std::vector<float>    tangents; // 4 per vertex (xyz tangent, w = ±1 direction of the bitangent), empty = none
    std::vector<float>    uvs;     // 2 per vertex, empty = no texture coordinates
    std::vector<uint32_t> indices; // triangle list
    int                   material = -1; // index into GltfScene::materials, -1 = default material
};

struct GltfScene {
    GridLayout grid;
    ModelLight light;
    std::vector<ModelSpin>     spins;
    std::vector<GltfPrimitive> primitives;
    std::vector<GltfMaterial>  materials;
    std::vector<GltfImage>     images;
    std::vector<std::string>   warnings; // skipped things (for the output)
};

// Reads .gltf or .glb including buffers and images. Empty on error; error then says what is wrong.
std::optional<GltfScene> loadGltf(const std::filesystem::path& path, std::string& error, std::string_view bytes = {});

// The names of the materials of a model file (the bytes of a .glb or .gltf), each once - only its JSON is read, no
// geometry and no image. A model shows a material of the project where one of its materials has that name
// (models/ImportedModels.h): server and client ask here which materials a map needs. Empty for a broken file
std::vector<std::string> gltfMaterialNames(std::string_view bytes);
