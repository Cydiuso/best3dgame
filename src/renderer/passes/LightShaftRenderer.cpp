#include "renderer/lighting/SceneCopy.h"
#include "renderer/passes/LightShaftRenderer.h"

#include <algorithm>
#include <iterator>

#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kFullscreenVertSpv[] = {
#include "clouds.vert.inc"
};
const uint32_t kMaskFragSpv[] = {
#include "lightshaftmask.frag.inc"
};
const uint32_t kMarchFragSpv[] = {
#include "lightshafts.frag.inc"
};
const uint32_t kMarchFragSmSpv[] = {
#include "lightshafts.frag.sm.inc"
};
const uint32_t kMarchFragRtSpv[] = {
#include "lightshafts.frag.rt.inc"
};
const uint32_t kBlurFragSpv[] = {
#include "lightshaftblur.frag.inc"
};
const uint32_t kCompositeFragSpv[] = {
#include "lightshaftcomposite.frag.inc"
};

void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
                VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage,
        .srcAccessMask = srcAccess,
        .dstStageMask = dstStage,
        .dstAccessMask = dstAccess,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dep{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

VkSampler makeSampler(VkDevice device, VkFilter filter) {
    const VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = filter,
        .minFilter = filter,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .maxLod = 0,
    };
    VkSampler sampler;
    VK_CHECK(vkCreateSampler(device, &info, nullptr, &sampler));
    return sampler;
}

} // namespace

void LightShaftRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    linearSampler_ = makeSampler(device, VK_FILTER_LINEAR);
    nearestSampler_ = makeSampler(device, VK_FILTER_NEAREST);

    // Set 2: 0 = depth of the scene, 1 = cloud image (transmittance), 2 = light of the shafts (raw, read by the
    // smoothing), 3 = smoothed light (read by the blending), 4 = noise of the cloud shape (sun behind a cloud?), 5 =
    // sky mask, 6 = color of the scene copy (how bright the target already is, when blending)
    constexpr uint32_t kBindings = 7;
    VkDescriptorSetLayoutBinding bindings[kBindings];
    for (uint32_t i = 0; i < kBindings; ++i)
        bindings[i] = {.binding = i,
                       .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                       .descriptorCount = 1,
                       .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = kBindings,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kBindings};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const VkDescriptorSetLayout layouts[2] = {setLayout_, setLayout_};
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 2,
        .pSetLayouts = layouts,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, sets_));
}

void LightShaftRenderer::destroy(VkDevice device) {
    destroyPipelines(device);
    destroyTarget(device);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    for (VkSampler s : {linearSampler_, nearestSampler_}) vkDestroySampler(device, s, nullptr);
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    sets_[0] = sets_[1] = VK_NULL_HANDLE;
    linearSampler_ = nearestSampler_ = VK_NULL_HANDLE;
}

void LightShaftRenderer::createTarget(const VulkanContext& ctx, VkExtent2D fullExtent, VkImageView sceneDepth,
                                      VkImageView sceneColor, const VkImageView cloudViews[2], VkImageView noiseView,
                                      VkSampler noiseSampler) {
    const uint32_t div = std::max(kDownscale, (fullExtent.width + kMaxWidth - 1) / kMaxWidth);
    extent_ = {std::max(1u, (fullExtent.width + div - 1) / div), std::max(1u, (fullExtent.height + div - 1) / div)};
    for (AttachmentImage* image : {&raw_, &smooth_})
        image->create(ctx, VK_FORMAT_R16G16B16A16_SFLOAT, extent_, VK_SAMPLE_COUNT_1_BIT,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    mask_.create(ctx, VK_FORMAT_R16_SFLOAT, extent_, VK_SAMPLE_COUNT_1_BIT,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    // Make readable right away: the set is validly bound in frames without shafts too
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        for (AttachmentImage* image : {&mask_, &raw_, &smooth_})
            transition(cmd, image->image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    for (int k = 0; k < 2; ++k) {
        const VkDescriptorImageInfo depthInfo{nearestSampler_, sceneDepth, SceneCopy::kDepthLayout};
        const VkDescriptorImageInfo cloudInfo{linearSampler_, cloudViews[k], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo rawInfo{nearestSampler_, raw_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo smoothInfo{linearSampler_, smooth_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo noiseInfo{noiseSampler, noiseView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo maskInfo{linearSampler_, mask_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo colorInfo{nearestSampler_, sceneColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        auto write = [&](uint32_t binding, const VkDescriptorImageInfo* info) {
            return VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets_[k],
                                        .dstBinding = binding, .descriptorCount = 1,
                                        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = info};
        };
        const VkWriteDescriptorSet writes[] = {write(0, &depthInfo), write(1, &cloudInfo), write(2, &rawInfo),
                                               write(3, &smoothInfo), write(4, &noiseInfo), write(5, &maskInfo),
                                               write(6, &colorInfo)};
        vkUpdateDescriptorSets(ctx.device(), (uint32_t)std::size(writes), writes, 0, nullptr);
    }
}

void LightShaftRenderer::destroyTarget(VkDevice device) {
    mask_.destroy(device);
    raw_.destroy(device);
    smooth_.destroy(device);
}

void LightShaftRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    maskPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kMaskFragSpv,
        .layout = layout,
        .target = {.color = VK_FORMAT_R16_SFLOAT},
    });
    marchPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = shaderFor(target.shadows, kMarchFragSpv, kMarchFragSmSpv, kMarchFragRtSpv),
        .layout = layout,
        .target = {.color = VK_FORMAT_R16G16B16A16_SFLOAT},
    });
    blurPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kBlurFragSpv,
        .layout = layout,
        .target = {.color = VK_FORMAT_R16G16B16A16_SFLOAT},
    });
    // Added (premultiplied with alpha 0); how strongly is set by the shader by the brightness of the target – works
    // like a screen blend, otherwise the area around the sun would be a white surface without cloud detail
    compositePipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kCompositeFragSpv,
        .layout = layout,
        .target = target,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
}

void LightShaftRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, maskPipeline_, nullptr);
    vkDestroyPipeline(device, marchPipeline_, nullptr);
    vkDestroyPipeline(device, blurPipeline_, nullptr);
    vkDestroyPipeline(device, compositePipeline_, nullptr);
    maskPipeline_ = marchPipeline_ = blurPipeline_ = compositePipeline_ = VK_NULL_HANDLE;
}

void LightShaftRenderer::drawSmall(VkCommandBuffer cmd, VkPipelineLayout layout, const AttachmentImage& image,
                                   VkPipeline pipeline) {
    // Whoever read the image in the last frame or just now must be finished
    transition(cmd, image.image(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = image.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // every pixel is written
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = extent_},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{.width = (float)extent_.width, .height = (float)extent_.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent_};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[current_], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, image.image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void LightShaftRenderer::recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout, int cloudImage) {
    current_ = cloudImage & 1;
    drawSmall(cmd, layout, mask_, maskPipeline_);
    drawSmall(cmd, layout, raw_, marchPipeline_);
    drawSmall(cmd, layout, smooth_, blurPipeline_);
}

void LightShaftRenderer::recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[current_], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
