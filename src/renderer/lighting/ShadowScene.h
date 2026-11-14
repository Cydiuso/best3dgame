#pragma once

#include <vulkan/vulkan.h>

#include <vector>

#include "renderer/vulkan/Buffer.h"
#include "renderer/MeshData.h"
#include "renderer/TreeData.h"

class VulkanContext;

// Szene für Raytracing-Schatten (shaders/shadow.glsl): Beschleunigungsstrukturen, gegen die die Fragment-Shader
// per Ray Query einen Strahl zur Sonne schießen.
//   - je Baummodell eine BLAS aus Rinde (undurchsichtig) und Laub (Karten; der Shader prüft an der Trefferstelle
//     das Blattmuster, damit Licht durch die Lücken fällt) – nahe Detailstufe – und eine für den Stumpf allein
//   - eine BLAS für das Gelände
//   - eine BLAS für die Spielerfiguren, jedes Frame neu
//   - darüber eine TLAS mit Gelände, allen Bäumen (als Instanzen ihres Modells) und den Figuren, jedes Frame neu
// Die Bäume wiegen sich im Wind nur im Bild, die Schattengeometrie steht still. Fallende Bäume kippen auch im
// Schatten, gefällte werfen nur noch den Schatten ihres Stumpfs.
// Je Frame in Flight gibt es eigene TLAS, Figuren-BLAS und Descriptor-Set.
class ShadowScene {
public:
    static constexpr int kSlots = 2; // = Frames in Flight des Renderers

    void init(const VulkanContext& ctx); // nur, wenn ctx.rayQuerySupported()
    void destroy(VkDevice device);

    // Set 0 der Szenen-Pipelines: TLAS, Baum-Vertices, Baum-Indizes
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Statische Geometrie ersetzen (wartet auf die GPU)
    void setTerrain(const VulkanContext& ctx, const MeshData& terrain);
    void setTrees(const VulkanContext& ctx, const TreeData& trees);

    // Baut Figuren-BLAS und TLAS für diesen Frame; vor vkCmdBeginRendering aufzeichnen. Der Slot muss frei sein
    // (Fence des Frames abgewartet).
    // Von dynamicObjects werfen nur die ersten shadowIndexCount Indizes Schatten (dahinter z. B. die Axt vor der
    // eigenen Kamera). Bäume nur bis kTreeRange um camera: weiter weg wirft ein Baum nur noch Pixel-Schatten, und
    // zehntausende Instanzen kosteten beim Bauen jedes Frames viele Millisekunden.
    static constexpr float kTreeRange = 300.0f;
    void build(const VulkanContext& ctx, VkCommandBuffer cmd, int slot, const MeshData* dynamicObjects,
               size_t shadowIndexCount, const TreeMotionTable& motions, const Vec3& camera);
    VkDescriptorSet descriptorSet(int slot) const { return slots_[slot].set; }

private:
    struct AccelStruct {
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        GpuBuffer                  buffer;
        VkDeviceAddress            address = 0;
        VkDeviceSize               capacity = 0;
    };
    struct Slot {
        AccelStruct tlas;
        uint32_t    tlasInstances = 0; // wofür die TLAS angelegt ist
        GpuBuffer   instances;         // VkAccelerationStructureInstanceKHR, für die CPU sichtbar
        void*       instancesMapped = nullptr;
        GpuBuffer   tlasScratch;

        AccelStruct dynamicBlas;
        GpuBuffer   dynamicVertices, dynamicIndices; // für die CPU sichtbar
        void*       verticesMapped = nullptr;
        void*       indicesMapped = nullptr;
        GpuBuffer   dynamicScratch;

        VkDescriptorSet set = VK_NULL_HANDLE;
        bool            descriptorsDirty = true;
    };

    AccelStruct createAccelStruct(const VulkanContext& ctx, VkAccelerationStructureTypeKHR type, VkDeviceSize size);
    void        destroyAccelStruct(VkDevice device, AccelStruct& as);
    // Baut eine BLAS sofort (beim Laden)
    AccelStruct buildStaticBlas(const VulkanContext& ctx, const std::vector<VkAccelerationStructureGeometryKHR>& geometries,
                                const std::vector<uint32_t>& primitiveCounts);
    void        buildDynamicBlas(const VulkanContext& ctx, VkCommandBuffer cmd, Slot& s, const MeshData& mesh,
                                 size_t indexCount);
    void        buildTlas(const VulkanContext& ctx, VkCommandBuffer cmd, Slot& s, const Vec3& camera, bool withDynamic,
                          const TreeMotionTable& motions);
    void        updateDescriptors(VkDevice device, Slot& s);
    VkDeviceSize alignScratch(VkDeviceSize size) const { return size + scratchAlignment_; }
    VkDeviceAddress scratchAddress(VkDevice device, const GpuBuffer& b) const;

    PFN_vkCreateAccelerationStructureKHR           createAs_ = nullptr;
    PFN_vkDestroyAccelerationStructureKHR          destroyAs_ = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR    buildSizes_ = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR        cmdBuild_ = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR asAddress_ = nullptr;
    VkDeviceSize                                   scratchAlignment_ = 256;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    GpuBuffer             dummy_; // Platzhalter, solange keine Bäume geladen sind

    GpuBuffer   terrainVertices_, terrainIndices_;
    AccelStruct terrainBlas_;

    GpuBuffer                treeVertices_, treeIndices_;
    std::vector<AccelStruct> treeBlas_;          // je Modell
    std::vector<AccelStruct> stumpBlas_;         // je Modell
    std::vector<float>       cutHeights_;        // je Modell
    std::vector<uint32_t>    leafFirstTriangle_; // je Modell, für den Shader (Instanz-Index)
    std::vector<TreePlacement> trees_;

    Slot slots_[kSlots];
};
