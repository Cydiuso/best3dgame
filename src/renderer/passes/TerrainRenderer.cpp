#include "renderer/passes/TerrainRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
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
static_assert(kWorldHalf == Heightmap::kHalfExtent, "Quadtree muss die Heightmap genau abdecken");

int nodesPerSide(int level) { return (int)(kWorldHalf * 2.0f / TerrainRenderer::kLeafSize) >> level; }

// Abstand von p zum Quader lo..hi (0, wenn innen)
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
    // Set 2 (shaders/terrain.glsl, nur gelesen): feine Höhen, feine Bodeninfos, grobe Höhen, feine und grobe Normalen,
    // Mulden/Grate, Stammfüße; dazu die Bodentexturen (Farbe + Höhe, Normale)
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
        .vertexSpirv = kVertSpv, // Schatten erst im Fragment-Shader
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
    desc.shaderVariant = mobileBit | 1; // Bit 0 = kTerrainZone: Talstück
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
    for (GpuBuffer& b : data_) destroyBuffer(device, b);
    for (GpuBuffer* b : {&patchVertices_, &patchIndices_}) destroyBuffer(device, *b);

    // Reihenfolge = Bindings in terrain.glsl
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

    // Gitterstück: (kPatch+1)² Punkte mit ganzzahligen Koordinaten 0..kPatch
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

    // Höhe min/max je kleinstem Knoten aus beiden Gittern (bilinear liegt nie außerhalb der Gitterpunkte), dann
    // nach oben zusammenfassen. 1 m Rand für die feinen Abweichungen.
    const int leaves = nodesPerSide(0);
    minMax_[0].assign((size_t)leaves * leaves, {1e9f, -1e9f});
    auto widen = [](Range& r, float h) {
        r.lo = std::min(r.lo, h);
        r.hi = std::max(r.hi, h);
    };
    const int coarse = data.coarseCells;
    const int perLeaf = (int)(kLeafSize / Heightmap::kSpacing);
    const int stride = data.detailStride;
    for (int iz = 0; iz < leaves; ++iz)
        for (int ix = 0; ix < leaves; ++ix) {
            Range& r = minMax_[0][(size_t)iz * leaves + ix];
            for (int z = iz * perLeaf; z <= (iz + 1) * perLeaf; ++z)
                for (int x = ix * perLeaf; x <= (ix + 1) * perLeaf; ++x)
                    widen(r, data.coarseHeights[(size_t)std::min(z, coarse - 1) * coarse + std::min(x, coarse - 1)]);
            // Liegt der Knoten im feinen Gitter, auch dessen Punkte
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

TerrainRenderer::Range TerrainRenderer::minMax(int level, int ix, int iz) const {
    return minMax_[level][(size_t)iz * nodesPerSide(level) + ix];
}

// CDLOD-Auswahl. Liefert false, wenn der Knoten zu weit für seine Stufe ist (dann zeichnet ihn die Stufe darüber).
void TerrainRenderer::select(int level, int ix, int iz, const Vec3& camera, const Frustum* frustum, float maxDistance) {
    const float size = kLeafSize * (float)(1 << level);
    const Range r = minMax(level, ix, iz);
    const Vec3 lo{-kWorldHalf + (float)ix * size, r.lo, -kWorldHalf + (float)iz * size};
    const Vec3 hi{lo.x + size, r.hi, lo.z + size};
    const float dist = distanceToBox(camera, lo, hi);
    if (dist > maxDistance) return;
    if (frustum && !frustum->boxVisible(lo, hi)) return;

    // Liegt der Knoten ganz außerhalb des Bereichs der feineren Stufe, wird er in dieser gezeichnet. Sonst seine
    // vier Kinder – jedes in der feineren Stufe, auch wenn es selbst schon außerhalb liegt: es ist dann ganz auf
    // das Raster dieser Stufe "gemorpht" und passt zum Nachbarn.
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
    // Ein Puffer für beide Gruppen: erst die Talstücke, dann die mit Bergen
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
