#pragma once

#include <span>

#include "renderer/ModelData.h"

// Meshes for one upload. Untouched models point straight at the source. Only models
// with rigid motion need to be split, and their CPU copies live just until upload.
struct ModelDraw {
    const ModelData* mesh;
    int gridSource = -1; // GPU slot whose material this grid variant shares
};
struct ModelUpload {
    size_t first;
    std::vector<ModelDraw> draws;
    std::vector<std::unique_ptr<ModelData>> pieces;
};

class ModelMotion {
public:
    // A logical ModelId can cover several consecutive GPU slots. A partial upload
    // replaces only the suffix, including any moving pieces of the replaced models.
    ModelUpload prepare(std::span<const ModelData> models, size_t first);
    ModelId slot(ModelId id) const {
        return (size_t)id < offsets_.size() - 1 ? (ModelId)offsets_[(size_t)id] : (ModelId)UINT32_MAX;
    }

    // Returned span remains valid until the next call. Main, reflected and shadow
    // passes use the same transforms. The selection mask uses the same clock.
    std::span<const ModelInstance> place(std::span<const ModelInstance> instances, float seconds,
                                         const Vec3* skyCamera = nullptr);

private:
    std::vector<size_t> offsets_{0};
    std::vector<ModelSpin> groups_;
    std::vector<ModelInstance> placed_;
    bool animated_ = false;
};
