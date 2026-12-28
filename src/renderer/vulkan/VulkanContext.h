#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <string>

class Window;

// Instance (+ validation in the debug build), surface, GPU selection and logical device with one queue.
// Requirement: Vulkan 1.3 with dynamic rendering and synchronization2. If the GPU can do ray queries (VK_KHR_ray_query
// + VK_KHR_acceleration_structure), they are enabled too (for ray-traced shadows).
class VulkanContext {
public:
    VulkanContext() = default;
    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    void init(const Window& window);
    static std::string noVulkan(); // what is said when it cannot run here (translated)
    void destroy();

    VkInstance       instance() const { return instance_; }
    VkSurfaceKHR     surface() const { return surface_; }
    VkPhysicalDevice physicalDevice() const { return gpu_; }
    VkDevice         device() const { return device_; }
    VkQueue          queue() const { return queue_; }
    uint32_t         queueFamily() const { return queueFamily_; }
    int              validationErrorCount() const { return validationErrors_; }
    bool             rayQuerySupported() const { return rayQuery_; }
    // Graphics in the processor (shares memory and power with the CPU): the game then picks more economical levels
    bool             integratedGpu() const { return integrated_; }
    // Phone GPU that computes the image tile by tile (Qualcomm Adreno, ARM Mali, Imagination PowerVR): the game picks
    // its own levels there (Game::chooseMobileGpuPreset) – every screen-filling pass and every pixel costs more
    bool             mobileGpu() const { return mobile_; }
    // VK_KHR_fragment_shading_rate (per pipeline): the fragment shader can run once for 2x2 pixels while edges and
    // depth stay at full resolution (GraphicsPipelineDesc::coarseShading)
    bool             shadingRateSupported() const { return shadingRate_; }
    float           maxAnisotropy() const { return maxAnisotropy_; } // 1 = anisotropic filtering not available
    bool             depthClampSupported() const { return depthClamp_; }

    // Find a memory type with the requested properties (e.g. DEVICE_LOCAL), one with the preferred ones too if the GPU has it
    uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties, VkMemoryPropertyFlags preferred = 0) const;

    // Record commands, submit them and wait for the end (for uploads when loading)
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
    bool                     depthClamp_ = false; // depthClamp of the device features (shadow maps)
};
