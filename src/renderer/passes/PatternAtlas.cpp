#include "renderer/passes/PatternAtlas.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <span>
#include <vector>

#include "core/Log.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kBakeVertSpv[] = {
#include "atlasbake.vert.inc"
};
const uint32_t kLeafFragSpv[] = {
#include "leafbake.frag.inc"
};
const uint32_t kGrassFragSpv[] = {
#include "grassbake.frag.inc"
};

constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;

void barrier(VkCommandBuffer cmd, VkImage image, uint32_t layers, VkImageLayout from, VkImageLayout to, uint32_t mip,
             uint32_t mipCount, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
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
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, mipCount, 0, layers},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                               .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace

void PatternAtlas::create(const VulkanContext& ctx, Kind kind) {
    const auto start = std::chrono::steady_clock::now();
    VkDevice device = ctx.device();
    size_ = kind == Kind::Leaves ? kLeafSize : kGrassSize;
    layers_ = kind == Kind::Leaves ? kLeafLayers : kGrassLayers;
    mipLevels_ = (uint32_t)std::bit_width(size_); // down to 1x1
    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kFormat,
        .extent = {size_, size_, 1},
        .mipLevels = mipLevels_,
        .arrayLayers = layers_,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &info, nullptr, &image_));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, image_, &req);
    const VkMemoryAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &alloc, nullptr, &memory_));
    VK_CHECK(vkBindImageMemory(device, image_, memory_, 0));
    const VkImageViewCreateInfo view{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image_,
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        .format = kFormat,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels_, 0, layers_},
    };
    VK_CHECK(vkCreateImageView(device, &view, nullptr, &view_));

    // The shader picks the mipmap itself (textureLod by the pixel size), hence without anisotropic filtering.
    // At the card edge the pattern is empty: do not wrap over to the other side there
    const VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .maxLod = VK_LOD_CLAMP_NONE,
    };
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_));

    bake(ctx, kind);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    logInfo("{} atlas baked in {:.0f} ms ({} layers, {}²)", kind == Kind::Leaves ? "Leaf" : "Grass", ms, layers_,
            size_);
}

void PatternAtlas::bake(const VulkanContext& ctx, Kind kind) {
    VkDevice device = ctx.device();
    const VkPipelineLayout layout = createPipelineLayout(device, 4); // the bake shader needs no constants (minimum size)
    const VkPipeline pipeline = createGraphicsPipeline(device, {
        .vertexSpirv = kBakeVertSpv,
        .fragmentSpirv = kind == Kind::Leaves ? std::span<const uint32_t>(kLeafFragSpv)
                                              : std::span<const uint32_t>(kGrassFragSpv),
        .layout = layout,
        .target = {.color = kFormat},
    });
    // Per layer a view of the top mipmap as a drawing target
    std::vector<VkImageView> layerViews;
    for (uint32_t layer = 0; layer < layers_; ++layer) {
        const VkImageViewCreateInfo view{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = image_,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = kFormat,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1},
        };
        VK_CHECK(vkCreateImageView(device, &view, nullptr, &layerViews.emplace_back()));
    }

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkExtent2D extent{size_, size_};
        const VkViewport viewport{.width = (float)size_, .height = (float)size_, .maxDepth = 1.0f};
        const VkRect2D scissor{.extent = extent};
        barrier(cmd, image_, layers_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1,
                VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        for (uint32_t layer = 0; layer < layers_; ++layer) {
            const VkRenderingAttachmentInfo color{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = layerViews[layer],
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
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdDraw(cmd, 3, 1, 0, layer); // instance number = layer (atlasbake.vert)
            vkCmdEndRendering(cmd);
        }

        // Mipmaps: every level halved from the previous one
        barrier(cmd, image_, layers_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        for (uint32_t mip = 1; mip < mipLevels_; ++mip) {
            barrier(cmd, image_, layers_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mip, 1,
                    VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            const int32_t src = (int32_t)std::max(size_ >> (mip - 1), 1u), dst = (int32_t)std::max(size_ >> mip, 1u);
            const VkImageBlit blit{
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, layers_},
                .srcOffsets = {{0, 0, 0}, {src, src, 1}},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, layers_},
                .dstOffsets = {{0, 0, 0}, {dst, dst, 1}},
            };
            vkCmdBlitImage(cmd, image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image_,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            barrier(cmd, image_, layers_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mip, 1,
                    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT);
        }
        // Also read in the vertex shader (leaves with ray tracing: sun per vertex, tree.vert)
        barrier(cmd, image_, layers_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                mipLevels_, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });

    for (VkImageView v : layerViews) vkDestroyImageView(device, v, nullptr);
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
}

void PatternAtlas::destroy(VkDevice device) {
    vkDestroySampler(device, sampler_, nullptr);
    vkDestroyImageView(device, view_, nullptr);
    vkDestroyImage(device, image_, nullptr);
    vkFreeMemory(device, memory_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    view_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
}
