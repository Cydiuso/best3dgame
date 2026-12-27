#include "renderer/Renderer.h"

#include <cstring>
#include <fstream>
#include <vector>

#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Screenshot as BMP (developer tool, --screenshot)

using namespace renderer_detail;

void Renderer::recordScreenshotCopy(VkCommandBuffer cmd, VkImage image, VkImageLayout after) {
    const VkExtent2D extent = screenshotExtent_; // (of the image: the main window's or a further one's)
    // Cached: saveScreenshot reads every pixel, from memory without a cache that takes more than half a second
    screenshotBuffer_ = createBuffer(ctx_, (VkDeviceSize)extent.width * extent.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                     VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
    });
    const VkBufferImageCopy region{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {extent.width, extent.height, 1},
    };
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screenshotBuffer_.buffer, 1, &region);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .to = after,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = after == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ? VK_PIPELINE_STAGE_2_NONE
                                                             : VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = after == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ? VK_ACCESS_2_NONE
                                                              : VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
}

void Renderer::saveScreenshot() {
    VkDevice device = ctx_.device();
    if (captureSlot_ < 0) VK_CHECK(vkQueueWaitIdle(ctx_.queue())); // (else its picture is finished)

    const VkExtent2D extent = screenshotExtent_;
    const uint32_t w = extent.width, h = extent.height;
    const VkFormat format = swapchain_.format();
    const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;

    const uint8_t* src = nullptr;
    VK_CHECK(vkMapMemory(device, screenshotBuffer_.memory, 0, VK_WHOLE_SIZE, 0, (void**)&src));
    // First as RGBA (bytes R, G, B, A; rows from the top), as the swapchain image has it (sRGB-encoded)
    std::vector<uint32_t> rgba((size_t)w * h);
    for (size_t i = 0; i < rgba.size(); ++i) {
        const uint8_t* p = src + i * 4;
        const uint8_t r = bgra ? p[2] : p[0], b = bgra ? p[0] : p[2];
        rgba[i] = (uint32_t)r | ((uint32_t)p[1] << 8) | ((uint32_t)b << 16) | 0xFF000000u;
    }
    vkUnmapMemory(device, screenshotBuffer_.memory);
    destroyBuffer(device, screenshotBuffer_);

    if (captureRequested_) { // keep in memory (editor: thumbnails)
        capture_ = rgba;
        captureW_ = w;
        captureH_ = h;
        captureRequested_ = false;
        captureReady_ = true;
    }
    if (screenshotPath_.empty() || captureSlot_ >= 0) return; // (a file asked for meanwhile gets a picture of its own)

    // 24-bit BMP, rows from bottom to top, padded to 4 bytes
    const uint32_t rowSize = (w * 3 + 3) & ~3u;
    const uint32_t dataSize = rowSize * h;
    std::vector<uint8_t> file(54 + dataSize, 0);
    auto put32 = [&](size_t at, uint32_t v) { memcpy(&file[at], &v, 4); };
    file[0] = 'B';
    file[1] = 'M';
    put32(2, (uint32_t)file.size());
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);
    file[26] = 1;  // planes
    file[28] = 24; // bits per pixel
    put32(34, dataSize);
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t* row = rgba.data() + (size_t)(h - 1 - y) * w;
        uint8_t* dst = &file[54 + (size_t)y * rowSize];
        for (uint32_t x = 0; x < w; ++x) {
            dst[x * 3 + 0] = (uint8_t)(row[x] >> 16); // BMP: B, G, R
            dst[x * 3 + 1] = (uint8_t)(row[x] >> 8);
            dst[x * 3 + 2] = (uint8_t)row[x];
        }
    }
    if (std::ofstream out(screenshotPath_, std::ios::binary); out.write((const char*)file.data(), (std::streamsize)file.size())) {
        logInfo("Screenshot saved: {}", screenshotPath_);
    } else {
        logInfo("Could not save the screenshot: {}", screenshotPath_);
    }
    screenshotPath_.clear();
    screenshotWindow_ = -1;
}

bool Renderer::takeCapture(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height) {
    if (!captureReady_) return false;
    rgba.swap(capture_);
    width = captureW_;
    height = captureH_;
    captureReady_ = false;
    return true;
}
