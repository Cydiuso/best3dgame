#pragma once

#include <vulkan/vulkan.h>

class VulkanContext;

// Tiefenpuffer in Fenstergröße; wird mit der Swapchain neu erzeugt.
class DepthBuffer {
public:
    static VkFormat chooseFormat(VkPhysicalDevice gpu);

    void create(const VulkanContext& ctx, VkFormat format, VkExtent2D extent);
    void destroy(VkDevice device);

    VkImage     image() const { return image_; }
    VkImageView view() const { return view_; }
    VkFormat    format() const { return format_; }

private:
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView    view_ = VK_NULL_HANDLE;
    VkFormat       format_ = VK_FORMAT_UNDEFINED;
};
