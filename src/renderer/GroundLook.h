#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// What the ground of a landscape looks like for the renderer: the colors and values the shaders mix it of and the
// pictures of its places. A project says it with its templates (logic/Project.h GroundDef); models/Materials.h
// makeGroundLook works it out. The defaults here are the standard: a temperate valley.

// The places the shaders know, by where they lie (shaders/terrainmaterials.glsl; layers of the ground textures)
enum class GroundZone : uint8_t { Flat, Bare, Plants, Steep, Loose, High, Shore, Count };
constexpr size_t kGroundZones = (size_t)GroundZone::Count;
// The standard pictures of the engine: textures/terrain/NAME_color.jpg, NAME_normal.jpg and NAME_height.jpg beside the program
constexpr const char* kGroundPictureNames[kGroundZones] = {"meadow", "dirt", "litter", "rock", "scree", "snow", "mud"};

struct GroundColor { // a vec4 of the shaders: linear color and one more value
    float r = 0, g = 0, b = 0, w = 0;
    bool operator==(const GroundColor&) const = default;
};

// Must match GroundLook in shaders/common.glsl (the comments there say what each one is)
struct GroundPalette {
    GroundColor flatMoist{0.060f, 0.105f, 0.035f, 0.45f}, flatMiddle{0.115f, 0.125f, 0.050f, 0.5f};
    GroundColor flatLight{0.150f, 0.165f, 0.060f, 0.75f}, flatPale{0.085f, 0.100f, 0.065f, 0.55f};
    GroundColor flatSparse{0.15f, 0.13f, 0.065f, 1.0f};
    GroundColor flatHigh{1.1f, 1.0f, 0.8f, 1.0f}, flatHighDry{0.20f, 0.19f, 0.09f, 1.0f};
    GroundColor grassLush{0.088f, 0.190f, 0.045f, 1.0f}; // not too pure a green: some yellow and gray in it
    GroundColor grassDry{0.270f, 0.250f, 0.085f}, grassDark{0.042f, 0.115f, 0.032f};
    GroundColor grassShort{0.20f, 0.20f, 0.07f}, grassTall{0.085f, 0.15f, 0.085f}, grassStraw{0.21f, 0.20f, 0.07f};
    GroundColor grassDeep{0.045f, 0.10f, 0.045f}, grassTip{0.30f, 0.26f, 0.10f};
    GroundColor bareSpot{0.16f, 0.14f, 0.08f}, bareDry{0.17f, 0.14f, 0.09f, 0.6f}, bareMoist{0.09f, 0.07f, 0.045f};
    GroundColor bareSlope{0.20f, 0.16f, 0.10f};
    GroundColor plantsDeep{0.045f, 0.034f, 0.024f}, plantsLitter{0.11f, 0.08f, 0.048f}, plantsDry{0.13f, 0.10f, 0.06f};
    GroundColor plantsTrunk{0.035f, 0.026f, 0.018f}, plantsEdge{0.12f, 0.10f, 0.06f};
    GroundColor farPlants{0.030f, 0.065f, 0.035f, 1.0f};
    GroundColor steepCool{0.22f, 0.23f, 0.245f}, steepWarm{0.37f, 0.31f, 0.23f}, steepDark{0.13f, 0.125f, 0.12f};
    GroundColor steepGrowth{0.85f, 1.0f, 0.7f};
    GroundColor loose{0.24f, 0.225f, 0.195f};
    GroundColor high{0.80f, 0.82f, 0.86f, 1150.0f};
    GroundColor shore{0.12f, 0.09f, 0.055f};
    GroundColor waterBody{0.042f, 0.068f, 0.048f}, waterScatter{0.54f, 0.90f, 0.60f}, waterAbsorb{1.8f, 0.7f, 1.0f};
    // r = m per tile (as shaders/terrainmaterials.glsl kBakeTile), g = gloss
    std::array<GroundColor, kGroundZones> place{{{1.6f, 0.0f}, {2.5f, 0.03f}, {2.0f, 0.02f}, {5.0f, 0.05f},
                                                  {1.6f, 0.035f}, {3.0f, 0.08f}, {1.6f, 0.12f}}};
    bool operator==(const GroundPalette&) const = default;
};
static_assert(sizeof(GroundPalette) % 16 == 0);

// The picture of a place in the format of the ground textures (TerrainTextures::kSize² pixels)
struct GroundPicture {
    std::vector<uint8_t> albedo; // RGBA: color (sRGB) + height
    std::vector<uint8_t> normal; // RG: slopes, y down like the image rows
};
using GroundPictures = std::array<std::shared_ptr<GroundPicture>, kGroundZones>;

struct GroundLook {
    GroundPalette  palette;
    GroundPictures pictures; // nullptr = the standard one of the place. Once in video memory their pixels are freed
};
