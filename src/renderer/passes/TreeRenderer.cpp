#include "renderer/passes/TreeRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

#include "renderer/Frustum.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "tree.vert.inc"
};
const uint32_t kVertRtSpv[] = {
#include "tree.vert.rt.inc"
};
const uint32_t kVertSmSpv[] = {
#include "tree.vert.sm.inc"
};
const uint32_t kVertCasterSpv[] = {
#include "tree.vert.caster.inc"
};
const uint32_t kShadowFragSpv[] = {
#include "treeshadow.frag.inc"
};
const uint32_t kBarkFragSpv[] = {
#include "bark.frag.inc"
};
const uint32_t kBarkFragRtSpv[] = {
#include "bark.frag.rt.inc"
};
const uint32_t kBarkFragSmSpv[] = {
#include "bark.frag.sm.inc"
};
const uint32_t kLeavesFragSpv[] = {
#include "leaves.frag.inc"
};
const uint32_t kLeavesFragRtSpv[] = {
#include "leaves.frag.rt.inc"
};
const uint32_t kLeavesFragSmSpv[] = {
#include "leaves.frag.sm.inc"
};

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    {.binding = 1, .stride = (uint32_t)sizeof(TreeInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, normal)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, color)},
    {.location = 3, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, position)},
    {.location = 4, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, scale)},
    {.location = 5, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, tilt)},
};

// Teile eines Baums, die getrennt gezeichnet werden
enum Part { kWhole, kUpper, kStumpOnly, kPartCount };
size_t bucketOf(uint32_t model, int lod, Part part) {
    return ((size_t)model * kTreeLodCount + (size_t)lod) * kPartCount + part;
}

} // namespace

void TreeRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target) {
    GraphicsPipelineDesc desc{
        .vertexSpirv = shaderFor(target.shadows, kVertSpv, kVertSmSpv, kVertRtSpv),
        .fragmentSpirv = shaderFor(target.shadows, kBarkFragSpv, kBarkFragSmSpv, kBarkFragRtSpv),
        .layout = sceneLayout,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
    };
    barkPipeline_ = createGraphicsPipeline(device, desc);

    desc.fragmentSpirv = shaderFor(target.shadows, kLeavesFragSpv, kLeavesFragSmSpv, kLeavesFragRtSpv);
    desc.alphaToCoverage = true;
    leafPipeline_ = createGraphicsPipeline(device, desc);
}

void TreeRenderer::createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat) {
    // Rinde ohne Fragment-Shader wäre billiger, aber die Überblendung der Detailstufen (lodKeep) braucht ihn
    GraphicsPipelineDesc desc{
        .vertexSpirv = kVertCasterSpv, // ohne Wind
        .fragmentSpirv = kShadowFragSpv,
        .layout = layout,
        .target = {.depth = depthFormat},
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
    };
    barkShadowPipeline_ = createGraphicsPipeline(device, desc);
    leafShadowPipeline_ = createGraphicsPipeline(device, desc);
}

void TreeRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, barkPipeline_, nullptr);
    vkDestroyPipeline(device, leafPipeline_, nullptr);
    vkDestroyPipeline(device, barkShadowPipeline_, nullptr);
    vkDestroyPipeline(device, leafShadowPipeline_, nullptr);
    barkPipeline_ = leafPipeline_ = barkShadowPipeline_ = leafShadowPipeline_ = VK_NULL_HANDLE;
}

void TreeRenderer::destroy(VkDevice device) {
    destroyMesh(device, mesh_);
    for (DynamicBuffer& b : instanceBuffers_) b.destroy(device);
    destroyPipelines(device);
}

void TreeRenderer::upload(const VulkanContext& ctx, const TreeData& data) {
    vkDeviceWaitIdle(ctx.device());
    destroyMesh(ctx.device(), mesh_);
    mesh_ = uploadMesh(ctx, data.mesh);
    models_ = data.models;
    trees_ = data.trees;
    buckets_.assign(models_.size() * kTreeLodCount * kPartCount, {});
}

void TreeRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Mat4& viewProj,
                          const Vec3& cameraPosition, const TreeMotionTable& motions, TreePass pass,
                          float maxDistance) {
    const bool shadow = pass >= TreePass::Shadow0;
    if (pass == TreePass::Main) drawn_[0] = drawn_[1] = 0;
    if (mesh_.indexCount == 0 || trees_.empty()) return;

    // Sichtbare Bäume einsammeln und nach Modell, Stufe und Teil sortieren
    const Frustum frustum(viewProj);
    for (auto& b : buckets_) b.clear();
    for (size_t i = 0; i < trees_.size(); ++i) {
        const TreePlacement& t = trees_[i];
        const TreeMotion* motion = motions.find(i);
        const TreeModelRanges& m = models_[t.model];
        const Vec3 foot{t.x, t.y, t.z};
        const float scale = t.scale * (motion ? motion->grow : 1.0f);
        const bool tilted = motion && motion->tilt != 0.0f;
        // Gekippt: Kugel um den Fußpunkt, die den Baum in jeder Lage umfasst
        const Vec3 center = tilted ? foot : foot + Vec3{0, m.height * 0.5f * scale, 0};
        const float radius = tilted ? (m.height * 0.5f + m.boundRadius) * scale : m.boundRadius * scale;
        const float dist = length(foot - cameraPosition);
        if (dist - radius > maxDistance) continue;
        if (!frustum.sphereVisible(center, radius)) continue;

        const float share = 1.0f - std::clamp((dist - (kLodDistance - kLodBand * 0.5f)) / kLodBand, 0.0f, 1.0f);
        auto add = [&](Part part, float tilt, float fade) {
            TreeInstance inst{{t.x, t.y, t.z}, t.rotation, scale, t.tint, 0.0f, share * fade,
                              tilt, motion ? motion->tiltYaw : 0.0f, m.cutHeight};
            if (share > 0.0f && fade > 0.0f) buckets_[bucketOf(t.model, 0, part)].push_back(inst);
            if (share < 1.0f && fade > 0.0f) {
                inst.keepFrom = share;
                inst.keepTo = share + (1.0f - share) * fade;
                buckets_[bucketOf(t.model, 1, part)].push_back(inst);
            }
        };
        if (!motion) {
            add(kWhole, 0.0f, 1.0f);
            continue;
        }
        if (motion->crown) add(motion->stump ? kUpper : kWhole, motion->tilt, motion->fade);
        if (motion->stump) add(kStumpOnly, 0.0f, 1.0f);
    }

    instances_.clear();
    for (const auto& b : buckets_) instances_.insert(instances_.end(), b.begin(), b.end());
    if (instances_.empty()) return;
    VkBuffer instanceBuffer =
        instanceBuffers_[(size_t)pass].upload(ctx, frameSlot, std::as_bytes(std::span(instances_)));

    const VkBuffer vertexBuffers[] = {mesh_.vertexBuffer.buffer, instanceBuffer};
    const VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, mesh_.indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);

    // Erst Laub, dann Rinde: Äste hinter Blättern fallen so schon beim Tiefentest weg (vor dem teuren
    // Fragment-Shader mit Schattenstrahl)
    for (int step = 1; step >= 0; --step) { // 1 = Laub, 0 = Rinde
        const bool bark = step == 0;
        VkPipeline pipeline = shadow ? (bark ? barkShadowPipeline_ : leafShadowPipeline_)
                                     : (bark ? barkPipeline_ : leafPipeline_);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        uint32_t first = 0;
        for (size_t i = 0; i < buckets_.size(); ++i) {
            const uint32_t count = (uint32_t)buckets_[i].size();
            const Part part = (Part)(i % kPartCount);
            const int lod = (int)(i / kPartCount % kTreeLodCount);
            const TreeModelRanges& m = models_[i / kPartCount / kTreeLodCount];
            const TreeMeshRange* range = nullptr;
            if (bark) range = part == kWhole ? &m.bark[lod] : part == kUpper ? &m.upper[lod] : &m.stump[lod];
            else if (part != kStumpOnly) range = &m.leaves[lod];
            if (count && range && range->indexCount)
                vkCmdDrawIndexed(cmd, range->indexCount, count, range->firstIndex, range->vertexOffset, first);
            if (bark && part != kStumpOnly && pass == TreePass::Main) drawn_[lod] += (int)count;
            first += count;
        }
    }
}
