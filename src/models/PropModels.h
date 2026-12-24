#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "renderer/MeshData.h"
#include "world/Details.h"

class World;
struct GatherDef;
struct MaterialSet;
struct Project;

// Small things on the ground of a landscape: the details its template names (world/Details.h). Visuals only (no
// collision, not in the game state) and only from seed, terrain and templates – the same for all players, without
// network traffic.
// One fixed mesh in world coordinates (Renderer::uploadProps, props.vert + character.frag): material in the red channel
// (plant 6, stone 7), the wind deflection in the integer part of the green channel (props.vert).
// Only in the core of the landscape (within kPropRadius around its middle), around the pond and at the sources of
// rivers; outside, from a distance you only see plants and grass anyway.
constexpr float  kPropRadius = 180.0f; // m
// What it may cost: a cell of 3 m holds at most one piece, 11 000 in all. A model file with more triangles than this is
// not taken, and a mesh with more than this is built anew with fewer pieces
constexpr int    kMaxDetailModelTriangles = 600;
constexpr size_t kMaxDetailTriangles = 900000;

// Geometry of a model file, painted at its corners (no textures: everything is one mesh and one draw)
struct DetailModel {
    std::vector<Vec3>     positions, normals, colors; // colors with the material, as in the mesh
    std::vector<uint32_t> indices;                    // empty = the built-in shape
    float                 longest = 1;                // m, its longest side
};
// The details of a landscape, with what those with a model file need of it (models[i] belongs to details[i])
struct DetailSet {
    std::vector<DetailDef>   details;
    std::vector<DetailModel> models;
    bool empty() const { return details.empty(); }
};
// modelDir: where the model files lie (the folder "models" of the project, or the files from the server); materials and
// project: as for loadProjectModels
DetailSet loadDetails(std::vector<DetailDef> details, const std::filesystem::path& modelDir, const MaterialSet* materials,
                      const Project* project = nullptr);

// gathered: the kinds of gathering spots of the project (rules/Resources) – details that look like something to pick up
// are left out
MeshData buildProps(const World& world, uint32_t seed, const DetailSet& details, std::span<const GatherDef> gathered);

// A detail alone, for the editor: some pieces side by side on level ground around the origin, from the smallest to the
// largest. For character.frag like the figures (rebuilt every frame)
constexpr int kDetailPreviewPieces = 5;
void appendDetailPreview(MeshData& mesh, const DetailDef& def, const DetailModel* model);

// Gathering spot of a match (rules/Resources.h) as a model into mesh, for character.frag (rebuilt every frame like
// the figures, only the near ones). hits: blows already mined – a damaged rock gets smaller. index picks the shape
struct ResourceNode;
void appendResourceNode(MeshData& mesh, const ResourceNode& node, int index, int hits);
