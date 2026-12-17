#include "renderer/passes/ModelRenderer.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>

#include "core/Log.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kModelVertSpv[] = {
#include "model.vert.inc"
};
const uint32_t kModelFragSpv[] = {
#include "model.frag.inc"
};
const uint32_t kModelFragRtSpv[] = {
#include "model.frag.rt.inc"
};
const uint32_t kModelFragSmSpv[] = {
#include "model.frag.sm.inc"
};

constexpr uint32_t kMaxModels = 64; // models
constexpr uint32_t kMaxParts = 64;  // parts of all models together = descriptor sets in the pool

// Instance for model.vert (binding 1, per instance)
struct GpuModelInstance {
    float placement[4]; // xyz foot point (m), w unused
    float tint[4];      // rgb color (linear), a size
    float turn[4];      // rotation as a quaternion (modelRotation)
};
GpuModelInstance gpuInstance(const ModelInstance& inst) {
    const Quat q = modelRotation(inst);
    return {{inst.position.x, inst.position.y, inst.position.z, 0.0f},
            {inst.tint.x, inst.tint.y, inst.tint.z, inst.scale},
            {q.x, q.y, q.z, q.w}};
}

VertexInputDesc modelVertexInput() {
    static const VkVertexInputBindingDescription bindings[] = {
        {.binding = 0, .stride = (uint32_t)sizeof(ModelVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
        {.binding = 1, .stride = (uint32_t)sizeof(GpuModelInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
    };
    static const VkVertexInputAttributeDescription attributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(ModelVertex, position)},
        {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(ModelVertex, normal)},
        {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(ModelVertex, color)},
        {.location = 3, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(ModelVertex, u)},
        {.location = 4, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(GpuModelInstance, placement)},
        {.location = 5, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(GpuModelInstance, tint)},
        {.location = 6, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(ModelVertex, tangent)},
        {.location = 7, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(GpuModelInstance, turn)},
        {.location = 8, .binding = 0, .format = VK_FORMAT_R32_SFLOAT, .offset = (uint32_t)offsetof(ModelVertex, parallaxScale)},
    };
    return {bindings, attributes};
}

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, uint32_t mip,
                  uint32_t mipCount, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                  VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 b{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage,
        .srcAccessMask = srcAccess,
        .dstStageMask = dstStage,
        .dstAccessMask = dstAccess,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, mipCount, 0, 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                               .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace

void ModelRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    VkDescriptorSetLayoutBinding bindings[kTextures];
    for (uint32_t i = 0; i < kTextures; ++i)
        bindings[i] = {
            .binding = i,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = kTextures,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxParts * kTextures};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kMaxParts,
        .poolSizeCount = 1,
        .pPoolSizes = &size,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const float anisotropy = ctx.maxAnisotropy();
    const VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .anisotropyEnable = anisotropy > 1.0f ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = anisotropy,
        .maxLod = VK_LOD_CLAMP_NONE,
    };
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_));
}

void ModelRenderer::destroy(VkDevice device) {
    destroyModels(device);
    instances_.destroy(device);
    destroyPipelines(device);
    vkDestroySampler(device, sampler_, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
}

void ModelRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kModelVertSpv,
        .fragmentSpirv = shaderFor(target.shadows, kModelFragSpv, kModelFragSmSpv, kModelFragRtSpv),
        .layout = layout,
        .target = target,
        .vertexInput = modelVertexInput(),
        .depthTest = true,
        .depthWrite = true,
    });
}

void ModelRenderer::createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat, bool depthClamp) {
    shadowPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kModelVertSpv, // depth only: no fragment shader
        .layout = layout,
        .target = {.depth = depthFormat},
        .vertexInput = modelVertexInput(),
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f, // like the figures (WorldRenderer)
        .depthBiasSlope = 2.0f,
        .depthClamp = depthClamp,
    });
}

void ModelRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    vkDestroyPipeline(device, shadowPipeline_, nullptr);
    pipeline_ = shadowPipeline_ = VK_NULL_HANDLE;
}

void ModelRenderer::destroyModels(VkDevice device, size_t first) {
    for (size_t i = first; i < models_.size(); ++i) {
        GpuModel& m = models_[i];
        destroyBuffer(device, m.vertices);
        destroyBuffer(device, m.indices);
        for (GpuPart& part : m.parts)
            for (GpuTexture& t : part.textures) {
                vkDestroyImageView(device, t.view, nullptr);
                vkDestroyImage(device, t.image, nullptr);
                vkFreeMemory(device, t.memory, nullptr);
            }
    }
    models_.resize(std::min(first, models_.size()));
    if (pool_) vkResetDescriptorPool(device, pool_, 0); // frees all sets
    for (GpuModel& m : models_) // recreate those of the remaining models (their textures still stand)
        for (GpuPart& part : m.parts)
            part.set = part.sharedMaterial < 0 ? createSet(device, part.textures)
                                               : models_[(size_t)part.sharedMaterial].parts.front().set;
}

void ModelRenderer::upload(const VulkanContext& ctx, std::span<const ModelData> models, size_t first) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    destroyModels(device, first);
    first = models_.size(); // fewer than first present: right behind them
    uint32_t partsLeft = kMaxParts;
    for (const GpuModel& kept : models_) partsLeft -= std::min(partsLeft, (uint32_t)kept.parts.size());
    models_.resize(std::min<size_t>(first + models.size(), kMaxModels));
    for (size_t i = first; i < models_.size(); ++i) {
        const ModelData& data = models[i - first];
        GpuModel& m = models_[i];
        if (data.empty()) continue;
        if (data.sharedMaterial >= 0) {
            const size_t source = (size_t)ModelId::Count + (size_t)data.sharedMaterial;
            if (source >= i || models_[source].parts.empty()) continue;
        }
        if (data.parts.size() > partsLeft) {
            logInfo("Models: more than {} parts in total - model {} is not drawn", kMaxParts, i);
            continue;
        }
        partsLeft -= (uint32_t)data.parts.size();
        m.vertices = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(data.vertices)));
        m.indices = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, std::as_bytes(std::span(data.indices)));
        m.indexCount = (uint32_t)data.indices.size();
        m.center = data.center;
        m.radius = data.radius;
        m.parts.resize(data.parts.size());
        for (size_t p = 0; p < data.parts.size(); ++p) {
            const ModelPart& source = data.parts[p];
            GpuPart& part = m.parts[p];
            part.firstIndex = source.firstIndex;
            part.indexCount = source.indexCount;
            if (data.sharedMaterial >= 0) {
                part.sharedMaterial = (int)ModelId::Count + data.sharedMaterial;
                part.set = models_[(size_t)part.sharedMaterial].parts.front().set;
                continue;
            }
            // Base color sRGB (read linearly), normals and ORM are numbers, not colors: UNORM.
            // Fallback without an image: white, flat normal (0, 0, 1), no occlusion / fully rough / no metal
            static const uint8_t kWhite[4] = {255, 255, 255, 255}, kFlat[4] = {128, 128, 255, 255},
                                 kOrm[4] = {255, 255, 0, 255};
            part.textures[0] = createTexture(ctx, source.baseColor, VK_FORMAT_R8G8B8A8_SRGB, kWhite);
            part.textures[1] = createTexture(ctx, source.normal, VK_FORMAT_R8G8B8A8_UNORM, kFlat);
            part.textures[2] = createTexture(ctx, source.orm, VK_FORMAT_R8G8B8A8_UNORM, kOrm);
            part.set = createSet(device, part.textures);
        }
    }
}

VkDescriptorSet ModelRenderer::createSet(VkDevice device, const GpuTexture (&textures)[kTextures]) {
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    VkDescriptorSet set = VK_NULL_HANDLE;
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &set));
    VkDescriptorImageInfo imageInfos[kTextures];
    VkWriteDescriptorSet writes[kTextures];
    for (uint32_t t = 0; t < kTextures; ++t) {
        imageInfos[t] = {
            .sampler = sampler_,
            .imageView = textures[t].view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        writes[t] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set,
            .dstBinding = t,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &imageInfos[t],
        };
    }
    vkUpdateDescriptorSets(device, kTextures, writes, 0, nullptr);
    return set;
}

// Mipmaps: every level half the size, filtered on the GPU
ModelRenderer::GpuTexture ModelRenderer::createTexture(const VulkanContext& ctx, const ModelTexture& data,
                                                       VkFormat format, const uint8_t (&fallback)[4]) {
    VkDevice device = ctx.device();
    GpuTexture texture;
    const bool hasTexture = !data.empty();
    const uint32_t width = hasTexture ? (uint32_t)data.width : 1u;
    const uint32_t height = hasTexture ? (uint32_t)data.height : 1u;
    const std::span<const uint8_t> pixels = hasTexture ? std::span<const uint8_t>(data.pixels) : std::span(fallback);
    const uint32_t mips = (uint32_t)std::bit_width(std::max(width, height));

    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {width, height, 1},
        .mipLevels = mips,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &info, nullptr, &texture.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, texture.image, &req);
    const VkMemoryAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &alloc, nullptr, &texture.memory));
    VK_CHECK(vkBindImageMemory(device, texture.image, texture.memory, 0));
    const VkImageViewCreateInfo view{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = texture.image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1},
    };
    VK_CHECK(vkCreateImageView(device, &view, nullptr, &texture.view));

    GpuBuffer staging = createBuffer(ctx, pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    memcpy(mapped, pixels.data(), pixels.size());
    vkUnmapMemory(device, staging.memory);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, texture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, mips,
                     VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkBufferImageCopy copy{
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {width, height, 1},
        };
        vkCmdCopyBufferToImage(cmd, staging.buffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        // Mipmaps: every level from the previous one (linear filtering; with sRGB the GPU computes linearly)
        for (uint32_t mip = 1; mip < mips; ++mip) {
            imageBarrier(cmd, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         mip - 1, 1, VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            const int32_t sw = (int32_t)std::max(width >> (mip - 1), 1u), sh = (int32_t)std::max(height >> (mip - 1), 1u);
            const int32_t dw = (int32_t)std::max(width >> mip, 1u), dh = (int32_t)std::max(height >> mip, 1u);
            const VkImageBlit blit{
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, 1},
                .srcOffsets = {{0, 0, 0}, {sw, sh, 1}},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1},
                .dstOffsets = {{0, 0, 0}, {dw, dh, 1}},
            };
            vkCmdBlitImage(cmd, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, texture.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        }
        // All levels except the last now lie as a source, the last still as a target
        if (mips > 1)
            imageBarrier(cmd, texture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         0, mips - 1, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        imageBarrier(cmd, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     mips - 1, 1, VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    destroyBuffer(device, staging);
    return texture;
}

void ModelRenderer::prepare(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                            const Frustum& frustum, const Vec3& camera) {
    // Contiguous per model: first those in the picture, then the rest within reach (they still cast shadows)
    std::vector<GpuModelInstance> gpu;
    for (size_t id = 0; id < models_.size(); ++id) {
        GpuModel& m = models_[id];
        m.firstInstance = (uint32_t)gpu.size();
        m.visibleCount = m.instanceCount = m.skyCount = 0;
        if (m.indexCount == 0) continue;
        // Sky instances form a prefix excluded from the shadow draw.
        for (const ModelInstance& inst : instances) {
            if ((size_t)inst.model != id || !inst.sky) continue;
            ModelInstance sky = inst;
            sky.position = camera;
            gpu.push_back(gpuInstance(sky));
            ++m.skyCount;
        }
        m.visibleCount = m.skyCount;
        std::vector<GpuModelInstance> hidden;
        for (const ModelInstance& inst : instances) {
            if ((size_t)inst.model != id || inst.sky) continue;
            // Sphere around the rotated model: rotate the center along (as in model.vert)
            const Vec3 center = inst.position + rotate(modelRotation(inst), m.center) * inst.scale;
            if (length(center - camera) > kMaxDistance + m.radius * inst.scale) continue;
            const GpuModelInstance g = gpuInstance(inst);
            if (frustum.sphereVisible(center, m.radius * inst.scale)) {
                gpu.push_back(g);
                ++m.visibleCount;
            } else {
                hidden.push_back(g);
            }
        }
        gpu.insert(gpu.end(), hidden.begin(), hidden.end());
        m.instanceCount = m.visibleCount + (uint32_t)hidden.size();
    }
    instanceBuffer_ = gpu.empty() ? VK_NULL_HANDLE : instances_.upload(ctx, frameSlot, std::as_bytes(std::span(gpu)));
}

void ModelRenderer::bindBuffers(VkCommandBuffer cmd, const GpuModel& model) const {
    const VkBuffer buffers[2] = {model.vertices.buffer, instanceBuffer_};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, model.indices.buffer, 0, VK_INDEX_TYPE_UINT32);
}

void ModelRenderer::record(VkCommandBuffer cmd, VkPipelineLayout layout, bool visibleOnly) const {
    if (!instanceBuffer_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    for (const GpuModel& m : models_) {
        const uint32_t count = visibleOnly ? m.visibleCount : m.instanceCount;
        if (count == 0) continue;
        bindBuffers(cmd, m);
        for (const GpuPart& part : m.parts) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &part.set, 0, nullptr);
            vkCmdDrawIndexed(cmd, part.indexCount, count, part.firstIndex, 0, m.firstInstance);
        }
    }
}

void ModelRenderer::recordShadow(VkCommandBuffer cmd) const {
    if (!instanceBuffer_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
    for (const GpuModel& m : models_) {
        if (m.instanceCount == m.skyCount) continue;
        bindBuffers(cmd, m);
        vkCmdDrawIndexed(cmd, m.indexCount, m.instanceCount - m.skyCount, 0, 0, m.firstInstance + m.skyCount); // depth needs no textures
    }
}

void ModelRenderer::prepareOutline(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances) {
    outlineBuffer_ = VK_NULL_HANDLE;
    outlineRanges_.assign(models_.size(), {});
    if (instances.empty()) return;
    std::vector<GpuModelInstance> gpu; // contiguous per model, like prepare
    for (size_t id = 0; id < models_.size(); ++id) {
        outlineRanges_[id].first = (uint32_t)gpu.size();
        if (models_[id].indexCount == 0) continue;
        for (const ModelInstance& inst : instances)
            if ((size_t)inst.model == id)
                gpu.push_back(gpuInstance(inst));
        outlineRanges_[id].count = (uint32_t)gpu.size() - outlineRanges_[id].first;
    }
    if (!gpu.empty()) outlineBuffer_ = outlineInstances_.upload(ctx, frameSlot, std::as_bytes(std::span(gpu)));
}

void ModelRenderer::recordOutline(VkCommandBuffer cmd) const {
    if (!outlineBuffer_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
    for (size_t id = 0; id < models_.size() && id < outlineRanges_.size(); ++id) {
        const OutlineRange& range = outlineRanges_[id];
        if (range.count == 0) continue;
        const VkBuffer buffers[2] = {models_[id].vertices.buffer, outlineBuffer_};
        const VkDeviceSize offsets[2] = {0, 0};
        vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
        vkCmdBindIndexBuffer(cmd, models_[id].indices.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, models_[id].indexCount, range.count, 0, 0, range.first);
    }
}
