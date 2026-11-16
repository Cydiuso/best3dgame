#include "renderer/Renderer.h"

#include <cstring>
#include <fstream>
#include <vector>

#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Screenshot als BMP (Entwicklerwerkzeug, --screenshot)

using namespace renderer_detail;

void Renderer::recordScreenshotCopy(VkCommandBuffer cmd, VkImage image) {
    const VkExtent2D extent = swapchain_.extent();
    screenshotBuffer_ = createBuffer(ctx_, (VkDeviceSize)extent.width * extent.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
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
        .to = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_NONE,
        .dstAccess = 0,
    });
}

void Renderer::saveScreenshot() {
    VkDevice device = ctx_.device();
    VK_CHECK(vkQueueWaitIdle(ctx_.queue()));

    const VkExtent2D extent = swapchain_.extent();
    const uint32_t w = extent.width, h = extent.height;
    const VkFormat format = swapchain_.format();
    const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;

    const uint8_t* src = nullptr;
    VK_CHECK(vkMapMemory(device, screenshotBuffer_.memory, 0, VK_WHOLE_SIZE, 0, (void**)&src));

    // 24-Bit-BMP, Zeilen von unten nach oben, auf 4 Byte aufgefüllt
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
    file[26] = 1;  // Ebenen
    file[28] = 24; // Bit pro Pixel
    put32(34, dataSize);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = src + (size_t)(h - 1 - y) * w * 4;
        uint8_t* dst = &file[54 + (size_t)y * rowSize];
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* p = row + x * 4;
            dst[x * 3 + 0] = bgra ? p[0] : p[2];
            dst[x * 3 + 1] = p[1];
            dst[x * 3 + 2] = bgra ? p[2] : p[0];
        }
    }
    vkUnmapMemory(device, screenshotBuffer_.memory);
    destroyBuffer(device, screenshotBuffer_);

    if (std::ofstream out(screenshotPath_, std::ios::binary); out.write((const char*)file.data(), (std::streamsize)file.size())) {
        logInfo("Screenshot gespeichert: {}", screenshotPath_);
    } else {
        logInfo("Screenshot konnte nicht gespeichert werden: {}", screenshotPath_);
    }
    screenshotPath_.clear();
}
