#include "renderer/vulkan/VulkanContext.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "core/Log.h"
#include "core/Text.h"
#include "platform/Window.h"
#include "renderer/vulkan/VkCheck.h"

// (for players: what they can do, not which feature is missing - dynamic rendering, synchronization2, clip distance)
std::string VulkanContext::noVulkan() {
    return tr("This program needs a graphics card with Vulkan 1.3, and this computer has none or its driver is too old. Install the newest "
              "driver from the website of its maker (NVIDIA, AMD or Intel) and start again.");
}

void VulkanContext::init(const Window& window) {
#ifdef _WIN32
    // (the library of Vulkan comes with the graphics driver and is only loaded now: CMakeLists.txt "DELAYLOAD")
    if (!LoadLibraryW(L"vulkan-1.dll")) fatalMessage(noVulkan());
#endif
    createInstance(window);
    createSurface(window);
    pickPhysicalDevice();
    createDevice();
}

void VulkanContext::destroy() {
    if (device_) vkDestroyDevice(device_, nullptr);
    if (instance_) {
        if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
        if (messenger_) {
            auto destroyMessenger = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
                instance_, "vkDestroyDebugUtilsMessengerEXT");
            if (destroyMessenger) destroyMessenger(instance_, messenger_, nullptr);
        }
        vkDestroyInstance(instance_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
    gpu_ = VK_NULL_HANDLE;
    surface_ = VK_NULL_HANDLE;
    messenger_ = VK_NULL_HANDLE;
    instance_ = VK_NULL_HANDLE;
}

uint32_t VulkanContext::findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties,
                                       VkMemoryPropertyFlags preferred) const {
    VkPhysicalDeviceMemoryProperties mem;
    vkGetPhysicalDeviceMemoryProperties(gpu_, &mem);
    if (const VkMemoryPropertyFlags all = properties | preferred; all != properties)
        for (uint32_t i = 0; i < mem.memoryTypeCount; ++i)
            if ((typeBits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & all) == all) return i;
    for (uint32_t i = 0; i < mem.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & properties) == properties) return i;
    fatal("No suitable GPU memory type found.");
}

void VulkanContext::immediateSubmit(const std::function<void(VkCommandBuffer)>& record) const {
    const VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = queueFamily_,
    };
    VkCommandPool pool;
    VK_CHECK(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool));

    const VkCommandBufferAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cmd;
    VK_CHECK(vkAllocateCommandBuffers(device_, &allocInfo, &cmd));

    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VK_CHECK(vkBeginCommandBuffer(cmd, &beginInfo));
    record(cmd);
    VK_CHECK(vkEndCommandBuffer(cmd));

    const VkCommandBufferSubmitInfo cmdInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cmd};
    const VkSubmitInfo2 submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdInfo,
    };
    VK_CHECK(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE));
    VK_CHECK(vkQueueWaitIdle(queue_));
    vkDestroyCommandPool(device_, pool, nullptr);
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanContext::debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                            VkDebugUtilsMessageTypeFlagsEXT,
                                                            const VkDebugUtilsMessengerCallbackDataEXT* data,
                                                            void* user) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++static_cast<VulkanContext*>(user)->validationErrors_;
    logInfo("[vulkan] {}", data->pMessage);
#ifdef _WIN32
    OutputDebugStringA(data->pMessage);
    OutputDebugStringA("\n");
#endif
    return VK_FALSE;
}

void VulkanContext::createInstance(const Window& window) {
    const VkApplicationInfo app{
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "best3dgame",
        .applicationVersion = 1,
        .apiVersion = VK_API_VERSION_1_3,
    };

    std::vector<const char*> exts = window.vulkanInstanceExtensions();
    std::vector<const char*> layers;
    bool validation = false;
#ifndef NDEBUG
    uint32_t n = 0;
    vkEnumerateInstanceLayerProperties(&n, nullptr);
    std::vector<VkLayerProperties> available(n);
    vkEnumerateInstanceLayerProperties(&n, available.data());
    validation = std::ranges::any_of(available, [](const VkLayerProperties& l) {
        return strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0;
    });
    if (validation) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    } else {
        logInfo("Note: VK_LAYER_KHRONOS_validation not found, without validation.");
    }
#endif

    const VkInstanceCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledLayerCount = (uint32_t)layers.size(),
        .ppEnabledLayerNames = layers.data(),
        .enabledExtensionCount = (uint32_t)exts.size(),
        .ppEnabledExtensionNames = exts.data(),
    };
    VkResult r = vkCreateInstance(&ci, nullptr, &instance_);
    if (r == VK_ERROR_INCOMPATIBLE_DRIVER) fatalMessage(noVulkan());
    VK_CHECK(r);

    if (validation) {
        auto createMessenger =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT");
        const VkDebugUtilsMessengerCreateInfoEXT mi{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity =
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
            .pfnUserCallback = &VulkanContext::debugCallback,
            .pUserData = this,
        };
        if (createMessenger) VK_CHECK(createMessenger(instance_, &mi, nullptr, &messenger_));
    }
}

void VulkanContext::createSurface(const Window& window) {
    surface_ = window.createVulkanSurface(instance_);
}

void VulkanContext::pickPhysicalDevice() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    if (n == 0) fatalMessage(noVulkan());
    std::vector<VkPhysicalDevice> gpus(n);
    vkEnumeratePhysicalDevices(instance_, &n, gpus.data());

    int bestScore = -1;
    for (VkPhysicalDevice gpu : gpus) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(gpu, &props);
        if (props.apiVersion < VK_API_VERSION_1_3) continue;

        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(gpu, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        vkEnumerateDeviceExtensionProperties(gpu, nullptr, &extCount, exts.data());
        bool hasSwapchain = std::ranges::any_of(exts, [](const VkExtensionProperties& e) {
            return strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
        });
        if (!hasSwapchain) continue;

        VkPhysicalDeviceVulkan13Features f13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 f2{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13};
        vkGetPhysicalDeviceFeatures2(gpu, &f2);
        if (!f13.dynamicRendering || !f13.synchronization2) continue;
        // Clip distance: the planar water reflection cuts off everything below the water surface (always present on
        // desktop GPUs)
        if (!f2.features.shaderClipDistance) continue;

        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> queues(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qCount, queues.data());
        int family = -1;
        for (uint32_t i = 0; i < qCount && family < 0; ++i) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface_, &present);
            if ((queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) family = (int)i;
        }
        if (family < 0) continue;

        int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 2
                  : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU   ? 1
                                                                                 : 0;
        if (score > bestScore) {
            bestScore = score;
            gpu_ = gpu;
            queueFamily_ = (uint32_t)family;
        }
    }
    if (!gpu_) fatalMessage(noVulkan());

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu_, &props);
    integrated_ = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    mobile_ = props.vendorID == 0x5143 || props.vendorID == 0x13B5 || props.vendorID == 0x1010; // Qualcomm, ARM, ImgTec
    // Anisotropic filtering (ground textures sharp instead of blurry at grazing angles) – present almost everywhere,
    // optional
    VkPhysicalDeviceFeatures baseFeatures;
    vkGetPhysicalDeviceFeatures(gpu_, &baseFeatures);
    if (baseFeatures.samplerAnisotropy) maxAnisotropy_ = std::min(props.limits.maxSamplerAnisotropy, 8.0f);
    // Depth clamp for the shadow maps (far casters such as mountains towards a low sun) – desktop GPUs have it, many
    // phones too; without it the casters beyond the depth range of a cascade are clipped as before
    depthClamp_ = baseFeatures.depthClamp == VK_TRUE;

    // Ray tracing (ray queries) is optional
    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> exts(extCount);
    vkEnumerateDeviceExtensionProperties(gpu_, nullptr, &extCount, exts.data());
    auto has = [&](const char* name) {
        return std::ranges::any_of(exts, [&](const VkExtensionProperties& e) { return strcmp(e.extensionName, name) == 0; });
    };
    if (has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && has(VK_KHR_RAY_QUERY_EXTENSION_NAME) &&
        has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME)) {
        VkPhysicalDeviceRayQueryFeaturesKHR rq{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR as{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rq};
        VkPhysicalDeviceVulkan12Features f12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &as};
        VkPhysicalDeviceFeatures2 f2{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12};
        vkGetPhysicalDeviceFeatures2(gpu_, &f2);
        rayQuery_ = rq.rayQuery && as.accelerationStructure && f12.bufferDeviceAddress;
    }
    // Shading rate per pipeline is optional
    if (has(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
        VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsr{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
        VkPhysicalDeviceFeatures2 f2{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &fsr};
        vkGetPhysicalDeviceFeatures2(gpu_, &f2);
        shadingRate_ = fsr.pipelineFragmentShadingRate;
    }
    logInfo("GPU: {}{}{}{}{}", props.deviceName, integrated_ ? " (integrated)" : "", mobile_ ? " (phone GPU)" : "",
            rayQuery_ ? " (ray tracing available)" : "", shadingRate_ ? " (shading rate selectable)" : "");
}

void VulkanContext::createDevice() {
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo qci{
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = queueFamily_,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };

    // Only append ray-tracing features if present
    VkPhysicalDeviceRayQueryFeaturesKHR rq{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
        .rayQuery = VK_TRUE,
    };
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext = &rq,
        .accelerationStructure = VK_TRUE,
    };
    VkPhysicalDeviceVulkan12Features f12{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = rayQuery_ ? &as : nullptr,
        .bufferDeviceAddress = rayQuery_ ? VK_TRUE : VK_FALSE,
    };
    VkPhysicalDeviceVulkan13Features f13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &f12,
        .shaderDemoteToHelperInvocation = VK_TRUE, // discard in shaders for Vulkan 1.3 (ray-tracing variants)
        .synchronization2 = VK_TRUE,
        .dynamicRendering = VK_TRUE,
    };

    VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsr{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR,
        .pNext = &f13,
        .pipelineFragmentShadingRate = VK_TRUE,
    };

    std::vector<const char*> exts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    if (shadingRate_) exts.push_back(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
    if (rayQuery_)
        exts.insert(exts.end(), {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME,
                                 VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME});
    VkPhysicalDeviceFeatures2 features{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = shadingRate_ ? (void*)&fsr : (void*)&f13,
        .features = {.depthClamp = depthClamp_ ? VK_TRUE : VK_FALSE,
                     .samplerAnisotropy = maxAnisotropy_ > 1.0f ? VK_TRUE : VK_FALSE,
                     .shaderClipDistance = VK_TRUE},
    };
    const VkDeviceCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &features,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qci,
        .enabledExtensionCount = (uint32_t)exts.size(),
        .ppEnabledExtensionNames = exts.data(),
    };
    VK_CHECK(vkCreateDevice(gpu_, &ci, nullptr, &device_));
    vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);
}
