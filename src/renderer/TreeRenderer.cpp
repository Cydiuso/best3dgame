#include "renderer/TreeRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

#include "renderer/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "tree.vert.inc"
};
const uint32_t kVertRtSpv[] = {
#include "tree.vert.rt.inc"
};
const uint32_t kBarkFragSpv[] = {
#include "bark.frag.inc"
};
const uint32_t kBarkFragRtSpv[] = {
#include "bark.frag.rt.inc"
};
const uint32_t kLeavesFragSpv[] = {
#include "leaves.frag.inc"
};
const uint32_t kLeavesFragRtSpv[] = {
#include "leaves.frag.rt.inc"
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

// Ebenen des Sichtkegels aus viewProj (Vulkan-Clipspace: -w..w in x/y, 0..w in z); Normalen zeigen nach innen
struct Frustum {
    float planes[6][4];

    explicit Frustum(const Mat4& m) {
        auto row = [&](int r, float out[4]) {
            for (int c = 0; c < 4; ++c) out[c] = m.m[c * 4 + r];
        };
        float r0[4], r1[4], r2[4], r3[4];
        row(0, r0);
        row(1, r1);
        row(2, r2);
        row(3, r3);
        for (int c = 0; c < 4; ++c) {
            planes[0][c] = r3[c] + r0[c];
            planes[1][c] = r3[c] - r0[c];
            planes[2][c] = r3[c] + r1[c];
            planes[3][c] = r3[c] - r1[c];
            planes[4][c] = r2[c];
            planes[5][c] = r3[c] - r2[c];
        }
        for (auto& p : planes) {
            float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            for (float& v : p) v /= len;
        }
    }

    bool sphereVisible(const Vec3& c, float radius) const {
        for (const auto& p : planes)
            if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] < -radius) return false;
        return true;
    }
};

} // namespace

void TreeRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target) {
    GraphicsPipelineDesc desc{
        .vertexSpirv = target.rayShadows ? std::span<const uint32_t>(kVertRtSpv) : kVertSpv,
        .fragmentSpirv = target.rayShadows ? std::span<const uint32_t>(kBarkFragRtSpv) : kBarkFragSpv,
        .layout = sceneLayout,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
    };
    barkPipeline_ = createGraphicsPipeline(device, desc);

    desc.fragmentSpirv = target.rayShadows ? std::span<const uint32_t>(kLeavesFragRtSpv) : kLeavesFragSpv;
    desc.alphaToCoverage = true;
    leafPipeline_ = createGraphicsPipeline(device, desc);
}

void TreeRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, barkPipeline_, nullptr);
    vkDestroyPipeline(device, leafPipeline_, nullptr);
    barkPipeline_ = leafPipeline_ = VK_NULL_HANDLE;
}

void TreeRenderer::destroy(VkDevice device) {
    destroyMesh(device, mesh_);
    instanceBuffer_.destroy(device);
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
                          const Vec3& cameraPosition, const TreeMotionTable& motions) {
    drawn_[0] = drawn_[1] = 0;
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
        if (dist - radius > kMaxDistance) continue;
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
    VkBuffer instanceBuffer = instanceBuffer_.upload(ctx, frameSlot, std::as_bytes(std::span(instances_)));

    const VkBuffer vertexBuffers[] = {mesh_.vertexBuffer.buffer, instanceBuffer};
    const VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, mesh_.indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);

    // Erst Laub, dann Rinde: Äste hinter Blättern fallen so schon beim Tiefentest weg (vor dem teuren
    // Fragment-Shader mit Schattenstrahl)
    for (int pass = 1; pass >= 0; --pass) {
        const bool bark = pass == 0;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bark ? barkPipeline_ : leafPipeline_);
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
            if (bark && part != kStumpOnly) drawn_[lod] += (int)count;
            first += count;
        }
    }
}
