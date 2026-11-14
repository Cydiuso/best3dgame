#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "math/Math.h"
#include "renderer/AttachmentImage.h"
#include "renderer/Buffer.h"

class VulkanContext;

// Rundumbild der Umgebung des Teichs als Würfeltextur ("Reflection Probe"): sechs Bilder (je 90° Blickwinkel:
// +X, -X, +Y, -Y, +Z, -Z) aus einem Punkt über der Teichmitte. Das Wasser liest daraus seine Spiegelung überall
// dort, wo die Spiegelung im Bildraum (SSR) nichts findet – etwa weil ein Blatt im Vordergrund die Uferbäume
// verdeckt. So entstehen keine Löcher mit nacktem Himmel.
//
// Gezeichnet wird mit denselben Pipelines wie das Hauptbild (gleiches Format, gleiche MSAA-Stufe; mit MSAA in ein
// kleines Multisample-Ziel und dann in die Würfelseite aufgelöst). Höchstens eine Seite pro Frame, und nur, wenn
// etwas veraltet ist (neue Welt, andere Einstellungen, ein Baum am Teich bewegt sich).
//
// Leistung: 6 × 256² Pixel (1,5 MB); eine Seite kostet etwa so viel wie ein kleines Bild ohne Figuren.
class ReflectionProbe {
public:
    static constexpr uint32_t kSize = 256; // Pixel pro Würfelseite
    static constexpr int      kFaces = 6;

    void init(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkSampleCountFlagBits samples);
    void destroy(VkDevice device);
    // Neue MSAA-Stufe: Zeichenziele neu anlegen (wartet nicht – der Renderer hat vorher auf die GPU gewartet)
    void setSamples(const VulkanContext& ctx, VkSampleCountFlagBits samples);

    // Aufnahmepunkt und Radius der Kugel, an der das Wasser seine Blickrichtung ausrichtet (Parallaxe). Nur
    // aufrufen, wenn die GPU nichts mehr liest (z. B. nach dem Hochladen einer Welt).
    void place(const Vec3& center, float radius);
    void invalidate() { dirtyFaces_ = (1u << kFaces) - 1; } // alle Seiten neu zeichnen
    bool hasDirtyFace() const { return dirtyFaces_ != 0 && placed_; }
    int  takeDirtyFace(); // nächste veraltete Seite, gilt danach als aktuell

    Mat4  faceViewProj(int face) const;
    Vec3  faceForward(int face) const; // Blickrichtung der Seite
    Vec3  center() const { return center_; }
    float radius() const { return radius_; }

    VkImage     cubeImage() const { return cube_; }
    VkImageView faceView(int face) const { return faceViews_[face]; }
    VkImageView cubeView() const { return cubeView_; }
    VkBuffer    dataBuffer() const { return data_.buffer; } // Uniform: vec4(Mitte xyz, Radius), siehe water.frag
    const AttachmentImage& msaaColor() const { return msaaColor_; } // nur mit MSAA
    const AttachmentImage& depth() const { return depth_; }

private:
    void createTargets(const VulkanContext& ctx, VkSampleCountFlagBits samples);

    VkImage         cube_ = VK_NULL_HANDLE;
    VkDeviceMemory  cubeMemory_ = VK_NULL_HANDLE;
    VkImageView     cubeView_ = VK_NULL_HANDLE;
    VkImageView     faceViews_[kFaces]{};
    VkFormat        colorFormat_ = VK_FORMAT_UNDEFINED, depthFormat_ = VK_FORMAT_UNDEFINED;
    AttachmentImage msaaColor_;
    AttachmentImage depth_;
    GpuBuffer       data_;
    void*           dataMapped_ = nullptr;
    Vec3            center_;
    float           radius_ = 1;
    uint32_t        dirtyFaces_ = 0;
    int             nextFace_ = 0; // reihum, damit bei Dauer-Aktualisierung jede Seite drankommt
    bool            placed_ = false;
};
