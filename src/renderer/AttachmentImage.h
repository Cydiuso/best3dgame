#pragma once

#include <vulkan/vulkan.h>

class VulkanContext;

// Bild in Fenstergröße, in das nur gezeichnet wird: Tiefenpuffer oder MSAA-Farbziel.
// Wird mit der Swapchain (und beim Wechsel der MSAA-Stufe) neu erzeugt.
class AttachmentImage {
public:
    static VkFormat chooseDepthFormat(VkPhysicalDevice gpu);

    // usage: z. B. DEPTH_STENCIL_ATTACHMENT oder COLOR_ATTACHMENT | TRANSIENT_ATTACHMENT
    void create(const VulkanContext& ctx, VkFormat format, VkExtent2D extent, VkSampleCountFlagBits samples,
                VkImageUsageFlags usage, VkImageAspectFlags aspect);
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
