#include "renderer/passes/TerrainTextures.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <vector>

#include <cstring>
#include <format>
#include <future>
#include <thread>

#include "core/Log.h"
#include "core/System.h"
#include "renderer/image/ImageFile.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kBakeVertSpv[] = {
#include "terrainbake.vert.inc"
};
const uint32_t kBakeFragSpv[] = {
#include "terrainbake.frag.inc"
};

constexpr uint32_t kMipLevels = std::bit_width(TerrainTextures::kSize); // 512 -> 10 levels down to 1x1

struct BakeConstants { // must match terrainbake.frag
    int32_t layer, mode;
};

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, uint32_t layer, uint32_t mip, uint32_t mipCount,
             VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
             VkAccessFlags2 dstAccess) {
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
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, mipCount, layer, 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                               .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace

void TerrainTextures::createTexture(const VulkanContext& ctx, Texture& t, VkFormat format) {
    VkDevice device = ctx.device();
    t.format = format;
    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {kSize, kSize, 1},
        .mipLevels = kMipLevels,
        .arrayLayers = kLayers,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &info, nullptr, &t.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, t.image, &req);
    const VkMemoryAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &alloc, nullptr, &t.memory));
    VK_CHECK(vkBindImageMemory(device, t.image, t.memory, 0));
    const VkImageViewCreateInfo view{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t.image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        .format = format,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kMipLevels, 0, kLayers},
    };
    VK_CHECK(vkCreateImageView(device, &view, nullptr, &t.arrayView));
}

void TerrainTextures::precompute(uint32_t places) {
    places &= kAllLayers;
    if (earlyFiles.valid() || places == 0) return;
    earlyPlaces = places;
    earlyFiles = std::async(std::launch::async, [places] { return loadFiles(places); });
}

void TerrainTextures::create(const VulkanContext& ctx) {
    createTexture(ctx, albedo_, VK_FORMAT_R8G8B8A8_SRGB);
    createTexture(ctx, normal_, VK_FORMAT_R8G8_UNORM);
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
    VK_CHECK(vkCreateSampler(ctx.device(), &samplerInfo, nullptr, &sampler_));
}

void TerrainTextures::setPictures(const GroundPictures& pictures) {
    for (uint32_t i = 0; i < kLayers; ++i)
        if (pictures[i] != pictures_[i]) stale_ |= 1u << i;
    pictures_ = pictures;
}

void TerrainTextures::prepareWorld(const VulkanContext& ctx) {
    if (stale_ == 0) return;
    const auto start = std::chrono::steady_clock::now();
    uint32_t standard = 0; // bit per layer that shows its standard picture (again)
    for (uint32_t i = 0; i < kLayers; ++i)
        if ((stale_ & (1u << i)) && !pictures_[i]) standard |= 1u << i;
    std::vector<LayerImages> files(kLayers);
    if (earlyFiles.valid()) {
        files = earlyFiles.get();
        standard &= ~earlyPlaces;
    }
    if (standard != 0) { // (what was not read early)
        std::vector<LayerImages> read = loadFiles(standard);
        for (uint32_t i = 0; i < kLayers; ++i)
            if (standard & (1u << i)) files[i] = std::move(read[i]);
    }
    std::array<const LayerImages*, kLayers> layers{};
    int own = 0, baked = 0, count = 0;
    for (uint32_t i = 0; i < kLayers; ++i) {
        if (!(stale_ & (1u << i))) continue;
        layers[i] = pictures_[i] ? pictures_[i].get() : &files[i];
        ++count;
        own += pictures_[i] ? 1 : 0;
        baked += layers[i]->albedo.empty() ? 1 : 0;
    }
    vkDeviceWaitIdle(ctx.device()); // (frames on their way may still read the arrays)
    fill(ctx, layers);
    stale_ = 0;
    for (const auto& picture : pictures_)
        if (picture) *picture = {}; // (6 MB each)
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    logInfo("Ground textures in {:.0f} ms: {} of the landscape, {} standard ones from files, {} baked ({}², anisotropic {:.0f}x)",
            ms, own, count - own - baked, baked, kSize, ctx.maxAnisotropy());
}

std::vector<TerrainTextures::LayerImages> TerrainTextures::loadFiles(uint32_t places) {
    // One thread per picture (decoding JPGs takes a few 10 ms per file)
    std::vector<LayerImages> layers(kLayers);
    const std::filesystem::path dir = executableDir() / "textures" / "terrain";
    std::vector<std::thread> pool;
    for (uint32_t i = 0; i < kLayers; ++i)
        if (places & (1u << i)) pool.emplace_back([&, i] {
            const ImageFile color = loadImageFile(dir / std::format("{}_color.jpg", kGroundPictureNames[i]), 3);
            const ImageFile normal = loadImageFile(dir / std::format("{}_normal.jpg", kGroundPictureNames[i]), 3);
            const ImageFile height = loadImageFile(dir / std::format("{}_height.jpg", kGroundPictureNames[i]), 1);
            auto fits = [](const ImageFile& f) { return f.valid() && f.width == (int)kSize && f.height == (int)kSize; };
            if (!fits(color) || !fits(normal) || !fits(height)) return; // then bake
            LayerImages& l = layers[i];
            const size_t pixels = (size_t)kSize * kSize;
            l.albedo.resize(pixels * 4);
            l.normal.resize(pixels * 2);
            for (size_t p = 0; p < pixels; ++p) {
                l.albedo[p * 4 + 0] = color.pixels[p * 3 + 0];
                l.albedo[p * 4 + 1] = color.pixels[p * 3 + 1];
                l.albedo[p * 4 + 2] = color.pixels[p * 3 + 2];
                l.albedo[p * 4 + 3] = height.pixels[p];
                // Normal in OpenGL format (+Y = up in the image); here y points down like the image rows
                l.normal[p * 2 + 0] = normal.pixels[p * 3 + 0];
                l.normal[p * 2 + 1] = (uint8_t)(255 - normal.pixels[p * 3 + 1]);
            }
        });
    for (std::thread& t : pool) t.join();
    for (uint32_t i = 0; i < kLayers; ++i)
        if ((places & (1u << i)) && layers[i].albedo.empty())
            logInfo("Ground texture {} missing or not {}² ({}) - baking it", kGroundPictureNames[i], kSize, dir.string());
    return layers;
}

void TerrainTextures::fill(const VulkanContext& ctx, std::span<const LayerImages* const> files) {
    VkDevice device = ctx.device();
    const VkPipelineLayout layout = createPipelineLayout(device, sizeof(BakeConstants));
    VkPipeline pipelines[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    Texture* targets[2] = {&albedo_, &normal_};
    // Bake only if a file is missing (the driver compiles the large bake shader for ~2 s the first time)
    const bool anyBake = std::ranges::any_of(files, [](const LayerImages* l) { return l && l->albedo.empty(); });
    for (int mode = 0; mode < 2 && anyBake; ++mode)
        pipelines[mode] = createGraphicsPipeline(device, {
            .vertexSpirv = kBakeVertSpv,
            .fragmentSpirv = kBakeFragSpv,
            .layout = layout,
            .target = {.color = targets[mode]->format},
        });
    // Per layer a view of the top mipmap as a drawing target
    std::vector<VkImageView> layerViews;
    for (Texture* t : targets)
        for (uint32_t layer = 0; layer < kLayers; ++layer) {
            const VkImageViewCreateInfo view{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = t->image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = t->format,
                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1},
            };
            VK_CHECK(vkCreateImageView(device, &view, nullptr, &layerViews.emplace_back()));
        }

    // Files into a staging buffer: per layer first color, then normal
    VkDeviceSize stagingSize = 0;
    for (const LayerImages* l : files) stagingSize += l ? l->albedo.size() + l->normal.size() : 0;
    GpuBuffer staging;
    std::vector<VkDeviceSize> albedoOffset(kLayers), normalOffset(kLayers);
    if (stagingSize > 0) {
        staging = createBuffer(ctx, stagingSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* mapped = nullptr;
        VK_CHECK(vkMapMemory(device, staging.memory, 0, stagingSize, 0, &mapped));
        VkDeviceSize offset = 0;
        for (uint32_t i = 0; i < kLayers; ++i) {
            if (!files[i] || files[i]->albedo.empty()) continue;
            albedoOffset[i] = offset;
            memcpy((uint8_t*)mapped + offset, files[i]->albedo.data(), files[i]->albedo.size());
            offset += files[i]->albedo.size();
            normalOffset[i] = offset;
            memcpy((uint8_t*)mapped + offset, files[i]->normal.data(), files[i]->normal.size());
            offset += files[i]->normal.size();
        }
        vkUnmapMemory(device, staging.memory);
    }

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkExtent2D extent{kSize, kSize};
        const VkViewport viewport{.width = (float)kSize, .height = (float)kSize, .maxDepth = 1.0f};
        const VkRect2D scissor{.extent = extent};
        for (int mode = 0; mode < 2; ++mode) {
            const Texture& t = *targets[mode];
            // Copy the layers from files
            for (uint32_t layer = 0; layer < kLayers; ++layer) {
                if (!files[layer]) continue;
                barrier(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, layer, 0, 1,
                        VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                if (files[layer]->albedo.empty()) continue;
                const VkBufferImageCopy copy{
                    .bufferOffset = mode == 0 ? albedoOffset[layer] : normalOffset[layer],
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1},
                    .imageExtent = {kSize, kSize, 1},
                };
                vkCmdCopyBufferToImage(cmd, staging.buffer, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            }
            // Bake the rest
            for (uint32_t layer = 0; layer < kLayers; ++layer) {
                if (!files[layer]) continue;
                barrier(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, layer, 0, 1,
                        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
                if (!files[layer]->albedo.empty()) continue;
                const VkRenderingAttachmentInfo color{
                    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                    .imageView = layerViews[(size_t)mode * kLayers + layer],
                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                };
                const VkRenderingInfo rendering{
                    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                    .renderArea = {.extent = extent},
                    .layerCount = 1,
                    .colorAttachmentCount = 1,
                    .pColorAttachments = &color,
                };
                vkCmdBeginRendering(cmd, &rendering);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[mode]);
                vkCmdSetViewport(cmd, 0, 1, &viewport);
                vkCmdSetScissor(cmd, 0, 1, &scissor);
                const BakeConstants constants{(int32_t)layer, mode};
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                   sizeof constants, &constants);
                vkCmdDraw(cmd, 3, 1, 0, 0);
                vkCmdEndRendering(cmd);
            }

            // Mipmaps: every level halved from the previous one (linear filtering; with sRGB the GPU computes linearly)
            for (uint32_t layer = 0; layer < kLayers; ++layer) {
                if (!files[layer]) continue;
                barrier(cmd, t.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layer, 0, 1,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
                for (uint32_t mip = 1; mip < kMipLevels; ++mip) {
                    barrier(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, layer, mip, 1,
                            VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                    const int32_t src = (int32_t)std::max(kSize >> (mip - 1), 1u), dst = (int32_t)std::max(kSize >> mip, 1u);
                    const VkImageBlit blit{
                        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, layer, 1},
                        .srcOffsets = {{0, 0, 0}, {src, src, 1}},
                        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1},
                        .dstOffsets = {{0, 0, 0}, {dst, dst, 1}},
                    };
                    vkCmdBlitImage(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
                    barrier(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layer, mip, 1,
                            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                            VK_ACCESS_2_TRANSFER_READ_BIT);
                }
                barrier(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, layer, 0,
                        kMipLevels, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            }
        }
    });

    destroyBuffer(device, staging);
    for (VkImageView v : layerViews) vkDestroyImageView(device, v, nullptr);
    for (VkPipeline p : pipelines) vkDestroyPipeline(device, p, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
}

void TerrainTextures::destroy(VkDevice device) {
    vkDestroySampler(device, sampler_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    for (Texture* t : {&albedo_, &normal_}) {
        vkDestroyImageView(device, t->arrayView, nullptr);
        vkDestroyImage(device, t->image, nullptr);
        vkFreeMemory(device, t->memory, nullptr);
        *t = Texture{};
    }
}
