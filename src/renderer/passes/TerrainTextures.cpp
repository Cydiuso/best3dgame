#include "renderer/passes/TerrainTextures.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <vector>

#include "core/Log.h"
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

constexpr uint32_t kMipLevels = std::bit_width(TerrainTextures::kSize); // 512 -> 10 Stufen bis 1x1

struct BakeConstants { // muss zu terrainbake.frag passen
    int32_t layer, mode;
};

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, uint32_t mip, uint32_t mipCount,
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
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, mipCount, 0, TerrainTextures::kLayers},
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

void TerrainTextures::create(const VulkanContext& ctx) {
    const auto start = std::chrono::steady_clock::now();
    createTexture(ctx, albedo_, VK_FORMAT_R8G8B8A8_SRGB);
    createTexture(ctx, normal_, VK_FORMAT_R8G8_UNORM);
    bake(ctx);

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
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    logInfo("Bodentexturen gebacken in {:.0f} ms ({} Materialien, {}², anisotrop {:.0f}x)", ms, kLayers, kSize,
            anisotropy);
}

void TerrainTextures::bake(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    const VkPipelineLayout layout = createPipelineLayout(device, sizeof(BakeConstants));
    VkPipeline pipelines[2];
    Texture* targets[2] = {&albedo_, &normal_};
    for (int mode = 0; mode < 2; ++mode)
        pipelines[mode] = createGraphicsPipeline(device, {
            .vertexSpirv = kBakeVertSpv,
            .fragmentSpirv = kBakeFragSpv,
            .layout = layout,
            .target = {.color = targets[mode]->format},
        });
    // Je Ebene eine Ansicht der obersten Mipmap als Zeichenziel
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

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkExtent2D extent{kSize, kSize};
        const VkViewport viewport{.width = (float)kSize, .height = (float)kSize, .maxDepth = 1.0f};
        const VkRect2D scissor{.extent = extent};
        for (int mode = 0; mode < 2; ++mode) {
            const Texture& t = *targets[mode];
            barrier(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1,
                    VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            for (uint32_t layer = 0; layer < kLayers; ++layer) {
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

            // Mipmaps: jede Stufe aus der vorigen halbiert (lineare Filterung; bei sRGB rechnet die GPU linear)
            barrier(cmd, t.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            for (uint32_t mip = 1; mip < kMipLevels; ++mip) {
                barrier(cmd, t.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mip, 1,
                        VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                const int32_t src = (int32_t)std::max(kSize >> (mip - 1), 1u), dst = (int32_t)std::max(kSize >> mip, 1u);
                const VkImageBlit blit{
                    .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, kLayers},
                    .srcOffsets = {{0, 0, 0}, {src, src, 1}},
                    .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, kLayers},
                    .dstOffsets = {{0, 0, 0}, {dst, dst, 1}},
                };
                vkCmdBlitImage(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
                barrier(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mip, 1,
                        VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                        VK_ACCESS_2_TRANSFER_READ_BIT);
            }
            barrier(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                    kMipLevels, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        }
    });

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
