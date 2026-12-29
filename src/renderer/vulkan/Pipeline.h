#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

// Layout with one push constant range for vertex and fragment shader and optionally one descriptor set (set 0)
VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes,
                                      VkDescriptorSetLayout setLayout = VK_NULL_HANDLE);
// As above, with several descriptor sets (set i = setLayouts[i]; none may be VK_NULL_HANDLE)
VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes,
                                      std::span<const VkDescriptorSetLayout> setLayouts);

// Layout of the vertex buffers (empty = no vertex buffer, the geometry is created in the shader)
struct VertexInputDesc {
    std::span<const VkVertexInputBindingDescription>   bindings;
    std::span<const VkVertexInputAttributeDescription> attributes;
};

// How the sun casts shadows: shader variant (*.inc without, *.sm.inc shadow maps, *.rt.inc ray tracing)
enum class ShadowMode : uint8_t { Off, Map, Ray };

// Picks the shader variant matching the shadow mode
inline std::span<const uint32_t> shaderFor(ShadowMode mode, std::span<const uint32_t> off,
                                           std::span<const uint32_t> map, std::span<const uint32_t> ray) {
    return mode == ShadowMode::Ray ? ray : mode == ShadowMode::Map ? map : off;
}

// Formats and sample count of the target being drawn into (must match the dynamic rendering)
struct TargetFormat {
    VkFormat              color = VK_FORMAT_UNDEFINED; // UNDEFINED = no color target (depth only, e.g. shadow maps)
    VkFormat              depth = VK_FORMAT_UNDEFINED; // to be given also without a depth test
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    ShadowMode            shadows = ShadowMode::Off;
    // Shader detail "simple" (weak GPUs, phone): specialization constant 1 (kSimpleShading in common.glsl) in vertex
    // and fragment shader – expensive details drop out when creating the pipeline, without separate shader variants
    bool                  simpleShading = false;
    // Draw cutouts (leaves) with a depth prepass (GraphicsPipelineDesc::depthEqual, TreeRenderer).
    // Always on, except for measuring (--prepass 0): Radeon 890M in fullscreen -2 ms, Adreno 750 trees 16 -> 7 ms
    bool                  depthPrepass = false;
    // Coarse shading allowed (Renderer: setting on and VulkanContext::shadingRateSupported): pipelines with
    // GraphicsPipelineDesc::coarseShading then run the fragment shader once per 2x2 pixels
    bool                  coarseShading = false;
    // Lean path for phone GPUs (Renderer::mobilePath): triangles count double there, hence e.g. real trees only up to
    // 70 m (TreeRenderer). The PC path stays untouched by this
    bool                  mobile = false;
};

struct GraphicsPipelineDesc {
    std::span<const uint32_t> vertexSpirv;   // compiled in via glslc -mfmt=num
    std::span<const uint32_t> fragmentSpirv; // empty = without a fragment shader (depth only)
    VkPipelineLayout          layout = VK_NULL_HANDLE;
    TargetFormat              target;
    VertexInputDesc           vertexInput;
    bool                      depthTest = false;
    bool                      depthWrite = false;
    bool                      cameraDepth = false; // a depth image without colors that the eye sees, not the sun: 1 = near wins
    // Depth prepass for cutouts (leaves): first only write the depth (colorWrite = false, cheap shader with discard),
    // then the color only where the depth matches exactly (depthEqual, shader without discard).
    // This way the expensive shader runs once per pixel instead of for each of the overlapping cards – with discard the
    // GPU cannot reject hidden pixels early (not at all on phone GPUs)
    bool                      colorWrite = true;
    bool                      depthEqual = false;
    // Fragment shader once per 2x2 pixels (only if target.coarseShading): triangle edges and depth test stay at full
    // resolution, only light and texture are computed more coarsely – hardly visible on dense phone displays. For
    // surfaces without discard (terrain, small details) and for the leaves after the depth prepass (which already fixed
    // the outlines at full resolution). Grass only in the lean phone path (a prepass would not pay off there)
    bool                      coarseShading = false;
    bool                      alphaBlend = false;
    // With alphaBlend: the color is already multiplied by alpha (target = color + target * (1 - alpha)). Allows
    // covering and glowing parts in one draw: alpha 0 only adds the color (glow)
    bool                      premultipliedAlpha = false;
    // With alphaBlend: alpha is the transmittance (target = color + target * alpha) – for precomputed layers like the
    // clouds that attenuate what lies behind and add their own light
    bool                      transmittanceBlend = false;
    // With MSAA: alpha determines how many samples a fragment covers (soft edges with cutout geometry like grass
    // blades). The fragment shader learns via specialization constant 0 whether that is active.
    bool                      alphaToCoverage = false;
    // Depth bias when drawing (shadow maps: shadow casters a bit away from the sun, against acne)
    float                     depthBiasConstant = 0.0f;
    float                     depthBiasSlope = 0.0f;
    // Depth beyond 0..1 is clamped instead of clipped (shadow maps: casters between the sun and the cascade, farther
    // than its depth range reaches, still cast shadows - at depth 0). Only if the GPU offers it (depthClampSupported)
    bool                      depthClamp = false;
    // Omit back faces (counter-clockwise = front). Off by default: most meshes are visible from both sides and flip the
    // normal in the shader. With culling: outlines as an "inverted hull" (toon.vert)
    VkCullModeFlags           cullMode = VK_CULL_MODE_NONE;
    // Specialization constant 2 of vertex and fragment shader (int): variant of the same shader in which whole branches
    // drop out when creating the pipeline (terrain: kTerrainZone). Needed because phone GPUs often compute branches per
    // pixel "flat" – both sides always, also the expensive one that almost never applies
    int32_t                   shaderVariant = 0;
};

// Triangle list (culling by desc.cullMode, otherwise none), viewport/scissor dynamic, dynamic rendering
VkPipeline createGraphicsPipeline(VkDevice device, const GraphicsPipelineDesc& desc);
