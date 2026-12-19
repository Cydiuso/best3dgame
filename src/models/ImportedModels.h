#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "renderer/ModelData.h"

// Models from files (built in Blender, exported as glTF): live next to the program under models/ (source in the
// project: assets/models, CMake copies them). Which file belongs to which ModelId is listed in ImportedModels.cpp.
//
// From Blender: File > Export > glTF 2.0, format "glTF Separate" (or .glb), +Y up, normals, UVs and tangents on; scale
// 1 = 1 m, foot point at the origin, front towards -Y in Blender (becomes -z in the game).
// Every material becomes a part with its own textures (ModelPart, one draw per part): base color, normal map and ORM
// (occlusion/roughness/metal, as Blender bakes them). Maps are limited to 1024², except base color and normals on
// modular grids, relief and skin (2048²) and unlit colors (2048²). BLEND parts use the alpha of the base color
// times the texture alpha and are drawn individually in depth order. Base color, roughness
// and metal of the material act as factors (as in glTF), also without a texture. Metal (> 0.5) shines like the metal of
// the figures, otherwise lit like cloth/wood (characterlight.glsl). Normal map strength and occlusion strength from the
// material are not evaluated (Blender exports 1).
//
// Returns one ModelData per ModelId (order = ModelId). If a file is missing or broken, the entry stays empty – the game
// then draws the built-in fallback model (e.g. appendBed); the output names the reason.
std::vector<ModelData> loadImportedModels();
// Starts reading them on another thread (decoding their textures takes most of a second). Call it early when a world
// is going to be shown: the next loadImportedModels() then takes what was read instead of reading itself.
void preloadImportedModels();

struct Project;
struct MaterialSet;
// Models of a project (custom enemies, logic/Project.h property "Modell"): the files files in the folder dir, each a
// .glb from Blender as above. Result in the same order; what is missing or broken stays empty (the output names the
// reason) – then the game draws the built-in model. Upload with Renderer::uploadModels(models, (size_t)ModelId::Count)
//
// materials: the materials of the project (models/Materials.h), loaded and uploaded before. A material of a file
// whose name is that of one of them shows the images of the project instead of its own - so a file need not embed
// them, and a wall is the same on a model and on a shape. From the material of the project come its three images,
// its tint (times the base color of the file), its glow and its relief (depth / tile size, unless the file says its
// own "extras.parallaxScale"): the texture coordinates of the model are expected to repeat every tile size, as those
// of a shape do. Roughness and metal factors of the file do not count then. A name the project does not have is a
// material of the file as before
std::vector<ModelData> loadProjectModels(const std::filesystem::path& dir, std::span<const std::string> files,
                                         const Project* project = nullptr, const MaterialSet* materials = nullptr);

// What tells the bytes of two image files apart (64 bits over all of them, eight at a time: 31 MB in a few ms)
uint64_t imageBytesHash(std::span<const uint8_t> bytes);
// Halves an image (averaging each 2x2 pixels) until neither side is longer than limit. srgb: its colors are stored as
// sRGB – then averaged linearly (fine light/dark patterns would get too dark otherwise)
void shrinkTexture(ModelTexture& texture, bool srgb, int limit);

class Scene;
// Keep file indices stable for templates. Unique grid sizes follow the source meshes.
std::vector<ModelSpec> modelSpecs(std::span<const std::string> files, const Scene* scene,
                                  std::span<const ModelData> sources);
void appendGridModels(std::vector<ModelData>& models, std::span<const ModelSpec> specs);
