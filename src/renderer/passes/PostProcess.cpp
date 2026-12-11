#include "renderer/passes/PostProcess.h"

#include <algorithm>
#include <cstring>

#include "renderer/ColorGrading.h"
#include "renderer/passes/PostShared.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

using namespace post_detail;

namespace {

const uint32_t kPostVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kBloomDownFragSpv[] = {
#include "bloomdown.frag.inc"
};
const uint32_t kBloomUpFragSpv[] = {
#include "bloomup.frag.inc"
};
const uint32_t kCompositeFragSpv[] = {
#include "post.frag.inc"
};

constexpr VkFormat kBloomFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

} // namespace

void PostProcess::init(const VulkanContext& ctx, const std::array<GradingLut, kGradingMoods>& luts) {
    VkDevice device = ctx.device();
    linearSampler_ = makeSampler(device, VK_FILTER_LINEAR);
    nearestSampler_ = makeSampler(device, VK_FILTER_NEAREST);
    setLayout_ = makeImageSetLayout(device, kBindings);
    layout_ = createPipelineLayout(device, sizeof(PostConstants), setLayout_);

    constexpr uint32_t kSets = kLevels + 2;
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSets * kBindings};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSets,
        .poolSizeCount = 1,
        .pPoolSizes = &poolSize,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    VkDescriptorSetLayout layouts[kSets];
    std::fill(std::begin(layouts), std::end(layouts), setLayout_);
    VkDescriptorSet sets[kSets];
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = kSets,
        .pSetLayouts = layouts,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, sets));
    compositeSet_ = sets[0];
    std::copy(sets + 1, sets + kSets, sourceSets_);
    for (int i = 0; i < kGradingMoods; ++i) luts_[i] = createLut(ctx, luts[i]);
}

PostProcess::Lut PostProcess::createLut(const VulkanContext& ctx, const GradingLut& lut) {
    VkDevice device = ctx.device();
    Lut out;
    const uint32_t size = (uint32_t)lut.size;
    // UNORM instead of SRGB: the table holds sRGB values and should also be filtered between them in sRGB (the way
    // image editors mix colors); post.frag converts by itself
    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {size, size, size},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &info, nullptr, &out.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, out.image, &req);
    const VkMemoryAllocateInfo memInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &memInfo, nullptr, &out.memory));
    VK_CHECK(vkBindImageMemory(device, out.image, out.memory, 0));
    const VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = out.image,
        .viewType = VK_IMAGE_VIEW_TYPE_3D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &out.view));

    GpuBuffer staging = createBuffer(ctx, lut.rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    memcpy(mapped, lut.rgba.data(), lut.rgba.size());
    vkUnmapMemory(device, staging.memory);
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transition(cmd, out.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkBufferImageCopy region{
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageExtent = {size, size, size},
        };
        vkCmdCopyBufferToImage(cmd, staging.buffer, out.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        transition(cmd, out.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    destroyBuffer(device, staging);
    return out;
}

void PostProcess::destroy(VkDevice device) {
    destroyPipelines(device);
    destroyTargets(device);
    for (Lut& lut : luts_) {
        vkDestroyImageView(device, lut.view, nullptr);
        vkDestroyImage(device, lut.image, nullptr);
        vkFreeMemory(device, lut.memory, nullptr);
        lut = {};
    }
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroySampler(device, linearSampler_, nullptr);
    vkDestroySampler(device, nearestSampler_, nullptr);
    nearestSampler_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    linearSampler_ = VK_NULL_HANDLE;
}

void PostProcess::createTargets(const VulkanContext& ctx, VkExtent2D extent, VkImageView hdrView, bool nearest) {
    VkDevice device = ctx.device();
    extent_ = extent;
    VkExtent2D size = extent;
    for (int k = 0; k < kLevels; ++k) {
        size = {std::max(1u, (size.width + 1) / 2), std::max(1u, (size.height + 1) / 2)};
        levelExtent_[k] = size;
        levels_[k].create(ctx, kBloomFormat, size, VK_SAMPLE_COUNT_1_BIT,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    }
    // Make readable right away: the final pass reads level 0 also in frames without bloom (then with strength 0)
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        for (const AttachmentImage& level : levels_)
            transition(cmd, level.image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    // All sets get all bindings (valid, even if a shader only reads binding 0)
    auto fill = [&](VkDescriptorSet set, VkSampler sampler, VkImageView source) {
        writeImage(device, set, 0, sampler, source);
        writeImage(device, set, 1, linearSampler_, levels_[0].view());
        for (uint32_t i = 0; i < kGradingMoods; ++i) writeImage(device, set, 2 + i, linearSampler_, luts_[i].view);
    };
    // Linear: at the same size every window pixel hits exactly the center of its scene pixel (like nearest), at a lower
    // render resolution or a stretched editor image it is upscaled smoothly - or with hard edges for a pixel look
    fill(compositeSet_, nearest ? nearestSampler_ : linearSampler_, hdrView);
    fill(sourceSets_[0], linearSampler_, hdrView); // the 13 samples lie between the pixels
    for (int k = 0; k < kLevels; ++k) fill(sourceSets_[k + 1], linearSampler_, levels_[k].view());
}

void PostProcess::destroyTargets(VkDevice device) {
    for (AttachmentImage& level : levels_) level.destroy(device);
}

void PostProcess::createPipelines(VkDevice device, VkFormat outputFormat) {
    downPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kBloomDownFragSpv,
        .layout = layout_,
        .target = {.color = kBloomFormat},
    });
    // Add (premultiplied with alpha 0): the smaller level goes on top of what the larger one already has
    upPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kBloomUpFragSpv,
        .layout = layout_,
        .target = {.color = kBloomFormat},
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
    compositePipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kCompositeFragSpv,
        .layout = layout_,
        .target = {.color = outputFormat},
    });
}

void PostProcess::destroyPipelines(VkDevice device) {
    for (VkPipeline p : {downPipeline_, upPipeline_, compositePipeline_}) vkDestroyPipeline(device, p, nullptr);
    downPipeline_ = upPipeline_ = compositePipeline_ = VK_NULL_HANDLE;
}

void PostProcess::recordBloom(VkCommandBuffer cmd) {
    // Downsample: HDR image -> level 0 -> level 1 -> ...
    VkExtent2D sourceExtent = extent_;
    for (int k = 0; k < kLevels; ++k) {
        PostConstants c;
        c.a[0] = 1.0f / (float)sourceExtent.width;
        c.a[1] = 1.0f / (float)sourceExtent.height;
        c.a[2] = k == 0 ? 1.0f : 0.0f;
        c.b[0] = kBloomThreshold;
        c.b[1] = kBloomKnee;
        readToTarget(cmd, levels_[k].image());
        drawInto(cmd, levels_[k].view(), levelExtent_[k], VK_ATTACHMENT_LOAD_OP_DONT_CARE, downPipeline_, layout_,
                 sourceSets_[k], c);
        targetToRead(cmd, levels_[k].image());
        sourceExtent = levelExtent_[k];
    }
    // Upsample: add level k + 1 smoothly onto level k until level 0 has the glow of all levels
    for (int k = kLevels - 2; k >= 0; --k) {
        PostConstants c;
        c.a[0] = 1.0f / (float)levelExtent_[k + 1].width;
        c.a[1] = 1.0f / (float)levelExtent_[k + 1].height;
        c.a[2] = 1.0f;
        readToTarget(cmd, levels_[k].image());
        drawInto(cmd, levels_[k].view(), levelExtent_[k], VK_ATTACHMENT_LOAD_OP_LOAD, upPipeline_, layout_,
                 sourceSets_[k + 2], c);
        targetToRead(cmd, levels_[k].image());
    }
}

void PostProcess::recordComposite(VkCommandBuffer cmd, const CompositeSettings& s) {
    PostConstants c;
    // Level 0 holds the sum of all kLevels levels: divide by their count so the strength stays a share
    c.a[0] = s.bloom && !s.studio ? kBloomStrength / (float)kLevels : 0.0f;
    c.a[1] = s.studio ? 0.0f : kVignette;
    c.a[2] = s.grading ? 1.0f : 0.0f;
    c.a[3] = (float)s.view;
    c.b[0] = s.background.x;
    c.b[1] = s.background.y;
    c.b[2] = s.background.z;
    c.b[3] = s.studio ? 1.0f : 0.0f;
    c.c[0] = s.aspect;
    c.c[1] = s.golden;
    c.c[2] = s.night;
    // Distance to the neighboring pixel in the scene image (UV), for the sharpening
    c.d[0] = 1.0f / (float)std::max(1u, extent_.width);
    c.d[1] = 1.0f / (float)std::max(1u, extent_.height);
    c.d[2] = s.sharpen;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &compositeSet_, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof c, &c);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
