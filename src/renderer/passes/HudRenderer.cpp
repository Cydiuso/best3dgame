#include "renderer/passes/HudRenderer.h"

#include <algorithm>
#include <cmath>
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
const uint32_t kJoinedVertSpv[] = {
#include "hudjoined.vert.inc"
};
const uint32_t kJoinedFragSpv[] = {
#include "hudjoined.frag.inc"
};
const uint32_t kJoinedBehindFragSpv[] = {
#include "hudjoined.frag.behind.inc"
};

// must match the push_constant block in hud.vert/.frag and hudjoined.vert/.frag
struct PushConstants {
    float screen[2];
    float srgbTarget; // 1 = the target stores sRGB, linearize colors beforehand
    float behind; // only hudjoined.frag: the picture of the ground is as large as the screen: 1, smaller: 2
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
    createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, 1, film_, filmMemory_, filmView_);
    uploadWholeImage(ctx, film_, 1, &clear, sizeof(clear), false);
    imagesFull_ = filmFull_ = false;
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

    // Set 0, binding 0: the font atlas, binding 1: the image atlas, binding 2: the sprite atlas,
    // binding 3: the picture of a film (see hud.frag)
    const VkDescriptorSetLayoutBinding bindings[4] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 3, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 4,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    constexpr uint32_t kJoinedSets = kMaxTargets * DynamicBuffer::kMaxSlots;
    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * kJoinedSets}};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1 + kJoinedSets,
        .poolSizeCount = (uint32_t)std::size(poolSizes),
        .pPoolSizes = poolSizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const VkDescriptorSetAllocateInfo setAlloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &setAlloc, &set_));
    const VkDescriptorImageInfo imageDesc[4] = {
        {.sampler = sampler_, .imageView = atlasView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = sampler_, .imageView = imagesView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = sampler_, .imageView = spritesView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {.sampler = sampler_, .imageView = filmView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    VkWriteDescriptorSet writes[4];
    for (uint32_t b = 0; b < 4; ++b)
        writes[b] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set_,
            .dstBinding = b,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &imageDesc[b],
        };
    vkUpdateDescriptorSets(device, 4, writes, 0, nullptr);

    layout_ = createPipelineLayout(device, sizeof(PushConstants), setLayout_);

    // The joined quads: set 1 their pictures, lists and tiles, set 2 the picture of the ground (as the sets of ReliefRenderer)
    VkDescriptorSetLayoutBinding buffers[3];
    for (uint32_t b = 0; b < 3; ++b)
        buffers[b] = {.binding = b, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
                      .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo joinedInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = buffers};
    VK_CHECK(vkCreateDescriptorSetLayout(device, &joinedInfo, nullptr, &joinedLayout_));
    const VkDescriptorSetLayoutBinding picture{.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
                                               .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo pictureInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &picture};
    VK_CHECK(vkCreateDescriptorSetLayout(device, &pictureInfo, nullptr, &pictureLayout_));
    const VkDescriptorSetLayout sets[] = {setLayout_, joinedLayout_, pictureLayout_};
    joinedPipelineLayout_ = createPipelineLayout(device, sizeof(PushConstants), sets);
    for (auto& slots : joinedSets_)
        for (VkDescriptorSet& set : slots) {
            const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool_, .descriptorSetCount = 1,
                                                    .pSetLayouts = &joinedLayout_};
            VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &set));
        }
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

HudRenderer::FilmShare HudRenderer::queueFilm(const VulkanContext& ctx, std::span<const uint32_t> rgba, uint32_t width, uint32_t height) {
    if (width < 1 || height < 1 || width > kFilmWidth || height > kFilmHeight || rgba.size() != (size_t)width * height) return {};
    if (!filmFull_) { // the first film: its texture takes the place of the one texel
        VkDevice device = ctx.device();
        VK_CHECK(vkDeviceWaitIdle(device)); // frames in flight still have it in their set
        vkDestroyImageView(device, filmView_, nullptr);
        vkDestroyImage(device, film_, nullptr);
        vkFreeMemory(device, filmMemory_, nullptr);
        createImage(ctx, VK_FORMAT_R8G8B8A8_UNORM, kFilmWidth, film_, filmMemory_, filmView_, kFilmHeight);
        const std::vector<uint32_t> black((size_t)kFilmWidth * kFilmHeight, 0xFF000000u);
        uploadWholeImage(ctx, film_, kFilmWidth, black.data(), black.size() * sizeof(uint32_t), false, kFilmHeight);
        const VkDescriptorImageInfo info{.sampler = sampler_, .imageView = filmView_, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set_,
            .dstBinding = 3,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &info,
        };
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        filmFull_ = true;
    }
    queuedFilm_.assign(rgba.begin(), rgba.end()), queuedFilmWidth_ = width; // (a copy: its film may be gone before it is recorded)
    // (half a texel less: filtering must not reach what an earlier, larger film left beside it)
    return {((float)width - 0.5f) / (float)kFilmWidth, ((float)height - 0.5f) / (float)kFilmHeight};
}

void HudRenderer::recordFilm(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot) {
    if (queuedFilm_.empty()) return;
    const VkBuffer pixels = filmStaging_.upload(ctx, frameSlot, std::as_bytes(std::span(queuedFilm_)));
    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, // (the pictures on their way still read it)
        .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .image = film_,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                                      .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dependency);
    const VkBufferImageCopy region{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {queuedFilmWidth_, (uint32_t)(queuedFilm_.size() / queuedFilmWidth_), 1},
    };
    vkCmdCopyBufferToImage(cmd, pixels, film_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(cmd, &dependency);
    queuedFilm_ = {};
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
    GraphicsPipelineDesc joined{
        .vertexSpirv = kJoinedVertSpv,
        .fragmentSpirv = kJoinedFragSpv,
        .layout = joinedPipelineLayout_,
        .target = target,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    };
    joinedPipeline_ = createGraphicsPipeline(device, joined);
    joined.fragmentSpirv = kJoinedBehindFragSpv;
    joinedBehindPipeline_ = createGraphicsPipeline(device, joined);
}

void HudRenderer::destroy(VkDevice device) {
    dropStagedSprites(device);
    for (DynamicBuffer& b : buffers_) b.destroy(device);
    fontStaging_.destroy(device);
    imageStaging_.destroy(device);
    filmStaging_.destroy(device);
    destroyPipelines(device);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyPipelineLayout(device, joinedPipelineLayout_, nullptr);
    for (VkDescriptorSetLayout layout : {joinedLayout_, pictureLayout_}) vkDestroyDescriptorSetLayout(device, layout, nullptr);
    for (DynamicBuffer& buffer : joinedBuffers_) buffer.destroy(device);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    vkDestroyImageView(device, imagesView_, nullptr);
    vkDestroyImage(device, images_, nullptr);
    vkFreeMemory(device, imagesMemory_, nullptr);
    imagesView_ = VK_NULL_HANDLE;
    images_ = VK_NULL_HANDLE;
    imagesMemory_ = VK_NULL_HANDLE;
    vkDestroyImageView(device, filmView_, nullptr);
    vkDestroyImage(device, film_, nullptr);
    vkFreeMemory(device, filmMemory_, nullptr);
    film_ = VK_NULL_HANDLE, filmView_ = VK_NULL_HANDLE, filmMemory_ = VK_NULL_HANDLE;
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
    for (VkPipeline* pipeline : {&joinedPipeline_, &joinedBehindPipeline_}) vkDestroyPipeline(device, *pipeline, nullptr), *pipeline = VK_NULL_HANDLE;
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void HudRenderer::upload(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, VkExtent2D screen, int target) {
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
    join(ctx, frameSlot, overlay, screen, t);
}

// Finds the runs of large quads that lie over each other and prepares what hudjoined.frag reads of them
void HudRenderer::join(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, VkExtent2D screen, int target) {
    constexpr float kWorth = 1.5f; // screens covered by a run: with less, drawing one after the other is as fast
    constexpr uint32_t kTile = 96; // px
    const std::span<const OverlayQuad> quads = overlay.quads();
    std::vector<Run>& runs = runs_[target];
    runs.clear();
    pictures_.clear();
    list_.clear();
    tiles_.clear();
    const float width = (float)screen.width, height = (float)screen.height;
    if (screen.width == 0 || screen.height == 0) return;
    const auto wash = [](const OverlayQuad& q) { return q.u0 >= 0 && q.u0 < 1 && q.u0 == q.u1 && q.v0 == q.v1; }; // (the white block)
    const auto joins = [&](const OverlayQuad& q) { // a smooth sprite or plain color, upright or turned
        return (wash(q) || (std::min(q.u0, q.u1) >= 4 && std::max(q.u0, q.u1) < 5.5f)) && q.w > 0 && q.h > 0 && q.squash == 0 && q.radius == 0;
    };
    const auto covered = [&](const OverlayQuad& q) {
        return std::max(std::min(q.x + q.w, width) - std::max(q.x, 0.0f), 0.0f) * std::max(std::min(q.y + q.h, height) - std::max(q.y, 0.0f), 0.0f) / (width * height);
    };
    // Where something else comes between two quads: a map, the edge of a list that scrolls, the end of the picture
    cuts_.clear();
    for (const FlatLayer& layer : overlay.flats()) cuts_.push_back(layer.at);
    for (const Overlay::Clip& clip : overlay.clips()) cuts_.push_back(clip.at);
    cuts_.push_back(overlay.pictureEnd().quads);
    std::ranges::sort(cuts_);
    size_t cut = 0;
    for (size_t i = 0; i < quads.size();) {
        if (!joins(quads[i])) {
            ++i;
            continue;
        }
        while (cut < cuts_.size() && cuts_[cut] <= i) ++cut;
        const size_t limit = cut < cuts_.size() ? std::min(cuts_[cut], quads.size()) : quads.size();
        size_t end = i;
        float  area = 0;
        while (end < limit && joins(quads[end])) area += covered(quads[end++]);
        if (area >= kWorth) runs.push_back({.first = i, .count = end - i});
        i = end;
    }
    if (runs.empty()) return;

    for (Run& run : runs) {
        const uint32_t firstPicture = (uint32_t)pictures_.size();
        boxes_.clear();
        for (const OverlayQuad& q : quads.subspan(run.first, run.count)) {
            // (y points down: angle turns clockwise, as in hud.vert - and back here)
            const float c = std::cos(q.angle), s = std::sin(q.angle), x = q.x + 0.5f * q.w, y = q.y + 0.5f * q.h;
            const float halfX = 0.5f * (std::abs(c) * q.w + std::abs(s) * q.h), halfY = 0.5f * (std::abs(s) * q.w + std::abs(c) * q.h);
            boxes_.push_back({x - halfX, y - halfY, x + halfX, y + halfY});
            const bool sprite = !wash(q);
            const float du = q.u1 - q.u0, dv = q.v1 - q.v0;
            const auto channel = [&](int shift) {
                const float value = (float)((q.color >> shift) & 0xFF) / 255.0f;
                return shift > 0 && srgbTarget_ ? std::pow(value, 2.2f) : value;
            };
            // An upright quad begins and ends at the very pixels the rasterizer gives it (corners at 1/256 px), so two that meet
            // leave no row out and none twice; of a turned one only the place in it counts
            const auto edge = [](float at) { return std::floor(at * 256 + 0.5f) / 256; };
            pictures_.push_back({
                .across = {c / q.w, s / q.w, 0.5f - (x * c + y * s) / q.w, sprite ? q.fadeX : 0.0f},
                .down = {-s / q.h, c / q.h, 0.5f - (y * c - x * s) / q.h, sprite ? 1.0f : 0.0f},
                .uv = {q.u0 - 4, q.v0, du, dv},
                .color = {channel(24), channel(16), channel(8), channel(0)},
                .footprint = {(std::abs(c) + std::abs(s)) * std::abs(du) / q.w, (std::abs(c) + std::abs(s)) * std::abs(dv) / q.h, 0, 0},
                .edges = {edge(q.x), edge(q.y), edge(q.x + q.w), edge(q.y + q.h)},
            });
            if (q.angle != 0) pictures_.back().edges[2] = pictures_.back().edges[0] - 1;
        }
        run.firstTile = (uint32_t)tiles_.size();
        for (uint32_t ty = 0; ty < screen.height; ty += kTile)
            for (uint32_t tx = 0; tx < screen.width; tx += kTile) {
                const Tile tile{tx, ty, std::min(kTile, screen.width - tx), std::min(kTile, screen.height - ty), (uint32_t)list_.size(), 0};
                for (size_t i = 0; i < boxes_.size(); ++i)
                    if (const Box& b = boxes_[i]; b.x1 > (float)tx && b.x0 < (float)(tx + tile.w) && b.y1 > (float)ty && b.y0 < (float)(ty + tile.h))
                        list_.push_back(firstPicture + (uint32_t)i);
                if (list_.size() == tile.first) continue;
                tiles_.push_back(tile);
                tiles_.back().count = (uint32_t)list_.size() - tile.first;
            }
        run.tiles = (uint32_t)tiles_.size() - run.firstTile;
    }

    // All three in one buffer, each at an offset every GPU takes
    const std::span<const std::byte> parts[] = {std::as_bytes(std::span(pictures_)), std::as_bytes(std::span(list_)), std::as_bytes(std::span(tiles_))};
    size_t offsets[3], bytes = 0;
    for (int b = 0; b < 3; ++b) offsets[b] = bytes, bytes += (parts[b].size() + 255) & ~size_t(255);
    joined_.resize(bytes);
    for (int b = 0; b < 3; ++b) std::ranges::copy(parts[b], joined_.begin() + (ptrdiff_t)offsets[b]);
    const VkBuffer buffer = joinedBuffers_[target].upload(ctx, frameSlot, joined_);
    joinedNow_[target] = joinedSets_[target][frameSlot];
    VkDescriptorBufferInfo infos[3];
    VkWriteDescriptorSet   writes[3];
    for (uint32_t b = 0; b < 3; ++b) {
        infos[b] = {buffer, offsets[b], std::max<VkDeviceSize>(parts[b].size(), 16)};
        writes[b] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = joinedNow_[target], .dstBinding = b, .descriptorCount = 1,
                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &infos[b]};
    }
    vkUpdateDescriptorSets(ctx.device(), 3, writes, 0, nullptr);
}

void HudRenderer::draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t first, size_t count, const Behind& behind) {
    const int    t = std::clamp(target, 0, kMaxTargets - 1);
    const size_t end = first + count;
    for (const Run& run : runs_[t]) { // (a run lies whole in what is drawn at once: join)
        if (run.first < first || run.first + run.count > end || run.tiles == 0) continue;
        drawQuads(cmd, screen, t, first, run.first - first);
        first = run.first + run.count;
        const PushConstants pc{
            .screen = {(float)screen.width, (float)screen.height},
            .srgbTarget = srgbTarget_ ? 1.0f : 0.0f,
            .behind = behind.smaller ? 2.0f : 1.0f,
        };
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, behind.picture ? joinedBehindPipeline_ : joinedPipeline_);
        const VkDescriptorSet sets[] = {set_, joinedNow_[t], behind.picture};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, joinedPipelineLayout_, 0, behind.picture ? 3 : 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, joinedPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 6, run.tiles, 0, run.firstTile);
    }
    drawQuads(cmd, screen, t, first, end - first);
}

void HudRenderer::drawQuads(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t first, size_t count) {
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
