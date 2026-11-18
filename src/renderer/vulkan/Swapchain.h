#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

class VulkanContext;
class Window;

// Swapchain mit Image-Views und einem "Rendern fertig"-Semaphor pro Bild.
// Das Farbformat wird einmal gewählt und bleibt bei Neuerzeugung gleich (Pipelines hängen davon ab).
class Swapchain {
public:
    Swapchain() = default;
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    // Liefert false, wenn das Fenster gerade keine Fläche hat; dann später recreate() aufrufen.
    // vsync = false: Bilder sofort zeigen (zum Messen der Bildrate), falls möglich
    bool init(const VulkanContext& ctx, const Window& window, bool vsync = true);
    void destroy();

    // Wartet auf die GPU und erzeugt die Swapchain neu (z. B. nach Größenänderung).
    bool recreate();
    // VSync an/aus; gilt ab dem nächsten recreate()
    void setVsync(bool vsync) { choosePresentMode(vsync); }

    VkSwapchainKHR handle() const { return swapchain_; }
    VkFormat       format() const { return format_.format; }
    VkExtent2D     extent() const { return extent_; }
    // Bilder lassen sich kopieren (TRANSFER_SRC): Screenshots, Spiegelungen im Wasser ohne MSAA
    bool           canCopyFrom() const { return canCopyFrom_; }
    // Das System dreht das Bild beim Anzeigen (Android: Spiel quer, Display hochkant). Dann meldet jedes Present
    // VK_SUBOPTIMAL_KHR – das ist erwartet und kein Grund, die Swapchain neu anzulegen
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
