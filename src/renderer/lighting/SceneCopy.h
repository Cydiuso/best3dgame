#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Kopie des fertig gezeichneten undurchsichtigen Bildes (Farbe + Tiefe, je ein Abtastpunkt pro Pixel), die der
// Wasser-Shader für Spiegelungen im Bildraum (Screen Space Reflections) liest.
//
// Ablauf pro Frame (Renderer::recordCommands), wenn etwas die Kopie braucht (Wasser, Wolken, Verdeckung, Nebel ...):
//   1. Durchgang: alles Undurchsichtige. Mit MSAA werden Farbe und Tiefe am Ende hierher aufgelöst; ohne MSAA
//      zeichnet der Durchgang gleich in diese Bilder (kein Kopieren: im Vollbild sparte das ~1,5 ms je Frame auf
//      einer Radeon 890M)
//   2. Durchgang: Wasser, Wolken, Teilchen (lesen diese Kopie). Ohne MSAA ist sein Ziel das HDR-Bild, zuerst wird
//      die Farbe hierher übertragen (ssaoapply.frag, zugleich mit der Umgebungsverdeckung); die Tiefe dieser Kopie
//      dient ihm zugleich als Tiefenpuffer (nur lesend: kDepthLayout erlaubt beides)
// Zwischen den Frames liegt die Farbe im Layout SHADER_READ_ONLY_OPTIMAL, die Tiefe in kDepthLayout; anfangs ist
// die Tiefe "fern" (alles Himmel), damit ein Shader, der nie eine echte Kopie bekommt, einfach den Himmel spiegelt.
class SceneCopy {
public:
    // Layout der Tiefe, solange sie gelesen wird: im Shader und zugleich als (nicht beschriebener) Tiefenpuffer.
    // Alle Descriptor-Sets, die diese Tiefe lesen, müssen es angeben (Verdeckung, Wolken, Lichtstrahlen)
    static constexpr VkImageLayout kDepthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    void init(VkDevice device); // Sampler, Descriptor-Set-Layout, Pool und Set
    void destroy(VkDevice device);

    // Bilder in Fenstergröße; erneut aufrufen nach Größenänderung (vorher destroyImages)
    void createImages(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkExtent2D extent);
    void destroyImages(VkDevice device);

    const AttachmentImage& color() const { return color_; }
    const AttachmentImage& depth() const { return depth_; }

    // Reflection Probe ins Set eintragen (Binding 2 = Würfeltextur, 3 = Probe-Daten, 4 = Tiefe); einmal nach init
    void setProbe(VkDevice device, VkImageView cubeView, VkImageView depthCubeView, VkBuffer data);

    // Planare Spiegelung ins Set eintragen (Binding 5); nach jedem Neuerzeugen ihrer Bilder
    void setPlanar(VkDevice device, VkImageView view);

    // Set 2 des Wasser-Shaders: Binding 0 = Farbe, 1 = Tiefe, 2 = Probe, 3 = Probe-Daten, 4 = Probe-Tiefe,
    // 5 = planare Spiegelung (siehe water.frag)
    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    VkDescriptorSet       descriptorSet() const { return set_; }

private:
    AttachmentImage       color_;
    AttachmentImage       depth_;
    VkSampler             linearSampler_ = VK_NULL_HANDLE;  // Farbe: Wellen verzerren weich
    VkSampler             nearestSampler_ = VK_NULL_HANDLE; // Tiefe: nicht filtern (nicht jedes Format kann das)
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
};
