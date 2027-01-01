#include "renderer/passes/ModelRenderer.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>

#include "core/Log.h"
#include "renderer/Camera.h"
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

// Descriptor sets in the pool: combinations of three images that parts and materials show (parts with the same three
// share one - a hall of twelve steel parts without images takes a single set)
constexpr uint32_t kMaxMaterials = 256;
// One pixel for a part without that image: white, a flat normal (0, 0, 1) with the height of the surface, no
// occlusion / fully rough / no metal
constexpr uint8_t kStandardPixels[3][4] = {{255, 255, 255, 255}, {128, 128, 255, 255}, {255, 255, 0, 255}};
// Base color sRGB (read linearly), normals and ORM are numbers, not colors: UNORM
constexpr VkFormat kFormats[3] = {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};

// Instance for model.vert (binding 1, per instance)
struct GpuModelInstance {
    float placement[4]; // xyz foot point (m), w base alpha or -1 for opaque draws
    float tint[4];      // rgb color (linear), a size
    float turn[4];      // rotation as a quaternion (modelRotation)
};
GpuModelInstance gpuInstance(const ModelInstance& inst) {
    const Quat q = modelRotation(inst);
    return {{inst.position.x, inst.position.y, inst.position.z, -1.0f},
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
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxMaterials * kTextures};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, // (a set goes when its last user does)
        .maxSets = kMaxMaterials,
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
    for (int t = 0; t < kTextures; ++t) standard_[t] = createTexture(ctx, 1, 1, kStandardPixels[t], kFormats[t]);
}

void ModelRenderer::destroy(VkDevice device) {
    for (GpuModel& model : models_) destroyModel(device, model);
    models_.clear();
    for (MaterialUse& use : surfaceMaterials_) release(device, use);
    surfaceMaterials_.clear();
    destroyBuffer(device, fixedVertices_);
    destroyBuffer(device, fixedIndices_);
    fixed_ = moving_ = {};
    for (GpuTexture& texture : standard_) destroyTexture(device, texture);
    instances_.destroy(device);
    outlineInstances_.destroy(device);
    movingVertices_.destroy(device);
    movingIndices_.destroy(device);
    destroyPipelines(device);
    vkDestroySampler(device, sampler_, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
}

void ModelRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    GraphicsPipelineDesc desc{
        .vertexSpirv = kModelVertSpv,
        .fragmentSpirv = shaderFor(target.shadows, kModelFragSpv, kModelFragSmSpv, kModelFragRtSpv),
        .layout = layout,
        .target = target,
        .vertexInput = modelVertexInput(),
        .depthTest = true,
        .depthWrite = true,
    };
    pipeline_ = createGraphicsPipeline(device, desc);
    desc.depthWrite = false;
    desc.alphaBlend = true;
    blendPipeline_ = createGraphicsPipeline(device, desc);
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
    vkDestroyPipeline(device, blendPipeline_, nullptr);
    vkDestroyPipeline(device, shadowPipeline_, nullptr);
    pipeline_ = blendPipeline_ = shadowPipeline_ = VK_NULL_HANDLE;
}

void ModelRenderer::destroyModel(VkDevice device, GpuModel& model) {
    destroyBuffer(device, model.vertices);
    destroyBuffer(device, model.indices);
    for (GpuPart& part : model.parts) release(device, part.material);
    model = {};
}

void ModelRenderer::destroyTexture(VkDevice device, GpuTexture& texture) {
    vkDestroyImageView(device, texture.view, nullptr);
    vkDestroyImage(device, texture.image, nullptr);
    vkFreeMemory(device, texture.memory, nullptr);
    texture = {};
}

void ModelRenderer::upload(const VulkanContext& ctx, std::span<const ModelDraw> models, size_t first) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    // The models that go are freed after the new ones are there: an image both show stays in video memory
    first = std::min(first, models_.size()); // fewer than first present: right behind them
    std::vector<GpuModel> replaced(std::make_move_iterator(models_.begin() + (ptrdiff_t)first),
                                   std::make_move_iterator(models_.end()));
    models_.resize(first);
    models_.resize(first + models.size());
    for (size_t i = first; i < models_.size(); ++i) {
        const ModelData& data = *models[i - first].mesh;
        GpuModel& m = models_[i];
        if (data.empty()) continue;
        m.vertices = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(data.vertices)));
        m.indices = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, std::as_bytes(std::span(data.indices)));
        m.indexCount = (uint32_t)data.indices.size();
        m.shadowIndexCount = data.shadowIndexCount();
        m.center = data.center;
        m.radius = data.radius;
        m.parts.resize(data.parts.size());
        for (size_t p = 0; p < data.parts.size(); ++p) {
            const ModelPart& source = data.parts[p];
            GpuPart& part = m.parts[p];
            part.firstIndex = source.firstIndex;
            part.indexCount = source.indexCount;
            if (source.blendOpacity && part.indexCount > 0) {
                part.opacity = *source.blendOpacity;
                for (uint32_t j = 0; j < part.indexCount; ++j)
                    part.center = part.center + data.vertices[data.indices[part.firstIndex + j]].position;
                part.center = part.center * (1.0f / (float)part.indexCount);
            }
            if (data.gridOf >= 0) { // another size of a grid model: the images of that model (it stands before this one)
                const size_t model = (size_t)models[i - first].gridSource;
                if (model < i && !models_[model].parts.empty()) m.parts[p].material = share(models_[model].parts.front().material);
                continue;
            }
            m.parts[p].material = acquire(ctx, source.baseColor, source.normal, source.orm);
            if (!m.parts[p].material.set)
                logInfo("Models: more than {} different materials - a part of model {} is not drawn", kMaxMaterials, i);
        }
    }
    for (GpuModel& model : replaced) destroyModel(device, model);
    logMemory();
}

void ModelRenderer::uploadMaterials(const VulkanContext& ctx, std::span<const SurfaceTextures> materials) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    std::vector<MaterialUse> replaced = std::move(surfaceMaterials_); // (freed after the new ones took their images)
    surfaceMaterials_.clear();
    for (const SurfaceTextures& m : materials) {
        surfaceMaterials_.push_back(acquire(ctx, m.baseColor, m.normal, m.orm));
        if (!surfaceMaterials_.back().set)
            logInfo("Materials: more than {} different ones - the surfaces of one are not drawn", kMaxMaterials);
    }
    for (MaterialUse& use : replaced) release(device, use);
    logMemory();
}

void ModelRenderer::uploadSurfaces(const VulkanContext& ctx, const SurfaceMesh& mesh) {
    VkDevice device = ctx.device();
    if (mesh.empty() && fixed_.indexCount == 0) return;
    vkDeviceWaitIdle(device);
    destroyBuffer(device, fixedVertices_);
    destroyBuffer(device, fixedIndices_);
    fixed_ = {};
    if (mesh.empty()) return;
    fixedVertices_ = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(mesh.vertices)));
    fixedIndices_ = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, std::as_bytes(std::span(mesh.indices)));
    fixed_ = {fixedVertices_.buffer, fixedIndices_.buffer, (uint32_t)mesh.indices.size(), mesh.parts};
}

void ModelRenderer::logMemory() const {
    if (textures_.size() == loggedTextures_) return;
    const_cast<ModelRenderer*>(this)->loggedTextures_ = textures_.size();
    VkDeviceSize bytes = 0;
    for (const auto& [key, texture] : textures_) bytes += texture.bytes;
    logInfo("Models and materials: {} images in video memory ({:.0f} MB), {} combinations of them", textures_.size(),
            (double)bytes / (1024.0 * 1024.0), materials_.size());
}

ModelRenderer::MaterialUse ModelRenderer::acquire(const VulkanContext& ctx, const TextureRef& baseColor,
                                                  const TextureRef& normal, const TextureRef& orm) {
    VkDevice device = ctx.device();
    const TextureRef* images[kTextures] = {&baseColor, &normal, &orm};
    MaterialUse use;
    for (int t = 0; t < kTextures; ++t) {
        // (an image whose pixels were dropped after its upload - MaterialSet::dropPixels - only counts while it is
        // still in video memory; otherwise the material shows without it)
        const TextureRef& image = *images[t];
        const bool usable = image && (!image->pixels.empty() || textures_.contains(image->id * 2 + (t == 0 ? 0 : 1)));
        use.key[(size_t)t] = usable ? image->id : 0;
    }
    GpuMaterial& material = materials_[use.key];
    if (material.users > 0) {
        ++material.users;
        use.set = material.set;
        return use;
    }
    if (materials_.size() > kMaxMaterials) { // (the pool is full: without a set, not drawn)
        materials_.erase(use.key);
        return use;
    }
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &material.set));
    VkDescriptorImageInfo imageInfos[kTextures];
    VkWriteDescriptorSet writes[kTextures];
    for (uint32_t t = 0; t < kTextures; ++t) {
        VkImageView view = standard_[t].view;
        if (use.key[t] != 0) {
            const TextureRef& image = *images[t];
            GpuTexture& texture = textures_[image->id * 2 + (t == 0 ? 0 : 1)];
            if (texture.users++ == 0) {
                const uint32_t users = texture.users;
                texture = createTexture(ctx, image->width, image->height, image->pixels, kFormats[t]);
                texture.users = users;
            }
            view = texture.view;
        }
        imageInfos[t] = {.sampler = sampler_, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[t] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = material.set,
            .dstBinding = t,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &imageInfos[t],
        };
    }
    vkUpdateDescriptorSets(device, kTextures, writes, 0, nullptr);
    material.users = 1;
    use.set = material.set;
    return use;
}

ModelRenderer::MaterialUse ModelRenderer::share(const MaterialUse& use) {
    if (!use.set) return {};
    ++materials_[use.key].users;
    return use;
}

void ModelRenderer::release(VkDevice device, MaterialUse& use) {
    if (!use.set) return;
    const auto material = materials_.find(use.key);
    use.set = VK_NULL_HANDLE;
    if (material == materials_.end() || --material->second.users > 0) return;
    vkFreeDescriptorSets(device, pool_, 1, &material->second.set);
    for (int t = 0; t < kTextures; ++t) {
        if (use.key[(size_t)t] == 0) continue;
        const auto texture = textures_.find(use.key[(size_t)t] * 2 + (t == 0 ? 0 : 1));
        if (texture == textures_.end() || --texture->second.users > 0) continue;
        destroyTexture(device, texture->second);
        textures_.erase(texture);
    }
    materials_.erase(material);
}

// Mipmaps: every level half the size, filtered on the GPU
ModelRenderer::GpuTexture ModelRenderer::createTexture(const VulkanContext& ctx, int imageWidth, int imageHeight,
                                                       std::span<const uint8_t> pixels, VkFormat format) {
    GpuBuffer  staging;
    GpuTexture texture;
    ctx.immediateSubmit([&](VkCommandBuffer cmd) { texture = recordTexture(ctx, cmd, imageWidth, imageHeight, pixels, format, staging); });
    destroyBuffer(ctx.device(), staging);
    return texture;
}

ModelRenderer::GpuTexture ModelRenderer::recordTexture(const VulkanContext& ctx, VkCommandBuffer cmd, int imageWidth, int imageHeight,
                                                       std::span<const uint8_t> pixels, VkFormat format, GpuBuffer& staging) {
    VkDevice device = ctx.device();
    GpuTexture texture;
    const uint32_t width = (uint32_t)imageWidth, height = (uint32_t)imageHeight;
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
    texture.bytes = req.size;
    const VkImageViewCreateInfo view{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = texture.image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1},
    };
    VK_CHECK(vkCreateImageView(device, &view, nullptr, &texture.view));

    staging = createBuffer(ctx, pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    memcpy(mapped, pixels.data(), pixels.size());
    vkUnmapMemory(device, staging.memory);

    {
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
    }
    return texture;
}

void ModelRenderer::prepare(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                            const Frustum& frustum, const Vec3& camera, const SurfaceMesh* moving) {
    // Contiguous per model: first the sky, then those in the picture, then the rest within reach (they still cast
    // shadows). One pass over the instances sorts them: where each belongs, then how many per model, then its place
    enum : uint8_t { Sky, Visible, Hidden, Dropped };
    std::vector<uint8_t> where(instances.size(), Dropped);
    for (GpuModel& m : models_) m.firstInstance = m.visibleCount = m.instanceCount = m.skyCount = 0;
    for (size_t i = 0; i < instances.size(); ++i) {
        const ModelInstance& inst = instances[i];
        if ((size_t)inst.model >= models_.size()) continue;
        GpuModel& m = models_[(size_t)inst.model];
        if (m.indexCount == 0) continue;
        if (inst.sky) { // (sky instances form a prefix excluded from the shadow draw)
            where[i] = Sky;
            ++m.skyCount;
            continue;
        }
        // Sphere around the rotated model: rotate the center along (as in model.vert)
        const Vec3 center = inst.position + rotate(modelRotation(inst), m.center) * inst.scale;
        if (length(center - camera) > kMaxDistance + m.radius * inst.scale) continue;
        where[i] = frustum.sphereVisible(center, m.radius * inst.scale) ? Visible : Hidden;
        ++(where[i] == Visible ? m.visibleCount : m.instanceCount); // (for now: the hidden ones alone)
    }
    uint32_t total = 0;
    for (GpuModel& m : models_) {
        m.firstInstance = total;
        const uint32_t hidden = m.instanceCount;
        m.visibleCount += m.skyCount;
        m.instanceCount = m.visibleCount + hidden;
        total += m.instanceCount;
    }
    const bool surfaces = fixed_.indexCount > 0 || (moving && !moving->empty());
    std::vector<GpuModelInstance> gpu(total + (surfaces ? 1 : 0));
    blends_.clear();
    std::vector<uint32_t> next(models_.size() * 3); // per model: the next place of a sky, visible, hidden one
    for (size_t id = 0; id < models_.size(); ++id) {
        const GpuModel& m = models_[id];
        next[id * 3 + Sky] = m.firstInstance;
        next[id * 3 + Visible] = m.firstInstance + m.skyCount;
        next[id * 3 + Hidden] = m.firstInstance + m.visibleCount;
    }
    for (size_t i = 0; i < instances.size(); ++i) {
        if (where[i] == Dropped) continue;
        ModelInstance inst = instances[i];
        const uint32_t id = (uint32_t)inst.model;
        GpuModelInstance placement = gpuInstance(inst);
        gpu[next[id * 3 + where[i]]++] = placement;
        // A separate instance per blended draw carries its opacity without growing every model vertex.
        const GpuModel& model = models_[id];
        if (model.shadowIndexCount == model.indexCount) continue;
        for (uint32_t p = 0; p < model.parts.size(); ++p) {
            const GpuPart& part = model.parts[p];
            if (part.opacity <= 0 || !part.material.set) continue;
            const Vec3 center = inst.position + rotate(modelRotation(inst), part.center) * inst.scale;
            blends_.push_back({id, p, (uint32_t)gpu.size(), center, where[i] != Hidden});
            placement.placement[3] = part.opacity;
            gpu.push_back(placement);
        }
    }
    // The surfaces are world coordinates: one instance at the origin, unturned
    originInstance_ = total;
    if (surfaces) gpu[total] = gpuInstance(ModelInstance{});
    instanceBuffer_ = gpu.empty() ? VK_NULL_HANDLE : instances_.upload(ctx, frameSlot, std::as_bytes(std::span(gpu)));
    moving_ = {};
    if (moving && !moving->empty())
        moving_ = {movingVertices_.upload(ctx, frameSlot, std::as_bytes(std::span(moving->vertices))),
                   movingIndices_.upload(ctx, frameSlot, std::as_bytes(std::span(moving->indices))),
                   (uint32_t)moving->indices.size(), moving->parts};
}

void ModelRenderer::bindBuffers(VkCommandBuffer cmd, const GpuModel& model) const {
    const VkBuffer buffers[2] = {model.vertices.buffer, instanceBuffer_};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, model.indices.buffer, 0, VK_INDEX_TYPE_UINT32);
}

ModelRenderer::Geometry ModelRenderer::geometry(ModelId id) const {
    if (!has(id)) return {};
    const GpuModel& m = models_[(size_t)id];
    return {m.vertices.buffer, m.indices.buffer, (uint32_t)sizeof(ModelVertex), m.shadowIndexCount};
}

void ModelRenderer::record(VkCommandBuffer cmd, VkPipelineLayout layout, bool visibleOnly) const {
    if (!instanceBuffer_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    VkDescriptorSet bound = VK_NULL_HANDLE; // (parts often follow each other with the same images)
    for (const GpuModel& m : models_) {
        const uint32_t count = visibleOnly ? m.visibleCount : m.instanceCount;
        if (count == 0) continue;
        bindBuffers(cmd, m);
        for (const GpuPart& part : m.parts) {
            if (part.opacity >= 0) break;
            if (!part.material.set) continue;
            if (part.material.set != bound)
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &part.material.set, 0, nullptr);
            bound = part.material.set;
            vkCmdDrawIndexed(cmd, part.indexCount, count, part.firstIndex, 0, m.firstInstance);
        }
    }
    recordSurfaceParts(cmd, layout, fixed_);
    recordSurfaceParts(cmd, layout, moving_);
}

void ModelRenderer::recordBlended(VkCommandBuffer cmd, VkPipelineLayout layout, const Camera& camera, bool visibleOnly) {
    if (blends_.empty()) return;
    const Vec3 forward = forwardFromYawPitch(camera.yaw, camera.pitch);
    for (BlendDraw& draw : blends_) {
        const float depth = dot(draw.center - camera.position, forward);
        draw.depth = std::isfinite(depth) ? depth : 0.0f;
    }
    std::sort(blends_.begin(), blends_.end(), [](const BlendDraw& a, const BlendDraw& b) {
        return a.depth == b.depth ? a.instance < b.instance : a.depth > b.depth;
    });
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline_);
    for (const BlendDraw& draw : blends_) {
        if (visibleOnly && !draw.visible) continue;
        const GpuModel& model = models_[draw.model];
        const GpuPart& part = model.parts[draw.part];
        bindBuffers(cmd, model);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &part.material.set, 0, nullptr);
        vkCmdDrawIndexed(cmd, part.indexCount, 1, part.firstIndex, 0, draw.instance);
    }
}

void ModelRenderer::recordSurfaceParts(VkCommandBuffer cmd, VkPipelineLayout layout, const Surfaces& surfaces) const {
    if (surfaces.indexCount == 0) return;
    const VkBuffer buffers[2] = {surfaces.vertices, instanceBuffer_};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, surfaces.indices, 0, VK_INDEX_TYPE_UINT32);
    for (const SurfaceMesh::Part& part : surfaces.parts) {
        if (part.material >= surfaceMaterials_.size() || !surfaceMaterials_[part.material].set) continue;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &surfaceMaterials_[part.material].set,
                                0, nullptr);
        vkCmdDrawIndexed(cmd, part.indexCount, 1, part.firstIndex, 0, originInstance_);
    }
}

void ModelRenderer::recordShadow(VkCommandBuffer cmd) const {
    if (!instanceBuffer_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
    for (const GpuModel& m : models_) {
        if (m.instanceCount == m.skyCount || m.shadowIndexCount == 0) continue;
        bindBuffers(cmd, m);
        vkCmdDrawIndexed(cmd, m.shadowIndexCount, m.instanceCount - m.skyCount, 0, 0, m.firstInstance + m.skyCount);
    }
    for (const Surfaces* surfaces : {&fixed_, &moving_}) { // (one draw each: depth needs no materials)
        if (surfaces->indexCount == 0) continue;
        const VkBuffer buffers[2] = {surfaces->vertices, instanceBuffer_};
        const VkDeviceSize offsets[2] = {0, 0};
        vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
        vkCmdBindIndexBuffer(cmd, surfaces->indices, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, surfaces->indexCount, 1, 0, 0, originInstance_);
    }
}

void ModelRenderer::prepareOutline(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                                   std::span<const OutlineData::Range> surfaceRanges) {
    outlineBuffer_ = VK_NULL_HANDLE;
    outlineRanges_.assign(models_.size(), {});
    outlineSurfaces_.assign(surfaceRanges.begin(), surfaceRanges.end());
    if (moving_.indexCount == 0) outlineSurfaces_.clear();
    if (instances.empty() && outlineSurfaces_.empty()) return;
    std::vector<GpuModelInstance> gpu; // contiguous per model, like prepare
    for (size_t id = 0; id < models_.size(); ++id) {
        outlineRanges_[id].first = (uint32_t)gpu.size();
        if (models_[id].indexCount == 0) continue;
        for (const ModelInstance& inst : instances)
            if ((size_t)inst.model == id)
                gpu.push_back(gpuInstance(inst));
        outlineRanges_[id].count = (uint32_t)gpu.size() - outlineRanges_[id].first;
    }
    outlineOrigin_ = (uint32_t)gpu.size();
    if (!outlineSurfaces_.empty()) gpu.push_back(gpuInstance(ModelInstance{}));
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
    if (outlineSurfaces_.empty()) return;
    const VkBuffer buffers[2] = {moving_.vertices, outlineBuffer_};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, moving_.indices, 0, VK_INDEX_TYPE_UINT32);
    for (const OutlineData::Range& r : outlineSurfaces_)
        if (r.indexCount > 0 && r.firstIndex + r.indexCount <= moving_.indexCount)
            vkCmdDrawIndexed(cmd, r.indexCount, 1, r.firstIndex, 0, outlineOrigin_);
}
