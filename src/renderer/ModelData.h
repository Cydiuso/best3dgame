#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "models/ModelGrid.h"
#include "math/Math.h"

// Finished models from files (glTF from Blender, see models/ImportedModels.h) with textures: loaded onto the GPU once
// and drawn as an instance per placement (ModelRenderer). Pure CPU data without Vulkan.
// Which textures a vertex uses (ModelVertex::maps, bits; model.frag)
constexpr uint32_t kMapFiber = 16; // hair with an authored root-to-tip tangent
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
    // Which image this is (shareTexture gives every image a number of its own): the renderer keeps an image it was
    // handed before only once in video memory, however many parts, models and materials show it
    uint64_t             id = 0;

    bool empty() const { return pixels.empty(); }
};
// An image several parts may share (nullptr = none: the part then reads one pixel of a standard value)
using TextureRef = std::shared_ptr<const ModelTexture>;
inline TextureRef shareTexture(ModelTexture&& texture) { // (an empty one: nullptr)
    static std::atomic<uint64_t> next{1};
    if (texture.empty()) return nullptr;
    texture.id = next++;
    return std::make_shared<const ModelTexture>(std::move(texture));
}

// Part of a model with its own textures (one material from Blender, e.g. frame, blanket, pillow): one draw per part.
// The triangles of a part lie together in ModelData::indices
struct ModelPart {
    uint32_t   firstIndex = 0, indexCount = 0;
    TextureRef baseColor; // sRGB
    TextureRef normal;    // linear, tangent space (0..255 -> -1..1); alpha = height for the relief (white = surface)
    TextureRef orm;       // linear: R occlusion, G roughness, B metal (material factors already included)
    std::optional<float> blendOpacity; // absent: opaque, otherwise multiply by the base color texture's alpha
    std::string material; // its name in the file
};

// A material of a project as the renderer has it (Renderer::uploadMaterials; models/Materials.h loads them): the three
// images a surface with it reads. What else a material says (tile size, tint, relief) is in the vertices
struct SurfaceTextures {
    TextureRef baseColor, normal, orm; // as ModelPart
};
// Surfaces covered with materials of the project (the shapes of a map): one mesh in world coordinates, the triangles
// of a material together - one draw per material, however many shapes show it. Uploaded once for what stands
// (Renderer::uploadSurfaces) or handed over per frame for what moves or is being edited (FrameData::surfaces)
struct SurfaceMesh {
    struct Part {
        uint32_t material = 0; // index as uploaded (Renderer::uploadMaterials)
        uint32_t firstIndex = 0, indexCount = 0;
    };
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t>    indices;
    std::vector<Part>        parts;

    bool empty() const { return indices.empty(); }
    void clear() {
        vertices.clear();
        indices.clear();
        parts.clear();
    }
};

struct ModelData {
    // Original mesh ranges for rigid animation, before uploading the model.
    struct Node {
        std::string name;
        Vec3 pivot;
        size_t part, vertex, vertices, index, indices;
        size_t spin = 0; // one shared transform for all primitives of a spinning node
    };
    // Copy one rigid primitive, sharing the material and making positions relative to origin.
    void appendNode(const ModelData& source, const Node& node, Vec3 origin);
    std::vector<Node> nodes;
    std::vector<ModelSpin> spins;
    GridLayout grid;
    ModelLight light;
    // Another size of the grid model with this number among the project's models: its one part shows the images of
    // that model, which is uploaded before it (so they need not be kept in memory for it); -1 = none
    int gridOf = -1;
    // What the materials of the file are called. A part named like a material of the project shows that one
    // (models/Materials.h): its images are those of the MaterialSet the model was loaded with - when that set is
    // loaded anew, so must the model be
    std::vector<std::string> materialNames;
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t>    indices;
    std::vector<ModelPart>   parts; // opaque first, then blended (also after splitting a rig by node)
    uint32_t shadowIndexCount() const {
        for (const auto& part : parts)
            if (part.blendOpacity) return part.firstIndex;
        return (uint32_t)indices.size();
    }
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
