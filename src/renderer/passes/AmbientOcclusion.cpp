#include "renderer/passes/AmbientOcclusion.h"

#include <algorithm>
#include <cmath>

#include "renderer/Camera.h"
#include "renderer/lighting/SceneCopy.h"
#include "renderer/passes/PostShared.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

using namespace post_detail;

namespace {

const uint32_t kPostVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kFullscreenVertSpv[] = { // with the scene constants (sets 0/1 of the scene)
#include "clouds.vert.inc"
};
const uint32_t kSsaoFragSpv[] = {
#include "ssao.frag.inc"
};
const uint32_t kBlurFragSpv[] = {
#include "ssaoblur.frag.inc"
};
const uint32_t kApplyFragSpv[] = {
#include "ssaoapply.frag.inc"
};

// r = occlusion, g = distance (m): half float is enough (up to 65504 m, fading out starts at 90 m)
constexpr VkFormat kFormat = VK_FORMAT_R16G16_SFLOAT;

} // namespace

void AmbientOcclusion::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    linearSampler_ = makeSampler(device, VK_FILTER_LINEAR);
    nearestSampler_ = makeSampler(device, VK_FILTER_NEAREST);
    setLayout_ = makeImageSetLayout(device, 3);
    layout_ = createPipelineLayout(device, sizeof(PostConstants), setLayout_);
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * 3};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 3,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const VkDescriptorSetLayout layouts[3] = {setLayout_, setLayout_, setLayout_};
    VkDescriptorSet sets[3];
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 3,
        .pSetLayouts = layouts,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, sets));
    depthSet_ = sets[0];
    rawSet_ = sets[1];
    applySet_ = sets[2];
}

void AmbientOcclusion::destroy(VkDevice device) {
    destroyPipelines(device);
    destroyTargets(device);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    for (VkSampler s : {linearSampler_, nearestSampler_}) vkDestroySampler(device, s, nullptr);
    pool_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    linearSampler_ = nearestSampler_ = VK_NULL_HANDLE;
}

void AmbientOcclusion::createTargets(const VulkanContext& ctx, VkExtent2D extent, VkImageView sceneDepth,
                                     VkImageView sceneColor) {
    VkDevice device = ctx.device();
    fullExtent_ = extent;
    extent_ = {std::max(1u, (extent.width + 1) / 2), std::max(1u, (extent.height + 1) / 2)};
    for (AttachmentImage* image : {&raw_, &smooth_})
        image->create(ctx, kFormat, extent_, VK_SAMPLE_COUNT_1_BIT,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        for (AttachmentImage* image : {&raw_, &smooth_})
            transition(cmd, image->image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    // Never filter depth (not every format can do that, and averaged depths do not exist)
    const struct {
        VkDescriptorSet set;
        VkImageView     input;
    } sets[] = {{depthSet_, sceneDepth}, {rawSet_, raw_.view()}, {applySet_, smooth_.view()}};
    for (const auto& s : sets) {
        writeImage(device, s.set, 0, nearestSampler_, s.input,
                   s.input == sceneDepth ? SceneCopy::kDepthLayout : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        writeImage(device, s.set, 1, nearestSampler_, sceneDepth, SceneCopy::kDepthLayout);
        writeImage(device, s.set, 2, linearSampler_, sceneColor);
    }
}

void AmbientOcclusion::destroyTargets(VkDevice device) {
    raw_.destroy(device);
    smooth_.destroy(device);
}

void AmbientOcclusion::createPipelines(VkDevice device, VkPipelineLayout applyLayout, const TargetFormat& target) {
    ssaoPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kSsaoFragSpv,
        .layout = layout_,
        .target = {.color = kFormat},
    });
    blurPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kBlurFragSpv,
        .layout = layout_,
        .target = {.color = kFormat},
    });
    // Multiply via the premultiplied blend: color 0, alpha = 1 - occlusion -> target * occlusion.
    // Without depth test (fullscreen), with the depth format of the current pass
    applyPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kApplyFragSpv,
        .layout = applyLayout,
        .target = {target.color, target.depth, target.samples, ShadowMode::Off},
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
    // Without MSAA: the same shader transfers the color of the scene copy into the HDR image and includes the occlusion
    // right away (FrameLight.debug.z) – without blending, every pixel is written
    transferPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kApplyFragSpv,
        .layout = applyLayout,
        .target = {target.color, target.depth, target.samples, ShadowMode::Off},
    });
}

void AmbientOcclusion::destroyPipelines(VkDevice device) {
    for (VkPipeline p : {ssaoPipeline_, blurPipeline_, applyPipeline_, transferPipeline_})
        vkDestroyPipeline(device, p, nullptr);
    ssaoPipeline_ = blurPipeline_ = applyPipeline_ = transferPipeline_ = VK_NULL_HANDLE;
}

void AmbientOcclusion::record(VkCommandBuffer cmd, const Camera& camera, float aspect) {
    const float tanY = std::tan(radians(camera.fovYDegrees) * 0.5f);
    PostConstants c;
    c.a[0] = tanY * aspect;
    c.a[1] = tanY;
    c.a[2] = camera.zNear;
    c.a[3] = camera.zFar;
    c.b[0] = 1.0f / (float)fullExtent_.width;
    c.b[1] = 1.0f / (float)fullExtent_.height;
    c.b[2] = kRadius;
    c.b[3] = kMaxScreen;
    c.c[0] = kFadeStart;
    c.c[1] = kFadeEnd;
    readToTarget(cmd, raw_.image());
    drawInto(cmd, raw_.view(), extent_, VK_ATTACHMENT_LOAD_OP_DONT_CARE, ssaoPipeline_, layout_, depthSet_, c);
    targetToRead(cmd, raw_.image());

    PostConstants blur;
    blur.b[0] = 1.0f / (float)extent_.width;
    blur.b[1] = 1.0f / (float)extent_.height;
    readToTarget(cmd, smooth_.image());
    drawInto(cmd, smooth_.view(), extent_, VK_ATTACHMENT_LOAD_OP_DONT_CARE, blurPipeline_, layout_, rawSet_, blur);
    targetToRead(cmd, smooth_.image());
}

void AmbientOcclusion::recordApply(VkCommandBuffer cmd, VkPipelineLayout applyLayout, bool transfer) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, transfer ? transferPipeline_ : applyPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, applyLayout, 2, 1, &applySet_, 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
