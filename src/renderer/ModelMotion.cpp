#include "renderer/ModelMotion.h"

#include "core/Log.h"

namespace {
// Keep the budget for files even if one of them contains many independently moving nodes.
constexpr size_t kMaxModels = 256;
constexpr size_t kMaxMovingNodes = 256;
}

void ModelData::appendNode(const ModelData& src, const Node& node, Vec3 origin) {
    ModelPart material = src.parts[node.part];
    material.firstIndex = (uint32_t)indices.size();
    material.indexCount = (uint32_t)node.indices;
    parts.push_back(std::move(material));
    const auto base = (uint32_t)vertices.size();
    for (size_t i = 0; i < node.vertices; ++i) {
        ModelVertex v = src.vertices[node.vertex + i];
        v.position = v.position - origin;
        radius = std::max(radius, length(v.position - center));
        vertices.push_back(v);
    }
    for (size_t i = 0; i < node.indices; ++i)
        indices.push_back(base + (src.indices[node.index + i] - (uint32_t)node.vertex));
}

ModelUpload ModelMotion::prepare(std::span<const ModelData> models, size_t first) {
    first = std::min(first, offsets_.size() - 1);
    offsets_.resize(first + 1);
    groups_.resize(offsets_.back());
    ModelUpload upload{.first = offsets_.back()};
    if (models.size() > kMaxModels - first) {
        logInfo("Models: more than {} - the last {} are not drawn", kMaxModels, models.size() + first - kMaxModels);
        models = models.first(kMaxModels - first);
    }
    size_t moving = std::ranges::count_if(groups_, [](const ModelSpin& spin) { return spin.rpm != 0; });
    for (const auto& model : models) {
        const bool overBudget = model.spins.size() > kMaxMovingNodes - moving;
        if (model.empty() || model.spins.empty() || overBudget) {
            if (overBudget) logInfo("Models: more than {} rotating nodes, keeping model still", kMaxMovingNodes);
            int source = -1;
            if (model.gridOf >= 0) source = (int)slot((ModelId)((size_t)ModelId::Count + (size_t)model.gridOf));
            upload.draws.push_back({&model, source});
            groups_.push_back({});
        } else {
            // Group by node transform independently of material, keeping opaque primitives first.
            std::vector<std::unique_ptr<ModelData>> pieces(1 + model.spins.size());
            for (const auto& node : model.nodes) {
                if (!node.indices) continue;
                auto& piece = pieces[node.spin];
                if (!piece) {
                    piece = std::make_unique<ModelData>();
                    if (!node.spin) piece->center = model.center;
                }
                piece->appendNode(model, node, node.spin ? node.pivot : Vec3{});
            }
            for (size_t i = 0; i < pieces.size(); ++i) {
                if (!pieces[i]) continue;
                groups_.push_back(i ? model.spins[i - 1] : ModelSpin{});
                moving += i != 0;
                upload.draws.push_back({pieces[i].get()});
                upload.pieces.push_back(std::move(pieces[i]));
            }
        }
        offsets_.push_back(groups_.size());
    }
    animated_ = moving > 0;
    return upload;
}

std::span<const ModelInstance> ModelMotion::place(std::span<const ModelInstance> instances, float seconds,
                                                   const Vec3* skyCamera) {
    if (!animated_ && !skyCamera) return instances;
    placed_.clear();
    for (const ModelInstance& parent : instances) {
        const size_t id = (size_t)parent.model;
        if (id >= offsets_.size() - 1) continue;
        for (size_t i = offsets_[id]; i < offsets_[id + 1]; ++i) {
            auto& inst = placed_.emplace_back(parent);
            inst.model = (ModelId)i;
            if (inst.sky && skyCamera) inst.position = *skyCamera;
            const auto& spin = groups_[i];
            if (spin.rpm == 0) continue;
            const double turns = std::remainder((double)seconds * spin.rpm / 60.0, 1.0);
            inst.position = inst.position + rotate(modelRotation(parent), spin.pivot * parent.scale);
            inst.turn = parent.turn * quatFromAxisAngle(spin.axis, (float)turns * (2 * kPi));
        }
    }
    return placed_;
}
