#include "renderer/vulkan/Swapchain.h"

#include <algorithm>
#include <vector>

#include "core/Log.h"
#include "platform/Window.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

bool Swapchain::init(const VulkanContext& ctx, const Window& window, bool vsync, VkSurfaceKHR surface, bool nonBlocking) {
    ctx_ = &ctx;
    window_ = &window;
    surface_ = surface ? surface : ctx.surface();
    nonBlocking_ = nonBlocking;
    choosePresentMode(vsync);
    chooseFormat();
    return create();
}

void Swapchain::choosePresentMode(bool vsync) {
    // VSync: FIFO (always present). Without: present immediately (IMMEDIATE, can tear), otherwise MAILBOX (without
    // tearing, the newest finished image wins)
    presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    if (vsync && !nonBlocking_) return;
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(ctx_->physicalDevice(), surface_, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    vkGetPhysicalDeviceSurfacePresentModesKHR(ctx_->physicalDevice(), surface_, &n, modes.data());
    for (VkPresentModeKHR m : modes) {
        // Never waiting: the newest image wins (MAILBOX, no tearing) rather than presenting at once
        if (nonBlocking_ ? m == VK_PRESENT_MODE_MAILBOX_KHR || (m == VK_PRESENT_MODE_IMMEDIATE_KHR && presentMode_ == VK_PRESENT_MODE_FIFO_KHR)
                         : m == VK_PRESENT_MODE_IMMEDIATE_KHR || (m == VK_PRESENT_MODE_MAILBOX_KHR && presentMode_ == VK_PRESENT_MODE_FIFO_KHR))
            presentMode_ = m;
    }
}

void Swapchain::destroy() {
    if (!ctx_) return;
    destroyImageResources();
    if (swapchain_) vkDestroySwapchainKHR(ctx_->device(), swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
}

bool Swapchain::recreate() {
    vkDeviceWaitIdle(ctx_->device());
    return create();
}

bool Swapchain::fitsSurface() const {
    if (!swapchain_) return false;
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_->physicalDevice(), surface_, &caps) != VK_SUCCESS) return false;
    return caps.currentExtent.width == extent_.width && caps.currentExtent.height == extent_.height;
}

void Swapchain::chooseFormat() {
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_->physicalDevice(), surface_, &n, nullptr);
    if (n == 0) fatal("Surface has no formats.");
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_->physicalDevice(), surface_, &n, formats.data());

    auto srgb = std::ranges::find_if(formats, [](const VkSurfaceFormatKHR& f) {
        return (f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
               f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    format_ = srgb != formats.end() ? *srgb : formats[0];
}

void Swapchain::destroyImageResources() {
    VkDevice device = ctx_->device();
    for (VkImageView v : views_) vkDestroyImageView(device, v, nullptr);
    for (VkSemaphore s : renderDone_) vkDestroySemaphore(device, s, nullptr);
    views_.clear();
    renderDone_.clear();
    images_.clear();
}

bool Swapchain::create() {
    VkDevice device = ctx_->device();

    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_->physicalDevice(), surface_, &caps));

    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX) {
        // e.g. Wayland: the swapchain determines the size, so take the window size
        ext.width  = std::clamp((uint32_t)std::max(0, window_->clientWidth()), caps.minImageExtent.width, caps.maxImageExtent.width);
        ext.height = std::clamp((uint32_t)std::max(0, window_->clientHeight()), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    // If the display is rotated relative to the window (Android: phone built portrait, game landscape),
    // currentTransform reports a rotation by 90°/270°. Instead of drawing rotated ourselves ("pre-rotation") we draw in
    // window orientation and let the system rotate – simpler, costs a little performance when presenting. Whether
    // currentExtent then comes in display or window orientation depends on the device: what matters is how the window
    // lies (landscape or portrait)
    VkSurfaceTransformFlagBitsKHR transform = caps.currentTransform;
    rotatedByCompositor_ = false;
    if ((caps.currentTransform & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR)) &&
        (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)) {
        const bool windowWide = window_->clientWidth() > window_->clientHeight();
        if ((ext.width > ext.height) != windowWide) std::swap(ext.width, ext.height);
        transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        rotatedByCompositor_ = true;
    }
    if (ext.width == 0 || ext.height == 0) return false;
    logInfo("Swapchain: {} x {} (display reports {} x {}, rotation {:#x}, window {} x {}){}", ext.width, ext.height,
            caps.currentExtent.width, caps.currentExtent.height, (uint32_t)caps.currentTransform,
            window_->clientWidth(), window_->clientHeight(), rotatedByCompositor_ ? ", rotated by the system" : "");

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0) imageCount = std::min(imageCount, caps.maxImageCount);

    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & alpha)) {
        for (VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                              VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                                              VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
            if (caps.supportedCompositeAlpha & a) {
                alpha = a;
                break;
            }
    }

    VkSwapchainKHR old = swapchain_;
    const VkSwapchainCreateInfoKHR ci{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface_,
        .minImageCount = imageCount,
        .imageFormat = format_.format,
        .imageColorSpace = format_.colorSpace,
        .imageExtent = ext,
        .imageArrayLayers = 1,
        // TRANSFER_SRC for screenshots and the scene copy (water reflection without MSAA)
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                      (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT),
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = transform,
        .compositeAlpha = alpha,
        .presentMode = presentMode_, // default FIFO: VSync, always available
        .clipped = VK_TRUE,
        .oldSwapchain = old,
    };
    VK_CHECK(vkCreateSwapchainKHR(device, &ci, nullptr, &swapchain_));
    canCopyFrom_ = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;

    if (old) {
        destroyImageResources();
        vkDestroySwapchainKHR(device, old, nullptr);
    }
    extent_ = ext;

    uint32_t n = 0;
    vkGetSwapchainImagesKHR(device, swapchain_, &n, nullptr);
    images_.resize(n);
    vkGetSwapchainImagesKHR(device, swapchain_, &n, images_.data());

    views_.resize(n);
    renderDone_.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        const VkImageViewCreateInfo vi{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = images_[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = format_.format,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
        };
        VK_CHECK(vkCreateImageView(device, &vi, nullptr, &views_[i]));

        const VkSemaphoreCreateInfo si{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(device, &si, nullptr, &renderDone_[i]));
    }
    return true;
}
