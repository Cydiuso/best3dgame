#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "logic/Project.h"
#include "models/PropModels.h"
#include "renderer/GroundLook.h"
#include "renderer/ModelData.h"
#include "rules/PlayerMovement.h"

// Materials of a project (logic/Project.h MaterialDef: templates of the base type "material") for the renderer, and
// the mesh of the surfaces covered with them (the shapes of a map, game/SceneObjects.h).
//
// A material names up to six image files; the renderer reads three textures (ModelRenderer, the same shader as the
// models from files): the picture, the normal map with the height in its alpha, and one image of occlusion, roughness
// and metal. loadMaterials puts them together. Everything else a material says - tile size, tint, relief, glow - is
// in the vertices: changing it loads no image again.
//
// Texture coordinates are metres on the surface divided by the tile size, laid along the faces of a shape: a wall of
// two boxes side by side shows one unbroken picture (both count from the same point), a plate of 4 m is 4 m on every
// shape whatever its size. A shape the logic moves counts from its own foot point instead, so its picture moves along.

// What the vertices of a surface carry of a material
struct MaterialLook {
    std::string name;
    float       tile = 2;       // m per repeat
    Vec3        tint{1, 1, 1};  // linear
    float       relief = 0;     // m the height reaches in (0 = none, or its normal map has no height)
    uint32_t    maps = 0;       // kMap* bits: which of its textures the shader reads (renderer/ModelData.h)
};

// The materials of a project, loaded: the same index in looks and textures is the material of a SurfaceMesh::Part
struct MaterialSet {
    std::vector<MaterialLook>    looks;
    std::vector<SurfaceTextures> textures; // for Renderer::uploadMaterials
    // The textures made, by what they were made of (file names with the size and checksum of their bytes, values):
    // loading again takes over those that would come out the same
    struct Made {
        TextureRef texture;      // nullptr: the image could not be read
        bool       height = false; // a normal map: its alpha holds a height
    };
    std::map<std::string, Made> made;
    std::map<std::string, std::string> files; // the image files asked for: what tells their state apart ("-" = none)

    int  find(std::string_view name) const; // -1 = the project has no such material
    // After Renderer::uploadMaterials: the pixels are in video memory now, the copies here are freed (a 2K picture is
    // 16 MB). The set still says what it holds - loading again takes over what is unchanged - but can only be uploaded
    // to the renderer that has its images
    void dropPixels();
    bool empty() const { return looks.empty(); }
};

// image: the bytes of an image file of the project by its name (empty = missing; the log names it once).
// before: the set loaded last - what is unchanged is not decoded again (and keeps its place in video memory)
// sameFiles: the files are as they were when the set before was loaded - only those a new texture is made of are read
// (the editor while a value of a material is being changed: nothing is read from the disk for a new tile size)
using ImageSource = std::function<std::vector<uint8_t>(const std::string&)>;
MaterialSet loadMaterials(std::span<const MaterialDef> defs, const ImageSource& image, const MaterialSet* before = nullptr,
                          bool sameFiles = false);

// The ground of a landscape (logic/Project.h GroundDef) for the renderer (Renderer::setGround): the colors of its places
// - of a material the mean of its picture times its tint, from which the shades of the place are made - and their
// pictures, scaled to the size of the ground textures.
struct GroundSet {
    GroundDef  def;
    GroundLook look;
    PropLook   props; // the stones and small plants that fit it
    struct Made {     // of the picture of a place
        std::string key;  // the files it was made of with their checksums; empty = the standard one
        Vec3        mean; // linear
    };
    std::array<Made, kGroundZones> made;
};
// before: the set the renderer shows now (Renderer::setGround got its look last) - pictures that would come out the same
// are taken over from it. sameFiles: as for loadMaterials
GroundSet loadGround(const GroundDef& def, const ImageSource& image, const GroundSet* before = nullptr, bool sameFiles = false);

// Appends one part of a shape (a box with a slanting top or a sphere, as its collision: scene/Scene.h sceneShape)
// covered with the material. anchor: the point its texture coordinates count from (the origin of the world for what
// stands, the foot point of a shape that moves)
void appendSurfaceShape(SurfaceMesh& mesh, const ShapeCollider& part, const MaterialLook& look, const Vec3& anchor);
