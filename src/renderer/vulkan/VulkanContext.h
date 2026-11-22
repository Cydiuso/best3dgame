#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>

class Window;

// Instanz (+ Validation im Debug-Build), Surface, GPU-Auswahl und logisches Device mit einer Queue.
// Voraussetzung: Vulkan 1.3 mit Dynamic Rendering und Synchronization2. Kann die GPU Ray Queries
// (VK_KHR_ray_query + VK_KHR_acceleration_structure), werden sie mit aktiviert (für Raytracing-Schatten).
class VulkanContext {
public:
    VulkanContext() = default;
    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    void init(const Window& window);
    void destroy();

    VkInstance       instance() const { return instance_; }
    VkSurfaceKHR     surface() const { return surface_; }
    VkPhysicalDevice physicalDevice() const { return gpu_; }
    VkDevice         device() const { return device_; }
    VkQueue          queue() const { return queue_; }
    uint32_t         queueFamily() const { return queueFamily_; }
    int              validationErrorCount() const { return validationErrors_; }
    bool             rayQuerySupported() const { return rayQuery_; }
    // Grafik im Prozessor (teilt sich Speicher und Strom mit der CPU): das Spiel wählt dann sparsamere Stufen
    bool             integratedGpu() const { return integrated_; }
    // Handy-GPU, die das Bild kachelweise rechnet (Qualcomm Adreno, ARM Mali, Imagination PowerVR): das Spiel wählt
    // dort eigene Stufen (Game::chooseMobileGpuPreset) – jeder bildfüllende Durchgang und jedes Pixel kostet mehr
    bool             mobileGpu() const { return mobile_; }
    // VK_KHR_fragment_shading_rate (je Pipeline): der Fragment-Shader kann für 2x2 Pixel einmal laufen, während Kanten
    // und Tiefe in voller Auflösung bleiben (GraphicsPipelineDesc::coarseShading)
    bool             shadingRateSupported() const { return shadingRate_; }
    float           maxAnisotropy() const { return maxAnisotropy_; } // 1 = anisotrope Filterung nicht verfügbar

    // Speichertyp mit den gewünschten Eigenschaften (z. B. DEVICE_LOCAL) suchen
    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties) const;

    // Befehle aufzeichnen, abschicken und auf das Ende warten (für Uploads beim Laden)
    void immediateSubmit(const std::function<void(VkCommandBuffer)>& record) const;

private:
    void createInstance(const Window& window);
    void createSurface(const Window& window);
    void pickPhysicalDevice();
    void createDevice();

    static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                        VkDebugUtilsMessageTypeFlagsEXT type,
                                                        const VkDebugUtilsMessengerCallbackDataEXT* data, void* user);

    VkInstance               instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkSurfaceKHR             surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice         gpu_ = VK_NULL_HANDLE;
    VkDevice                 device_ = VK_NULL_HANDLE;
    VkQueue                  queue_ = VK_NULL_HANDLE;
    uint32_t                 queueFamily_ = 0;
    int                      validationErrors_ = 0;
    bool                     rayQuery_ = false;
    bool                     integrated_ = false;
    bool                     mobile_ = false;
    bool                     shadingRate_ = false;
    float                    maxAnisotropy_ = 1.0f;
};
