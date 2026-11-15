#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Buffer.h"

class VulkanContext;

// Rundumbild der Umgebung des Teichs als Würfeltextur ("Reflection Probe"): sechs Bilder (je 90° Blickwinkel:
// +X, -X, +Y, -Y, +Z, -Z) aus einem Punkt über der Teichmitte. Das Wasser liest daraus seine Spiegelung überall
// dort, wo die Spiegelung im Bildraum (SSR) nichts findet – etwa weil ein Blatt im Vordergrund die Uferbäume
// verdeckt. So entstehen keine Löcher mit nacktem Himmel.
//
// Zu jedem Pixel wird auch die Tiefe aufbewahrt (zweite Würfeltextur). So weiß das Wasser, wie weit jedes Ding vom
// Aufnahmepunkt entfernt ist, und kann den gespiegelten Strahl durch die Probe verfolgen – Bäume landen im
// Spiegelbild an ihrer wirklichen Stelle, egal ob nah am Ufer oder weit dahinter.
//
// Gezeichnet wird mit denselben Pipelines wie das Hauptbild (gleiches Format, gleiche MSAA-Stufe; mit MSAA in ein
// kleines Multisample-Ziel und dann in die Würfelseite aufgelöst). Höchstens eine Seite pro Frame, und nur, wenn
// etwas veraltet ist (neue Welt, andere Einstellungen, ein Baum am Teich bewegt sich).
//
// Leistung: 6 × 512² Pixel (Farbe 6 MB + Tiefe 6 MB); eine Seite kostet etwa so viel wie ein kleines Bild ohne Figuren.
class ReflectionProbe {
public:
    // Pixel pro Würfelseite. 512: mit 256 hatte das Spiegelbild am fernen Ufer treppige Kanten (die Tiefe der Probe
    // wird ungefiltert gelesen). Kostet ~12 MB statt ~3 MB und je neu gezeichneter Seite viermal so viele Pixel
    static constexpr uint32_t kSize = 512;
    static constexpr int      kFaces = 6;

    void init(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkSampleCountFlagBits samples);
    void destroy(VkDevice device);
    // Neue MSAA-Stufe: Zeichenziele neu anlegen (wartet nicht – der Renderer hat vorher auf die GPU gewartet)
    void setSamples(const VulkanContext& ctx, VkSampleCountFlagBits samples);

    // Aufnahmepunkt und Radius der Kugel, an der das Wasser seine Blickrichtung ausrichtet (Parallaxe). Nur
    // aufrufen, wenn die GPU nichts mehr liest (z. B. nach dem Hochladen einer Welt).
    void place(const Vec3& center, float radius);
    void invalidate() { dirtyFaces_ = (1u << kFaces) - 1; } // alle Seiten neu zeichnen
    void invalidateNext() { dirtyFaces_ |= 1u << nextFace_; } // die nächste Seite der Reihe nach neu zeichnen
    // Stufe der Wasserspiegelung für den Shader (Reflections in Renderer.h als Zahl). Nur aufrufen, wenn die GPU
    // nichts mehr liest.
    void setMode(int mode);
    bool hasDirtyFace() const { return dirtyFaces_ != 0 && placed_; }
    int  takeDirtyFace(); // nächste veraltete Seite, gilt danach als aktuell

    Mat4  faceViewProj(int face) const;
    Vec3  faceForward(int face) const; // Blickrichtung der Seite
    Vec3  center() const { return center_; }
    float radius() const { return radius_; }

    VkImage     cubeImage() const { return color_.image; }
    VkImageView faceView(int face) const { return color_.faceViews[face]; }
    VkImageView cubeView() const { return color_.cubeView; }
    VkImage     depthCubeImage() const { return depthCube_.image; }
    VkImageView depthFaceView(int face) const { return depthCube_.faceViews[face]; }
    VkImageView depthCubeView() const { return depthCube_.cubeView; }
    // Uniform: vec4(Mitte xyz, Radius), vec4(Nah-, Fernebene der Seiten in m, Spiegelungsstufe, 0) – water.frag
    VkBuffer    dataBuffer() const { return data_.buffer; }
    const AttachmentImage& msaaColor() const { return msaaColor_; } // nur mit MSAA
    const AttachmentImage& msaaDepth() const { return msaaDepth_; } // nur mit MSAA

private:
    struct Cube { // Bild mit 6 Ebenen: als Würfel lesbar, je Seite als 2D-Ziel beschreibbar
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    cubeView = VK_NULL_HANDLE;
        VkImageView    faceViews[kFaces]{};
    };
    static Cube createCube(const VulkanContext& ctx, VkFormat format, VkImageUsageFlags usage,
                           VkImageAspectFlags aspect);
    static void destroyCube(VkDevice device, Cube& cube);
    void        createTargets(const VulkanContext& ctx, VkSampleCountFlagBits samples);

    Cube            color_;
    Cube            depthCube_;
    VkFormat        colorFormat_ = VK_FORMAT_UNDEFINED, depthFormat_ = VK_FORMAT_UNDEFINED;
    AttachmentImage msaaColor_;
    AttachmentImage msaaDepth_;
    GpuBuffer       data_;
    void*           dataMapped_ = nullptr;
    Vec3            center_;
    float           radius_ = 1;
    int             mode_ = 2;
    uint32_t        dirtyFaces_ = 0;
    int             nextFace_ = 0; // reihum, damit bei Dauer-Aktualisierung jede Seite drankommt
    bool            placed_ = false;
};
