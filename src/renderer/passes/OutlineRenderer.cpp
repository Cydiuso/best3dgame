#include "renderer/passes/OutlineRenderer.h"

#include "renderer/passes/PostShared.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

using namespace post_detail;

namespace {
const uint32_t kPostVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kOutlineFragSpv[] = {
#include "outline.frag.inc"
};
} // namespace

void OutlineRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    sampler_ = makeSampler(device, VK_FILTER_NEAREST); // covered or not: nothing to interpolate
    setLayout_ = makeImageSetLayout(device, 1);
    layout_ = createPipelineLayout(device, sizeof(PostConstants), setLayout_);
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &setLayout_,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &set_));
}

void OutlineRenderer::destroy(VkDevice device) {
    destroyPipelines(device);
    destroyTarget(device);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    pool_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    set_ = VK_NULL_HANDLE;
}

void OutlineRenderer::createTarget(const VulkanContext& ctx, VkFormat depthFormat, VkExtent2D extent) {
    extent_ = extent;
    mask_.create(ctx, depthFormat, extent, VK_SAMPLE_COUNT_1_BIT,
                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    writeImage(ctx.device(), set_, 0, sampler_, mask_.view());
}

void OutlineRenderer::destroyTarget(VkDevice device) { mask_.destroy(device); }

void OutlineRenderer::createPipelines(VkDevice device, VkFormat outputFormat) {
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kOutlineFragSpv,
        .layout = layout_,
        .target = {.color = outputFormat},
        .alphaBlend = true,
    });
}

void OutlineRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void OutlineRenderer::record(VkCommandBuffer cmd, VkExtent2D pixels, const Vec3& color, float width) const {
    PostConstants c; // meaning: outline.frag
    c.a[0] = color.x;
    c.a[1] = color.y;
    c.a[2] = color.z;
    c.a[3] = width;
    c.b[0] = 1.0f / (float)(pixels.width ? pixels.width : 1);
    c.b[1] = 1.0f / (float)(pixels.height ? pixels.height : 1);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set_, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof c, &c);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
