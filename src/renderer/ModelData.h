#pragma once

#include <cstdint>
#include <vector>

#include "models/ModelGrid.h"
#include "math/Math.h"

// Finished models from files (glTF from Blender, see models/ImportedModels.h) with textures: loaded onto the GPU once
// and drawn as an instance per placement (ModelRenderer). Pure CPU data without Vulkan.
// Which textures a vertex uses (ModelVertex::maps, bits; model.frag)
constexpr uint32_t kMapUnlit = 8; // KHR_materials_unlit
constexpr uint32_t kMapBaseColor = 1; // base color times texture
constexpr uint32_t kMapNormal = 2;    // normal map (needs the tangent)
constexpr uint32_t kMapOrm = 4;       // occlusion (R), roughness (G), metal (B)

// Vertex of a model (model.vert). Must match ModelRenderer (vertex input).
struct ModelVertex {
    Vec3  position; // m, model coordinates (foot point at the origin, Y up, front = -z)
    Vec3  normal;
    Vec3  color;    // base color linear, material in the red channel as in character.frag (red + 2 * material)
    float u = 0, v = 0;   // texture coordinates
    float maps = 0;       // kMap* bits as a number (the same everywhere within a part, interpolation changes nothing)
    float tinted = 0;     // 1 = base color from the instance (e.g. blanket in the player color)
    float tangent[4] = {1, 0, 0, 1}; // xyz tangent (direction of u), w = ±1 direction of the bitangent (v)
    float parallaxScale = 0; // UV depth for tiled normal maps with height in alpha
};
static_assert(sizeof(ModelVertex) == 72, "ModelVertex must be tightly packed");

// Image of a texture: RGBA, 4 bytes per pixel, rows from the top; empty = none
struct ModelTexture {
    int                  width = 0, height = 0;
    std::vector<uint8_t> pixels;

    bool empty() const { return pixels.empty(); }
};

// Part of a model with its own textures (one material from Blender, e.g. frame, blanket, pillow): one draw per part.
// The triangles of a part lie together in ModelData::indices
struct ModelPart {
    uint32_t     firstIndex = 0, indexCount = 0;
    ModelTexture baseColor; // sRGB
    ModelTexture normal;    // linear, tangent space (0..255 -> -1..1)
    ModelTexture orm;       // linear: R occlusion, G roughness, B metal (material factors already included)
};

struct ModelData {
    GridLayout grid;
    ModelLight light;
    int sharedMaterial = -1; // grid variants reuse the source model's single material in the same upload
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t>    indices;
    std::vector<ModelPart>   parts;
    // Sphere around all vertices (model coordinates), for culling outside the picture
    Vec3                     center;
    float                    radius = 0;

    bool empty() const { return indices.empty(); }
};

// Which models exist (index into the list when uploading, Renderer::uploadModels). From Count on follow the models of
// the project (custom enemies, models/ImportedModels.h loadProjectModels) – their index is Count + number in the
// project
enum class ModelId : uint32_t { Bed, Count };

// A placed model in this frame
struct ModelInstance {
    ModelId model = ModelId::Bed;
    Vec3    position; // foot point (m)
    float   yaw = 0;  // rotation about the vertical axis like the view direction (radians; model front -z points there)
    Vec3    tint{1, 1, 1}; // color (linear) for vertices with tinted = 1
    float   scale = 1;     // size (factor around the foot point)
    Quat    turn;          // turned freely before the yaw (a thing held in a hand); most stand upright: none
    bool    sky = false;  // follows the camera and never casts shadows
};
// The whole rotation of an instance: first its turn, then the yaw – about y like rotY in models/ModelKit.h
// (x' = c x - s z, z' = s x + c z). model.vert and the ray-tracing scene turn by it
inline Quat modelRotation(const ModelInstance& inst) {
    return quatFromAxisAngle({0, 1, 0}, -inst.yaw) * inst.turn;
}
