#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

class VulkanContext;
class Window;

// Swapchain with image views and one "rendering finished" semaphore per image.
// The color format is chosen once and stays the same when recreating (pipelines depend on it).
class Swapchain {
public:
    Swapchain() = default;
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    // Returns false if the window currently has no area; then call recreate() later.
    // vsync = false: present images immediately (for measuring the frame rate), if possible
    // surface: of this window if it is not the main one (VulkanContext::surface). nonBlocking: never wait when
    // presenting (a further window that shows only the interface: a hidden one must not hold up the main window)
    bool init(const VulkanContext& ctx, const Window& window, bool vsync = true, VkSurfaceKHR surface = VK_NULL_HANDLE,
              bool nonBlocking = false);
    void destroy();

    // Waits for the GPU and recreates the swapchain (e.g. after a resize).
    bool recreate();
    // The surface still has the size of the images: a message about a new size of the window (one comes when it is
    // first shown) needs no new swapchain
    bool fitsSurface() const;
    // VSync on/off; applies from the next recreate()
    void setVsync(bool vsync) { choosePresentMode(vsync); }

    VkSwapchainKHR handle() const { return swapchain_; }
    VkFormat       format() const { return format_.format; }
    VkExtent2D     extent() const { return extent_; }
    // Images can be copied (TRANSFER_SRC): screenshots, reflections in the water without MSAA
    bool           canCopyFrom() const { return canCopyFrom_; }
    // The system rotates the image when presenting (Android: game landscape, display portrait). Then every present
    // reports VK_SUBOPTIMAL_KHR – that is expected and no reason to recreate the swapchain
    bool           rotatedByCompositor() const { return rotatedByCompositor_; }
    float          aspectRatio() const { return (float)extent_.width / (float)extent_.height; }

    VkImage     image(uint32_t i) const { return images_[i]; }
    VkImageView view(uint32_t i) const { return views_[i]; }
    VkSemaphore renderDone(uint32_t i) const { return renderDone_[i]; }

private:
    void choosePresentMode(bool vsync);
    void chooseFormat();
    bool create();
    void destroyImageResources();

    const VulkanContext*     ctx_ = nullptr;
    const Window*            window_ = nullptr;
    VkSurfaceKHR             surface_ = VK_NULL_HANDLE; // the surface it presents to
    bool                     nonBlocking_ = false;
    VkPresentModeKHR         presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    VkSurfaceFormatKHR       format_{};
    VkSwapchainKHR           swapchain_ = VK_NULL_HANDLE;
    VkExtent2D               extent_{};
    bool                     canCopyFrom_ = false;
    bool                     rotatedByCompositor_ = false;
    std::vector<VkImage>     images_;
    std::vector<VkImageView> views_;
    std::vector<VkSemaphore> renderDone_;
};
