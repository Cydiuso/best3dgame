#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "world/WorldSettings.h"

// Large-scale heightmap: the valley around the start point and the mountains around it (backdrop to the horizon).
//
// Structure (distance r from the world center):
//   r < 250 m      nothing – there only the fine terrain from Terrain applies (hills, pond), as it always was
//   250 .. 900 m   gentle foothills (a few tens of meters)
//   250 .. 1050 m  depending on the world setting "Berge im Tal": knolls and single mountains (massifs with ridges)
//   from ~800 m    (LandForm::mountainsFrom, height LandForm::mountainHeight)
//                  mountains whose foot runs irregularly around the valley; up to 1.5 km high, steep, with ridges and
//                  gullies and finer rock ribs and ravines on them (down to ~30 m small). The chains are warped (domain
//                  warping), gullies run downhill (radialChannels), in places rock steps with grass bands
//                  (terraced, layered rock)
//
// The mountains come from "eroded noise": several octaves of noise in which fine octaves get weaker where the terrain
// is already steep. This forms smooth valleys, sharp ridges and gullies as with water erosion – but as a fixed formula.
// (A real erosion simulation is chaotic: tiny computation differences between two machines, for instance a Windows
// client and a Linux server, would give visibly different valleys there. Here they stay tiny, as with the rest of the
// terrain.)
//
// When loading, the formula is computed once into a grid (kCells² points, kSpacing m apart): the formula is expensive,
// the lookup in the grid cheap. Between the points it is interpolated cubically (smooth slopes, no kinks). Game and
// server compute the same grid from the seed.
class Heightmap {
public:
    static constexpr int   kCells = 2048;         // points per edge
    static constexpr float kSpacing = 8.0f;       // m between two points (finest shapes of the formula: ~30 m)
    static constexpr float kHalfExtent = 0.5f * kCells * kSpacing; // reaches from -8192 to +8192 m
    static constexpr float kCoreRadius = 250.0f;  // up to here the map contributes nothing

    // The mountains around (level, begin, height) and those in the middle (level) come from the settings
    Heightmap(uint32_t seed, const WorldSettings& settings);
    // All heights stay 0 and nothing is computed (a map with its own height grid never asks the heightmap)
    Heightmap() : values_((size_t)kCells * kCells) {}

    // Contribution of the map to the terrain height at (x, z) in m (outside the map: edge value)
    float heightAt(float x, float z) const;

    const std::vector<float>& values() const { return values_; } // kCells², row by row (z, then x)

private:
    float formula(float x, float z) const; // the actual height formula (expensive)
    float valleyMassifs(float x, float z) const; // mountains in the valley (0 without)
    // A mountain or a knoll in the valley: center, radius of the foot and height (m)
    struct Massif {
        float x, z, radius, height;
    };
    float at(int ix, int iz) const;

    uint32_t           seed_ = 0;
    float              mountainScale_ = 1;  // factor on the height of the peaks around
    float              foot_ = 1;           // ... and on the high ground they stand on (0..1: 0 = no mountains around)
    float              mountainsFrom_ = 900; // m from the middle
    std::vector<Massif> massifs_;
    std::vector<float> values_;
    // The grid kept on disk between two starts (Heightmap.cpp: checked against the formula before it is taken)
    std::filesystem::path cacheFile(int valleyMountains) const;
    bool loadCache(const std::filesystem::path& file);
    void saveCache(const std::filesystem::path& file) const;
};
