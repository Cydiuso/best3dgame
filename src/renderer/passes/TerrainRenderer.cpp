#include "renderer/passes/TerrainRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <span>

#include "renderer/Frustum.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"
#include "world/Heightmap.h"
#include "world/Terrain.h"

namespace {

const uint32_t kVertSpv[] = {
#include "terrain.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "terrain.frag.inc"
};
const uint32_t kFragRtSpv[] = {
#include "terrain.frag.rt.inc"
};
const uint32_t kFragSmSpv[] = {
#include "terrain.frag.sm.inc"
};

constexpr float kWorldHalf = 0.5f * TerrainRenderer::kLeafSize * (float)(1 << (TerrainRenderer::kLevels - 1)); // 8192 m
static_assert(kWorldHalf == Heightmap::kHalfExtent, "the quadtree must cover the heightmap exactly");

int nodesPerSide(int level) { return (int)(kWorldHalf * 2.0f / TerrainRenderer::kLeafSize) >> level; }

// Distance from p to the box lo..hi (0 if inside)
float distanceToBox(const Vec3& p, const Vec3& lo, const Vec3& hi) {
    const float dx = std::max({lo.x - p.x, 0.0f, p.x - hi.x});
    const float dy = std::max({lo.y - p.y, 0.0f, p.y - hi.y});
    const float dz = std::max({lo.z - p.z, 0.0f, p.z - hi.z});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

void TerrainRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    textures_.create(ctx);
    // Set 2 (shaders/terrain.glsl, read only): fine heights, fine ground info, coarse heights, fine and coarse normals,
    // hollows/ridges, trunk feet; plus the ground textures (color + height, normal)
    VkDescriptorSetLayoutBinding bindings[kBuffers + 2];
    for (uint32_t i = 0; i < kBuffers + 2; ++i)
        bindings[i] = {.binding = i,
                       .descriptorType = i < kBuffers ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                                      : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                       .descriptorCount = 1,
                       .stageFlags = i < kBuffers ? (VkShaderStageFlags)(VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                                                  : (VkShaderStageFlags)VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = kBuffers + 2,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBuffers},
                                              {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = 2,
        .pPoolSizes = poolSizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &set_));
    const VkDescriptorImageInfo images[2] = {
        {textures_.sampler(), textures_.albedoView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {textures_.sampler(), textures_.normalView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet writes[2];
    for (uint32_t i = 0; i < 2; ++i)
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = kBuffers + i,
                     .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                     .pImageInfo = &images[i]};
    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
}

void TerrainRenderer::destroy(VkDevice device) {
    destroyPipelines(device);
    textures_.destroy(device);
    for (DynamicBuffer& b : instances_) b.destroy(device);
    dropUpdates(device);
    for (GpuBuffer& b : data_) destroyBuffer(device, b);
    for (GpuBuffer* b : {&patchVertices_, &patchIndices_}) destroyBuffer(device, *b);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    set_ = VK_NULL_HANDLE;
}

void TerrainRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    const VkVertexInputBindingDescription bindings[] = {
        {.binding = 0, .stride = sizeof(float) * 2, .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
        {.binding = 1, .stride = sizeof(Node), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
    };
    const VkVertexInputAttributeDescription attributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = 0},
        {.location = 1, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 0},
    };
    lodRange_ = target.mobile ? kMobileLodRange : kLodRange;
    const int32_t mobileBit = target.mobile ? 2 : 0; // terrain.vert
    GraphicsPipelineDesc desc{
        .vertexSpirv = kVertSpv, // shadows only in the fragment shader
        .fragmentSpirv = shaderFor(target.shadows, kFragSpv, kFragSmSpv, kFragRtSpv),
        .layout = layout,
        .target = target,
        .vertexInput = {bindings, attributes},
        .depthTest = true,
        .depthWrite = true,
        .coarseShading = true,
        .shaderVariant = mobileBit,
    };
    pipeline_ = createGraphicsPipeline(device, desc);
    desc.shaderVariant = mobileBit | 1; // bit 0 = kTerrainZone: valley patch
    valleyPipeline_ = createGraphicsPipeline(device, desc);
}

void TerrainRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    vkDestroyPipeline(device, valleyPipeline_, nullptr);
    pipeline_ = valleyPipeline_ = VK_NULL_HANDLE;
}

void TerrainRenderer::upload(const VulkanContext& ctx, const TerrainData& data) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    dropUpdates(device); // (rows waiting for the old buffers)
    for (GpuBuffer& b : data_) destroyBuffer(device, b);
    for (GpuBuffer* b : {&patchVertices_, &patchIndices_}) destroyBuffer(device, *b);

    // Order = bindings in terrain.glsl
    const std::span<const std::byte> contents[kBuffers] = {
        std::as_bytes(std::span(data.detailHeights)), std::as_bytes(std::span(data.detailInfo)),
        std::as_bytes(std::span(data.coarseHeights)), std::as_bytes(std::span(data.detailNormals)),
        std::as_bytes(std::span(data.coarseNormals)), std::as_bytes(std::span(data.coarseCavity)),
        std::as_bytes(std::span(data.trunkCells))};
    VkDescriptorBufferInfo infos[kBuffers];
    VkWriteDescriptorSet writes[kBuffers];
    for (uint32_t i = 0; i < kBuffers; ++i) {
        data_[i] = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, contents[i]);
        infos[i] = {data_[i].buffer, 0, VK_WHOLE_SIZE};
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = i,
                     .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &infos[i]};
    }
    vkUpdateDescriptorSets(device, kBuffers, writes, 0, nullptr);

    // Grid patch: (kPatch+1)² points with integer coordinates 0..kPatch
    std::vector<float> grid;
    grid.reserve((size_t)(kPatch + 1) * (kPatch + 1) * 2);
    for (int z = 0; z <= kPatch; ++z)
        for (int x = 0; x <= kPatch; ++x) grid.insert(grid.end(), {(float)x, (float)z});
    std::vector<uint32_t> indices;
    for (int z = 0; z < kPatch; ++z)
        for (int x = 0; x < kPatch; ++x) {
            const uint32_t i00 = (uint32_t)(z * (kPatch + 1) + x), i10 = i00 + 1;
            const uint32_t i01 = i00 + (uint32_t)(kPatch + 1), i11 = i01 + 1;
            indices.insert(indices.end(), {i00, i01, i10, i10, i01, i11});
        }
    patchVertices_ = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(grid)));
    patchIndices_ = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, std::as_bytes(std::span(indices)));
    patchIndexCount_ = (uint32_t)indices.size();

    computeMinMax(data, 0, nodesPerSide(0) - 1);
}

// Height min/max per smallest node from both grids (bilinear never lies outside the grid points) for the rows of
// nodes firstRow..lastRow, then combined upwards. 1 m margin for the fine deviations
void TerrainRenderer::computeMinMax(const TerrainData& data, int firstRow, int lastRow) {
    const int leaves = nodesPerSide(0);
    if (minMax_[0].size() != (size_t)leaves * leaves) {
        minMax_[0].assign((size_t)leaves * leaves, {1e9f, -1e9f});
        firstRow = 0;
        lastRow = leaves - 1;
    }
    auto widen = [](Range& r, float h) {
        r.lo = std::min(r.lo, h);
        r.hi = std::max(r.hi, h);
    };
    const int coarse = data.coarseCells;
    const int perLeaf = (int)(kLeafSize / Heightmap::kSpacing);
    const int stride = data.detailStride;
    for (int iz = std::max(firstRow, 0); iz <= std::min(lastRow, leaves - 1); ++iz)
        for (int ix = 0; ix < leaves; ++ix) {
            Range& r = minMax_[0][(size_t)iz * leaves + ix];
            r = {1e9f, -1e9f};
            for (int z = iz * perLeaf; z <= (iz + 1) * perLeaf; ++z)
                for (int x = ix * perLeaf; x <= (ix + 1) * perLeaf; ++x)
                    widen(r, data.coarseHeights[(size_t)std::min(z, coarse - 1) * coarse + std::min(x, coarse - 1)]);
            // If the node lies in the fine grid, its points too
            const float x0 = -kWorldHalf + (float)ix * kLeafSize, z0 = -kWorldHalf + (float)iz * kLeafSize;
            const int dx0 = (int)std::floor((x0 + Terrain::kDetailHalfSize) / Terrain::kDetailSpacing);
            const int dz0 = (int)std::floor((z0 + Terrain::kDetailHalfSize) / Terrain::kDetailSpacing);
            const int span = (int)std::ceil(kLeafSize / Terrain::kDetailSpacing) + 1;
            for (int z = std::max(dz0, 0); z <= std::min(dz0 + span, stride - 1); ++z)
                for (int x = std::max(dx0, 0); x <= std::min(dx0 + span, stride - 1); ++x)
                    widen(r, data.detailHeights[(size_t)z * stride + x]);
            r.lo -= 1.0f;
            r.hi += 1.0f;
        }
    for (int level = 1; level < kLevels; ++level) {
        const int n = nodesPerSide(level), below = nodesPerSide(level - 1);
        minMax_[level].assign((size_t)n * n, {1e9f, -1e9f});
        for (int iz = 0; iz < n; ++iz)
            for (int ix = 0; ix < n; ++ix)
                for (int c = 0; c < 4; ++c) {
                    const Range& child = minMax_[level - 1][(size_t)(iz * 2 + c / 2) * below + ix * 2 + c % 2];
                    Range& r = minMax_[level][(size_t)iz * n + ix];
                    r.lo = std::min(r.lo, child.lo);
                    r.hi = std::max(r.hi, child.hi);
                }
    }
}

// Only the rows that changed (editor: the brush): they are written into the buffers that exist, the height limits
// of the nodes they lie in are computed anew
void TerrainRenderer::recordUpdates(VkDevice device, VkCommandBuffer cmd) {
    // Staging buffers of updates recorded a few frames ago: no frame in flight reads them any more
    for (Retired& r : retired_)
        if (--r.frames <= 0) destroyBuffer(device, r.staging);
    std::erase_if(retired_, [](const Retired& r) { return r.frames <= 0; });
    if (pending_.empty()) return;
    // Whoever read the buffers before (frames already submitted) is done before the copy, this frame sees the new rows
    auto barrier = [&](VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                       VkAccessFlags2 dstAccess) {
        const VkMemoryBarrier2 memory{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = srcStage,
                                      .srcAccessMask = srcAccess, .dstStageMask = dstStage, .dstAccessMask = dstAccess};
        const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &memory};
        vkCmdPipelineBarrier2(cmd, &dep);
    };
    barrier(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (PendingUpdate& pending : pending_) {
        for (const auto& [binding, region] : pending.copies)
            vkCmdCopyBuffer(cmd, pending.staging.buffer, data_[binding].buffer, 1, &region);
        retired_.push_back({pending.staging, 3}); // (two frames in flight, one to spare)
    }
    pending_.clear();
    barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            VK_ACCESS_2_MEMORY_READ_BIT);
}

void TerrainRenderer::dropUpdates(VkDevice device) {
    for (PendingUpdate& pending : pending_) destroyBuffer(device, pending.staging);
    for (Retired& r : retired_) destroyBuffer(device, r.staging);
    pending_.clear();
    retired_.clear();
}

void TerrainRenderer::update(const VulkanContext& ctx, const TerrainData& data, const TerrainRows& rows) {
    if (!data_[0].buffer) return;
    std::vector<BufferUpdate> updates;
    auto rowsOf = [&](uint32_t binding, const auto& values, int side, int first, int last) {
        if (last < first || side <= 0) return;
        const auto bytes = std::as_bytes(std::span(values));
        const size_t per = (size_t)side * sizeof(values[0]);
        updates.push_back({&data_[binding], (VkDeviceSize)first * per, bytes.subspan((size_t)first * per, (size_t)(last - first + 1) * per)});
    };
    // (bindings as in upload)
    rowsOf(0, data.detailHeights, data.detailStride, rows.detailFirst, rows.detailLast);
    rowsOf(1, data.detailInfo, data.detailStride, rows.detailFirst, rows.detailLast);
    rowsOf(3, data.detailNormals, data.detailStride, rows.detailFirst, rows.detailLast);
    rowsOf(2, data.coarseHeights, data.coarseCells, rows.coarseFirst, rows.coarseLast);
    rowsOf(4, data.coarseNormals, data.coarseCells, rows.coarseFirst, rows.coarseLast);
    if (rows.coarseLast >= rows.coarseFirst) { // hollows: four points per uint
        const size_t first = (size_t)rows.coarseFirst * data.coarseCells / 4;
        const size_t last = std::min(((size_t)rows.coarseLast * data.coarseCells + data.coarseCells - 1) / 4, data.coarseCavity.size() - 1);
        const auto bytes = std::as_bytes(std::span(data.coarseCavity));
        updates.push_back({&data_[5], first * 4, bytes.subspan(first * 4, (last - first + 1) * 4)});
    }
    // The rows go into a staging buffer now and into the buffers at the start of the next frame (recordUpdates):
    // waiting for the GPU here would cost as long as the frames in flight take
    VkDeviceSize total = 0;
    for (const BufferUpdate& u : updates) total += u.data.size_bytes();
    if (total > 0) {
        PendingUpdate pending;
        pending.staging = createBuffer(ctx, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* mapped = nullptr;
        VK_CHECK(vkMapMemory(ctx.device(), pending.staging.memory, 0, total, 0, &mapped));
        VkDeviceSize at = 0;
        for (const BufferUpdate& u : updates) {
            memcpy((char*)mapped + at, u.data.data(), u.data.size_bytes());
            pending.copies.push_back({(uint32_t)(u.target - data_), {.srcOffset = at, .dstOffset = u.offset, .size = u.data.size_bytes()}});
            at += u.data.size_bytes();
        }
        vkUnmapMemory(ctx.device(), pending.staging.memory);
        pending_.push_back(std::move(pending));
    }

    // Nodes whose height limits may have changed: those the rows lie in (and their neighbors: points on the edge)
    float z0 = 1e9f, z1 = -1e9f;
    if (rows.detailLast >= rows.detailFirst) {
        z0 = std::min(z0, -Terrain::kDetailHalfSize + (float)rows.detailFirst * Terrain::kDetailSpacing);
        z1 = std::max(z1, -Terrain::kDetailHalfSize + (float)rows.detailLast * Terrain::kDetailSpacing);
    }
    if (rows.coarseLast >= rows.coarseFirst) {
        z0 = std::min(z0, -kWorldHalf + (float)rows.coarseFirst * Heightmap::kSpacing);
        z1 = std::max(z1, -kWorldHalf + (float)rows.coarseLast * Heightmap::kSpacing);
    }
    if (z1 >= z0)
        computeMinMax(data, (int)std::floor((z0 + kWorldHalf) / kLeafSize) - 1, (int)std::floor((z1 + kWorldHalf) / kLeafSize) + 1);
}

TerrainRenderer::Range TerrainRenderer::minMax(int level, int ix, int iz) const {
    return minMax_[level][(size_t)iz * nodesPerSide(level) + ix];
}

// CDLOD selection. Returns false if the node is too far for its level (then the level above draws it).
void TerrainRenderer::select(int level, int ix, int iz, const Vec3& camera, const Frustum* frustum, float maxDistance) {
    const float size = kLeafSize * (float)(1 << level);
    const Range r = minMax(level, ix, iz);
    const Vec3 lo{-kWorldHalf + (float)ix * size, r.lo, -kWorldHalf + (float)iz * size};
    const Vec3 hi{lo.x + size, r.hi, lo.z + size};
    const float dist = distanceToBox(camera, lo, hi);
    if (dist > maxDistance) return;
    if (frustum && !frustum->boxVisible(lo, hi)) return;

    // If the node lies completely outside the range of the finer level, it is drawn in this one. Otherwise its four
    // children – each in the finer level, even if it already lies outside itself: it is then fully "morphed" onto the
    // grid of this level and matches the neighbor.
    if (level == 0 || dist > rangeOf(level - 1)) {
        (r.hi <= kValleyTop ? valleyNodes_ : nodes_).push_back({lo.x, lo.z, size, (float)level});
        return;
    }
    for (int c = 0; c < 4; ++c) select(level - 1, ix * 2 + c % 2, iz * 2 + c / 2, camera, frustum, maxDistance);
}

void TerrainRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, VkPipelineLayout layout, int frameSlot,
                             TerrainPass pass, const Vec3& camera, const Frustum* frustum, float maxDistance) {
    if (!patchIndexCount_) return;
    nodes_.clear();
    valleyNodes_.clear();
    select(kLevels - 1, 0, 0, camera, frustum, maxDistance);
    // One buffer for both groups: first the valley patches, then those with mountains
    const uint32_t valleyCount = (uint32_t)valleyNodes_.size();
    nodes_.insert(nodes_.begin(), valleyNodes_.begin(), valleyNodes_.end());
    if (pass == TerrainPass::Main) lastNodes_ = (int)nodes_.size();
    if (nodes_.empty()) return;

    VkBuffer instanceBuffer = instances_[(size_t)pass].upload(ctx, frameSlot, std::as_bytes(std::span(nodes_)));
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &set_, 0, nullptr);
    const VkBuffer buffers[] = {patchVertices_.buffer, instanceBuffer};
    const VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, patchIndices_.buffer, 0, VK_INDEX_TYPE_UINT32);
    if (valleyCount > 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, valleyPipeline_);
        vkCmdDrawIndexed(cmd, patchIndexCount_, valleyCount, 0, 0, 0);
    }
    if (nodes_.size() > valleyCount) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
        vkCmdDrawIndexed(cmd, patchIndexCount_, (uint32_t)nodes_.size() - valleyCount, 0, 0, valleyCount);
    }
}

float TerrainRenderer::maxHeight() const {
    float top = 0.0f;
    for (const Range& r : minMax_.back()) top = std::max(top, r.hi);
    return top;
}
