#pragma once

#include <cstdint>
#include <span>

#include "math/Math.h"
#include "renderer/ModelData.h"

// Objects that get an outline in the picture (editor: what is selected). The renderer draws them once more as a mask
// from the camera (passes/OutlineRenderer.h) and lays the contour over the finished image – also where something
// stands in front of them, so a selection is never lost behind a tree.
struct OutlineData {
    struct Range { // triangles of FrameData::dynamicObjects
        uint32_t firstIndex = 0, indexCount = 0;
    };
    std::span<const uint32_t>      trees;      // numbers of trees as uploaded (Renderer::uploadTrees)
    std::span<const Range>         meshRanges;
    std::span<const ModelInstance> models;     // models from files, placed as in FrameData::models
    std::span<const Range>         surfaceRanges; // triangles of FrameData::surfaces
    Vec3  color{1.0f, 0.36f, 0.03f};           // linear
    float width = 2.5f;                        // pixels of the window

    bool empty() const { return trees.empty() && meshRanges.empty() && models.empty() && surfaceRanges.empty(); }
};
