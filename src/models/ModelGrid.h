#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <string>
#include <vector>

#include "math/Math.h"

using CellCounts = std::array<int, 3>;

// Optional mesh node extras.b3dSpin, expressed in model space after import.
struct ModelSpin {
    Vec3 pivot, axis;
    float rpm = 0;
};

// Scene data, also available on the server without reading meshes. Y starts at the foot, X and Z are centred.
struct ModelGrid {
    CellCounts cells{};
    float pitch = 0;
    Vec3 size() const { return Vec3{(float)cells[0], (float)cells[1], (float)cells[2]} * pitch; }
};

// Optional glTF extras.b3dLight. Local light position in metres and defaults for new placements.
struct ModelLight {
    std::array<float, 3> offset{};
    float reach = 0;
    uint32_t color = 0xFFA850;
    float lensIntensity = 1; // HDR multiplier for the visible lens, independent of the light radius
    bool operator==(const ModelLight&) const = default;
};

struct ModelSpec {
    std::string file;
    CellCounts cells{};
    ModelLight light;
    bool operator==(const ModelSpec&) const = default;
    // Unconfigured instances use the first mesh of the file (its authored size).
    bool matches(const std::string& name, CellCounts requested) const {
        return file == name && (requested == CellCounts{} || cells == requested);
    }
};

// Optional glTF extras.b3dGrid. Each consecutive range owns its vertices and indices. A nonnegative
// slot follows one cell, -1/-2 follow the low/high edge, -3 stays put, -4 stretches across that axis.
struct GridLayout {
    struct Range {
        size_t vertexEnd, indexEnd;
        CellCounts slot;
    };
    ModelGrid original;
    CellCounts begin{}, end{}, minimum{}, maximum{};
    std::vector<Range> ranges;
};
