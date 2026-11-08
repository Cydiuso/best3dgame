#pragma once

#include <string>
#include <string_view>

#include "renderer/Camera.h"
#include "renderer/DepthBuffer.h"
#include "renderer/GrassRenderer.h"
#include "renderer/HudRenderer.h"
#include "renderer/Mesh.h"
#include "renderer/Overlay.h"
#include "renderer/SkyRenderer.h"
#include "renderer/Swapchain.h"
#include "renderer/VulkanContext.h"
#include "renderer/WorldRenderer.h"

class Window;

// Licht und Himmel (alle Farben linear)
struct Environment {
    Vec3 horizonColor; // auch Nebelfarbe
    Vec3 zenithColor;
    Vec3 sunDirection; // normiert, zeigt zur Sonne
};

// Alles, was das Spiel pro Frame an den Renderer übergibt
struct FrameData {
    Camera           camera;
    Environment      environment;
    float            time = 0;                   // Sekunden seit Start (Animationen)
    const MeshData*  dynamicObjects = nullptr;   // z. B. andere Spieler, in Weltkoordinaten
    const Overlay*   overlay = nullptr;          // 2D-Oberfläche (Menüs, HUD)
};

// Besitzt den Vulkan-Kontext, Swapchain, Tiefenpuffer und alle Zeichen-Passes; kümmert sich um Frames in Flight.
class Renderer {
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void init(const Window& window);
    void destroy();

    // Statische Welt-Meshes hochladen (beim Laden)
    void uploadWorld(const MeshData& terrain, const MeshData& objects, const MeshData& water);
    void uploadGrass(const GrassData& grass);

    void onWindowResized() { swapchainDirty_ = true; }
    void drawFrame(const FrameData& frame);

    // Speichert das nächste gezeichnete Bild als BMP (Entwicklerwerkzeug)
    void requestScreenshot(std::string path) { screenshotPath_ = std::move(path); }

    int validationErrorCount() const { return ctx_.validationErrorCount(); }

private:
    static constexpr int kFramesInFlight = 2;

    struct FrameResources {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkSemaphore     imageAcquired = VK_NULL_HANDLE;
        VkFence         inFlight = VK_NULL_HANDLE;
    };

    bool recreateSwapchain();
    void createFrameResources();
    void destroyFrameResources();
    void recordCommands(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame);
    void recordScreenshotCopy(VkCommandBuffer cmd, VkImage image);
    void saveScreenshot();

    VulkanContext    ctx_;
    Swapchain        swapchain_;
    DepthBuffer      depth_;
    VkFormat         depthFormat_ = VK_FORMAT_UNDEFINED;
    VkPipelineLayout sceneLayout_ = VK_NULL_HANDLE; // gemeinsam für Himmel und Welt

    SkyRenderer      sky_;
    WorldRenderer    world_;
    GrassRenderer    grass_;
    HudRenderer      hud_;

    VkCommandPool    commandPool_ = VK_NULL_HANDLE;
    FrameResources   frames_[kFramesInFlight];
    int              frameIndex_ = 0;
    bool             swapchainDirty_ = false;

    std::string      screenshotPath_;
    GpuBuffer        screenshotBuffer_; // nur während einer Aufnahme belegt
};
