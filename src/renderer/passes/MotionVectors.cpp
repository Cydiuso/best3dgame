#include "renderer/passes/MotionVectors.h"

#include "renderer/passes/PostShared.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

using namespace post_detail;

namespace {
const uint32_t kPostVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kMotionFragSpv[] = {
#include "motion.frag.inc"
};
const uint32_t kObjectVertSpv[] = {
#include "motionobject.vert.inc"
};
const uint32_t kObjectFragSpv[] = {
#include "motionobject.frag.inc"
};
const uint32_t kShowFragSpv[] = {
#include "motionshow.frag.inc"
};

// Must match shaders/motion.glsl
struct Whole {
    Mat4  back;
    float look[4] = {};
    float size[4] = {};
};
struct Object {
    Mat4 now, before;
};
static_assert(sizeof(Object) == 128, "no GPU has to offer more than 128 bytes of push constants");

constexpr VkShaderStageFlags kBothStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

void area(VkCommandBuffer cmd, VkExtent2D extent) {
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D   scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}
} // namespace

void MotionVectors::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    sampler_ = makeSampler(device, VK_FILTER_NEAREST);
    setLayout_ = makeImageSetLayout(device, 1);
    layout_ = createPipelineLayout(device, sizeof(Object), setLayout_);
    constexpr uint32_t kSets = 2 * DynamicBuffer::kMaxSlots;
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSets};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSets,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    const std::vector<VkDescriptorSetLayout> layouts(DynamicBuffer::kMaxSlots, setLayout_);
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = (uint32_t)layouts.size(),
        .pSetLayouts = layouts.data(),
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, depthSets_));
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, motionSets_));
}

void MotionVectors::destroy(VkDevice device) {
    for (auto& [stride, pipeline] : objectPipelines_) vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipeline(device, wholePipeline_, nullptr);
    vkDestroyPipeline(device, showPipeline_, nullptr);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    motion_.destroy(device);
    *this = {};
}

void MotionVectors::resize(const VulkanContext& ctx, VkExtent2D extent) {
    if (extent.width == extent_.width && extent.height == extent_.height) return;
    if (extent_.width) VK_CHECK(vkDeviceWaitIdle(ctx.device())); // (another size of the window: frames in flight still read it)
    motion_.destroy(ctx.device());
    motion_.create(ctx, kFormat, extent, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT);
    extent_ = extent;
    known_ = false;
}

VkPipeline MotionVectors::pipelineFor(VkDevice device, uint32_t stride) {
    for (const auto& [bytes, pipeline] : objectPipelines_)
        if (bytes == stride) return pipeline;
    const VkVertexInputBindingDescription   binding{.binding = 0, .stride = stride, .inputRate = VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription position{.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = 0};
    // The depth it is compared with is that of one sample beside the middle of the pixel: a little towards the eye
    const VkPipeline made = createGraphicsPipeline(device, {
        .vertexSpirv = kObjectVertSpv,
        .fragmentSpirv = kObjectFragSpv,
        .layout = layout_,
        .target = {.color = kFormat, .depth = depthFormat_},
        .vertexInput = {{&binding, 1}, {&position, 1}},
        .depthTest = true,
        .depthBiasConstant = 16.0f,
        .depthBiasSlope = 2.0f,
    });
    objectPipelines_.emplace_back(stride, made);
    return made;
}

void MotionVectors::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkFormat depthFormat,
                           const MotionPicture& picture, PixelOffset offset) {
    VkDevice device = ctx.device();
    if (!sampler_) init(ctx);
    resize(ctx, picture.extent);
    if (!wholePipeline_) {
        depthFormat_ = depthFormat;
        wholePipeline_ = createGraphicsPipeline(device, {.vertexSpirv = kPostVertSpv, .fragmentSpirv = kMotionFragSpv, .layout = layout_,
                                                         .target = {.color = kFormat, .depth = depthFormat_}});
    }
    reset_ = !known_;
    const Mat4& last = picture.same || reset_ ? picture.viewProj : before_;
    const float x = 2 * offset.x / (float)extent_.width, y = 2 * offset.y / (float)extent_.height; // clip space
    writeImage(device, depthSets_[frameSlot], 0, sampler_, picture.depth, kDepthLayout);

    transition(cmd, motion_.image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = motion_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // (every pixel is written)
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingAttachmentInfo depth{ // read only: the same image the shader reads
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = picture.depth,
        .imageLayout = kDepthLayout,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = VK_ATTACHMENT_STORE_OP_NONE,
    };
    const VkRenderingInfo pass{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = extent_},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &pass);
    area(cmd, extent_);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, wholePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &depthSets_[frameSlot], 0, nullptr);
    const Whole whole{.back = clipToBefore(last, shiftedClip(picture.viewProj, x, y)), .look = {x, y, picture.farStands ? 1.0f : 0.0f}};
    vkCmdPushConstants(cmd, layout_, kBothStages, 0, sizeof whole, &whole);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    if (!picture.same) { // (else nothing was drawn: what stood there before stays the picture before)
        history_.begin();
        const Mat4 now = shiftedClip(picture.viewProj, x, y), then = shiftedClip(last, x, y);
        uint32_t bound = 0;
        for (const MotionObject& one : picture.objects) {
            const std::optional<Mat4> was = history_.track(one.kind, one.place);
            if (!was || reset_ || std::equal(std::begin(was->m), std::end(was->m), std::begin(one.place.m))) continue;
            if (one.stride != bound) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineFor(device, bound = one.stride));
            const Object both{now * one.place, then * *was};
            vkCmdPushConstants(cmd, layout_, kBothStages, 0, sizeof both, &both);
            vkCmdBindVertexBuffers(cmd, 0, 1, &one.vertices, &one.vertexOffset);
            vkCmdBindIndexBuffer(cmd, one.indices, one.indexOffset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, one.count, 1, one.first, 0, 0);
        }
        before_ = picture.viewProj;
        known_ = true;
    }
    vkCmdEndRendering(cmd);
    transition(cmd, motion_.image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void MotionVectors::show(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkFormat target, VkExtent2D extent) {
    if (!motion_.image()) return;
    if (shownFormat_ != target) {
        if (showPipeline_) VK_CHECK(vkDeviceWaitIdle(ctx.device())); // (another format of the window)
        vkDestroyPipeline(ctx.device(), showPipeline_, nullptr);
        showPipeline_ = createGraphicsPipeline(ctx.device(), {.vertexSpirv = kPostVertSpv, .fragmentSpirv = kShowFragSpv, .layout = layout_,
                                                              .target = {.color = target}});
        shownFormat_ = target;
    }
    writeImage(ctx.device(), motionSets_[frameSlot], 0, sampler_, motion_.view());
    area(cmd, extent);
    const Whole whole{.size = {(float)extent_.width, (float)extent_.height}};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, showPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &motionSets_[frameSlot], 0, nullptr);
    vkCmdPushConstants(cmd, layout_, kBothStages, 0, sizeof whole, &whole);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
