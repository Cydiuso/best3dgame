#include "renderer/passes/HudRenderer.h"

#include <algorithm>
#include <iterator>
#include <cstddef>
#include <cstring>
#include <utility>
#include <span>
#include <vector>

#include "core/Log.h"
#include "renderer/overlay/Font.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "hud.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "hud.frag.inc"
};

// must match the push_constant block in hud.vert/.frag
struct PushConstants {
    float screen[2];
    float srgbTarget; // 1 = the target stores sRGB, linearize colors beforehand
    float pad_;
};

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(HudRenderer::Instance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, rect)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, uv)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(HudRenderer::Instance, color)},
    {.location = 3, .binding = 0, .format = VK_FORMAT_R32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, angle)},
    {.location = 4, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, squash)},
    {.location = 5, .binding = 0, .format = VK_FORMAT_R32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, fadeX)},
    {.location = 6, .binding = 0, .format = VK_FORMAT_R32_SFLOAT, .offset = (uint32_t)offsetof(HudRenderer::Instance, radius)},
};

// Image in GPU memory with a view (for font and image atlas)
void createImage(const VulkanContext& ctx, VkFormat format, uint32_t size, VkImage& image, VkDeviceMemory& memory,
                 VkImageView& view, uint32_t height = 0) { // height 0: square
    VkDevice device = ctx.device();
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {size, height ? height : size, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, image, &req);
    const VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &memory));
    VK_CHECK(vkBindImageMemory(device, image, memory, 0));
    const VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &view));
}

// Upload a whole image from a buffer and make it readable (undefined or already readable before)
void uploadWholeImage(const VulkanContext& ctx, VkImage image, uint32_t size, const void* data, VkDeviceSize bytes,
                      bool wasReadable, uint32_t height = 0, uint32_t top = 0) { // top: the first row written
    VkDevice device = ctx.device();
    GpuBuffer staging = createBuffer(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, bytes, 0, &mapped));
    std::memcpy(mapped, data, (size_t)bytes);
    vkUnmapMemory(device, staging.memory);
    const VkImageSubresourceRange range{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1};
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkImageMemoryBarrier2 toTransfer{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = wasReadable ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
            .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
            .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout = wasReadable ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .image = image,
            .subresourceRange = range,
        };
        const VkDependencyInfo dep1{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                    .pImageMemoryBarriers = &toTransfer};
        vkCmdPipelineBarrier2(cmd, &dep1);
        const VkBufferImageCopy region{
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageOffset = {0, (int32_t)top, 0},
            .imageExtent = {size, height ? height : size, 1},
        };
        vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        const VkImageMemoryBarrier2 toShader{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
            .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .image = image,
            .subresourceRange = range,
        };
        const VkDependencyInfo dep2{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                    .pImageMemoryBarriers = &toShader};
        vkCmdPipelineBarrier2(cmd, &dep2);
    });
    destroyBuffer(device, staging);
}

} // namespace

void HudRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    constexpr uint32_t kSize = FontAtlas::kSize;

    // Atlas: one gray level per texel (coverage)
    createImage(ctx, VK_FORMAT_R8_UNORM, kSize, atlas_, atlasMemory_, atlasView_);
    // Image atlas (color images, e.g. thumbnails in the editor) and sprite atlas (images of the screen rune of a
    // project): one transparent texel each until the first images come (uploadAtlas) - 16 MB each that a game without
    // images never has, and that were cleared at every start
    const uint32_t clear = 0;
    createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, 1, images_, imagesMemory_, imagesView_);
    uploadWholeImage(ctx, images_, 1, &clear, sizeof(clear), false);
    createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, 1, sprites_, spritesMemory_, spritesView_);
    uploadWholeImage(ctx, sprites_, 1, &clear, sizeof(clear), false);
    imagesFull_ = false;
    spritesWidth_ = spritesHeight_ = 0;

    // Characters are placed pixel-exactly, filtering then does not matter; linear smooths if it ever does not fit
    const VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .maxLod = 0,
    };
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_));

    // Set 0, binding 0: the font atlas, binding 1: the image atlas, binding 2: the sprite atlas (see hud.frag)
    const VkDescriptorSetLayoutBinding bindings[3] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 3,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const VkDescriptorSetAllocateInfo setAlloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &setAlloc, &set_));
    const VkDescriptorImageInfo imageDesc[3] = {
        {.sampler = sampler_, .imageView = atlasView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = sampler_, .imageView = imagesView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = sampler_, .imageView = spritesView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    VkWriteDescriptorSet writes[3];
    for (uint32_t b = 0; b < 3; ++b)
        writes[b] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set_,
            .dstBinding = b,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &imageDesc[b],
        };
    vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);

    layout_ = createPipelineLayout(device, sizeof(PushConstants), setLayout_);
    // The white block for rectangles, so the atlas is never read undefined
    ctx.immediateSubmit([&](VkCommandBuffer cmd) { uploadFont(ctx, cmd, 0); });
}

void HudRenderer::uploadFont(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot) {
    int y0 = 0, y1 = 0;
    if (!uiFont().takeDirtyRows(y0, y1)) return;
    const uint32_t width = FontAtlas::kSize;
    const size_t   bytes = (size_t)width * (size_t)(y1 - y0);
    const VkBuffer rows = fontStaging_.upload(ctx, frameSlot, std::as_bytes(std::span(uiFont().pixels().data() + (size_t)y0 * width, bytes)));

    // The first time the content is undefined: uploading everything is not needed then, the rest stays unread as long as
    // no characters lie there. Later the first barrier waits for the pictures on their way, which still read the atlas
    const bool first = !atlasInitialized_;
    const VkImageSubresourceRange range{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1};
    const VkImageMemoryBarrier2 toTransfer{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = first ? VK_PIPELINE_STAGE_2_NONE : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccessMask = VK_ACCESS_2_NONE,
        .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .image = atlas_,
        .subresourceRange = range,
    };
    const VkDependencyInfo before{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                  .pImageMemoryBarriers = &toTransfer};
    vkCmdPipelineBarrier2(cmd, &before);
    const VkBufferImageCopy region{
        .bufferOffset = 0,
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageOffset = {0, y0, 0},
        .imageExtent = {width, (uint32_t)(y1 - y0), 1},
    };
    vkCmdCopyBufferToImage(cmd, rows, atlas_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    const VkImageMemoryBarrier2 toShader{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .image = atlas_,
        .subresourceRange = range,
    };
    const VkDependencyInfo after{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                 .pImageMemoryBarriers = &toShader};
    vkCmdPipelineBarrier2(cmd, &after);
    atlasInitialized_ = true;
}

void HudRenderer::uploadImages(const VulkanContext& ctx, std::span<const uint32_t> rgba) {
    queuedTop_ = queuedBottom_ = 0; // (all of it goes up now)
    const uint32_t binding = 1;
    bool&          full = imagesFull_;
    VkImage&        image = images_;
    VkDeviceMemory& memory = imagesMemory_;
    VkImageView&    view = imagesView_;
    if (rgba.size() != (size_t)kImageAtlasSize * kImageAtlasSize) return;
    VkDevice device = ctx.device();
    VK_CHECK(vkDeviceWaitIdle(device)); // frames in flight still read the atlas
    if (full) {
        uploadWholeImage(ctx, image, kImageAtlasSize, rgba.data(), rgba.size_bytes(), true);
        return;
    }
    // The first images: nothing to show needs no atlas (a game without images keeps the one texel) ...
    if (std::ranges::all_of(rgba, [](uint32_t texel) { return texel == 0; })) return;
    // ... otherwise the atlas in its full size takes the place of the texel
    vkDestroyImageView(device, view, nullptr);
    vkDestroyImage(device, image, nullptr);
    vkFreeMemory(device, memory, nullptr);
    createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, kImageAtlasSize, image, memory, view);
    uploadWholeImage(ctx, image, kImageAtlasSize, rgba.data(), rgba.size_bytes(), false);
    const VkDescriptorImageInfo info{.sampler = sampler_, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set_,
        .dstBinding = binding,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &info,
    };
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    full = true;
}

void HudRenderer::dropStagedSprites(VkDevice device) {
    vkDestroyImageView(device, stagedView_, nullptr);
    vkDestroyImage(device, staged_, nullptr);
    vkFreeMemory(device, stagedMemory_, nullptr);
    staged_ = VK_NULL_HANDLE, stagedView_ = VK_NULL_HANDLE, stagedMemory_ = VK_NULL_HANDLE;
    stagedSource_ = nullptr;
    stagedHeight_ = stagedRows_ = 0;
}

bool HudRenderer::stageSprites(const VulkanContext& ctx, std::span<const uint32_t> rgba, int height) {
    if (height < 1 || rgba.empty() || rgba.size() % (size_t)height != 0) return true; // (nothing to stage)
    const uint32_t width = (uint32_t)(rgba.size() / (size_t)height);
    const uint32_t kRowsAtOnce = std::max(1u, (32u << 20) / (width * 4)); // 32 MB
    VkDevice device = ctx.device();
    if (stagedSource_ != rgba.data() || stagedWidth_ != width || stagedHeight_ != (uint32_t)height) {
        dropStagedSprites(device);
        createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, width, staged_, stagedMemory_, stagedView_, (uint32_t)height);
        stagedSource_ = rgba.data(), stagedWidth_ = width, stagedHeight_ = (uint32_t)height;
    }
    if (stagedRows_ == stagedHeight_) return true;
    const uint32_t rows = std::min(kRowsAtOnce, stagedHeight_ - stagedRows_);
    const VkDeviceSize bytes = (VkDeviceSize)width * rows * 4;
    GpuBuffer staging = createBuffer(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, bytes, 0, &mapped));
    std::memcpy(mapped, rgba.data() + (size_t)stagedRows_ * width, (size_t)bytes);
    vkUnmapMemory(device, staging.memory);
    const bool first = stagedRows_ == 0, last = stagedRows_ + rows == stagedHeight_;
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        VkImageMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
            .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .image = staged_,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
        };
        const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                   .pImageMemoryBarriers = &barrier};
        if (first) vkCmdPipelineBarrier2(cmd, &dep);
        const VkBufferImageCopy region{
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageOffset = {0, (int32_t)stagedRows_, 0},
            .imageExtent = {width, rows, 1},
        };
        vkCmdCopyBufferToImage(cmd, staging.buffer, staged_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        if (last) vkCmdPipelineBarrier2(cmd, &dep);
    });
    destroyBuffer(device, staging);
    stagedRows_ += rows;
    return stagedRows_ == stagedHeight_;
}

void HudRenderer::queueImageRows(const VulkanContext& ctx, std::span<const uint32_t> rgba, uint32_t top, uint32_t rows) {
    if (rgba.size() != (size_t)kImageAtlasSize * kImageAtlasSize || rows == 0 || top + rows > kImageAtlasSize) return;
    if (!imagesFull_) return uploadImages(ctx, rgba); // (still the one texel)
    queuedImages_ = rgba;
    queuedTop_ = queuedBottom_ > queuedTop_ ? std::min(queuedTop_, top) : top;
    queuedBottom_ = std::max(queuedBottom_, top + rows);
}

void HudRenderer::recordImageRows(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot) {
    if (queuedBottom_ <= queuedTop_) return;
    const std::span<const uint32_t> part = queuedImages_.subspan((size_t)queuedTop_ * kImageAtlasSize,
                                                                 (size_t)(queuedBottom_ - queuedTop_) * kImageAtlasSize);
    const VkBuffer rows = imageStaging_.upload(ctx, frameSlot, std::as_bytes(part));
    const VkImageSubresourceRange range{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1};
    // The first barrier waits for the pictures on their way, which still read the atlas
    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .image = images_,
        .subresourceRange = range,
    };
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                      .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dependency);
    const VkBufferImageCopy region{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageOffset = {0, (int32_t)queuedTop_, 0},
        .imageExtent = {kImageAtlasSize, queuedBottom_ - queuedTop_, 1},
    };
    vkCmdCopyBufferToImage(cmd, rows, images_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(cmd, &dependency);
    queuedTop_ = queuedBottom_ = 0;
}

void HudRenderer::uploadSprites(const VulkanContext& ctx, std::span<const uint32_t> rgba, int height) {
    if (height < 1 || rgba.empty() || rgba.size() % (size_t)height != 0) return;
    const uint32_t width = (uint32_t)(rgba.size() / (size_t)height);
    VkDevice device = ctx.device();
    VK_CHECK(vkDeviceWaitIdle(device)); // frames in flight still read the atlas
    const bool staged = stagedSource_ == rgba.data() && stagedWidth_ == width && stagedHeight_ == (uint32_t)height &&
                        stagedRows_ == stagedHeight_;
    if (!staged) dropStagedSprites(device);
    if (!staged && width == spritesWidth_ && (uint32_t)height == spritesHeight_) {
        uploadWholeImage(ctx, sprites_, width, rgba.data(), rgba.size_bytes(), true, spritesHeight_);
        return;
    }
    // Another size (the first sprites, another project): the atlas anew
    vkDestroyImageView(device, spritesView_, nullptr);
    vkDestroyImage(device, sprites_, nullptr);
    vkFreeMemory(device, spritesMemory_, nullptr);
    spritesWidth_ = width, spritesHeight_ = (uint32_t)height;
    if (staged) {
        sprites_ = std::exchange(staged_, VK_NULL_HANDLE), spritesMemory_ = std::exchange(stagedMemory_, VK_NULL_HANDLE);
        spritesView_ = std::exchange(stagedView_, VK_NULL_HANDLE);
        dropStagedSprites(device); // (only its note of what it held)
    } else {
        createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, width, sprites_, spritesMemory_, spritesView_, spritesHeight_);
        uploadWholeImage(ctx, sprites_, width, rgba.data(), rgba.size_bytes(), false, spritesHeight_);
    }
    const VkDescriptorImageInfo info{.sampler = sampler_, .imageView = spritesView_,
                                     .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set_,
        .dstBinding = 2,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &info,
    };
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

void HudRenderer::createPipelines(VkDevice device, const TargetFormat& target) {
    srgbTarget_ = target.color == VK_FORMAT_B8G8R8A8_SRGB || target.color == VK_FORMAT_R8G8B8A8_SRGB;
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
    });
}

void HudRenderer::destroy(VkDevice device) {
    dropStagedSprites(device);
    for (DynamicBuffer& b : buffers_) b.destroy(device);
    fontStaging_.destroy(device);
    imageStaging_.destroy(device);
    destroyPipelines(device);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    vkDestroyImageView(device, imagesView_, nullptr);
    vkDestroyImage(device, images_, nullptr);
    vkFreeMemory(device, imagesMemory_, nullptr);
    imagesView_ = VK_NULL_HANDLE;
    images_ = VK_NULL_HANDLE;
    imagesMemory_ = VK_NULL_HANDLE;
    vkDestroyImageView(device, spritesView_, nullptr);
    vkDestroyImage(device, sprites_, nullptr);
    vkFreeMemory(device, spritesMemory_, nullptr);
    spritesView_ = VK_NULL_HANDLE;
    sprites_ = VK_NULL_HANDLE;
    spritesMemory_ = VK_NULL_HANDLE;
    vkDestroyImageView(device, atlasView_, nullptr);
    vkDestroyImage(device, atlas_, nullptr);
    vkFreeMemory(device, atlasMemory_, nullptr);
    layout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    atlasView_ = VK_NULL_HANDLE;
    atlas_ = VK_NULL_HANDLE;
    atlasMemory_ = VK_NULL_HANDLE;
}

void HudRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void HudRenderer::upload(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, int target) {
    instances_.clear();
    for (const OverlayQuad& q : overlay.quads()) {
        // 0xRRGGBBAA -> bytes R, G, B, A in memory
        const uint32_t color = ((q.color >> 24) & 0xFF) | ((q.color >> 8) & 0xFF00) | ((q.color << 8) & 0xFF0000) |
                               ((q.color & 0xFF) << 24);
        instances_.push_back({.rect = {q.x, q.y, q.w, q.h}, .uv = {q.u0, q.v0, q.u1, q.v1}, .color = color, .angle = q.angle,
                              .squash = {q.squash, q.squashAngle}, .fadeX = q.fadeX, .radius = q.radius});
    }
    const int t = std::clamp(target, 0, kMaxTargets - 1);
    uploaded_[t] = buffers_[t].upload(ctx, frameSlot, std::as_bytes(std::span(instances_)));
}

void HudRenderer::draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t first, size_t count) {
    const int t = std::clamp(target, 0, kMaxTargets - 1);
    if (count == 0 || uploaded_[t] == VK_NULL_HANDLE) return;
    const PushConstants pc{
        .screen = {(float)screen.width, (float)screen.height},
        .srgbTarget = srgbTarget_ ? 1.0f : 0.0f,
    };
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set_, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &uploaded_[t], &offset);
    vkCmdDraw(cmd, 6, (uint32_t)count, 0, (uint32_t)first);
}
