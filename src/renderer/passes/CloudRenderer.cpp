#include "renderer/passes/CloudRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

#include "math/Noise.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kFullscreenVertSpv[] = {
#include "clouds.vert.inc"
};
const uint32_t kMarchFragSpv[] = {
#include "clouds.frag.inc"
};
const uint32_t kCompositeFragSpv[] = {
#include "cloudcomposite.frag.inc"
};

constexpr int kNoiseSize = 128; // Kantenlänge der 3D-Rauschtextur (Texel)

// Kachelbares Worley-Rauschen ("Zellen"): Abstand zum nächsten Zufallspunkt, Punkte je Zelle eines Gitters mit
// cells Zellen je Kante; das Gitter wiederholt sich, also auch die Textur (keine Nähte beim Wiederholen).
float worley(float x, float y, float z, int cells, uint32_t seed) {
    const float fx = x * (float)cells, fy = y * (float)cells, fz = z * (float)cells;
    const int ix = (int)std::floor(fx), iy = (int)std::floor(fy), iz = (int)std::floor(fz);
    float best = 1e9f;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int cx = ix + dx, cy = iy + dy, cz = iz + dz;
                const int wx = (cx % cells + cells) % cells, wy = (cy % cells + cells) % cells, wz = (cz % cells + cells) % cells;
                const uint32_t s = seed + (uint32_t)wz * 7919u;
                const float px = (float)cx + hashToUnit(wx, wy, s), py = (float)cy + hashToUnit(wx, wy, s + 1);
                const float pz = (float)cz + hashToUnit(wx, wy, s + 2);
                best = std::min(best, (px - fx) * (px - fx) + (py - fy) * (py - fy) + (pz - fz) * (pz - fz));
            }
    return std::sqrt(best);
}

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

VkSampler makeSampler(VkDevice device, VkFilter filter, VkSamplerAddressMode mode) {
    const VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = filter,
        .minFilter = filter,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = mode,
        .addressModeV = mode,
        .addressModeW = mode,
        .maxLod = 0,
    };
    VkSampler sampler;
    VK_CHECK(vkCreateSampler(device, &info, nullptr, &sampler));
    return sampler;
}

} // namespace

void CloudRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    repeatSampler_ = makeSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT);
    clampSampler_ = makeSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    nearestSampler_ = makeSampler(device, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    createNoise(ctx);

    // Set 2: 0 = Tiefe der Szene, 1 = 3D-Rauschen, 2 = Wolkenbild (beim Mischen gelesen), 3 = Wolkenbild des letzten
    // Frames (beim Rechnen gelesen)
    VkDescriptorSetLayoutBinding bindings[4];
    for (uint32_t i = 0; i < 4; ++i)
        bindings[i] = {.binding = i,
                       .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                       .descriptorCount = 1,
                       .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 4,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8};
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
    const VkDescriptorImageInfo noiseInfo{repeatSampler_, noiseView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (VkDescriptorSet set : sets_) {
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1,
                                         .descriptorCount = 1,
                                         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         .pImageInfo = &noiseInfo};
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }
}

void CloudRenderer::createNoise(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    // Bauschiges Rauschen: umgekehrtes Worley in drei Größen übereinander (große Ballen, darin kleinere)
    std::vector<uint8_t> texels((size_t)kNoiseSize * kNoiseSize * kNoiseSize);
    const int threads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            for (int z = t; z < kNoiseSize; z += threads)
                for (int y = 0; y < kNoiseSize; ++y)
                    for (int x = 0; x < kNoiseSize; ++x) {
                        const float u = ((float)x + 0.5f) / kNoiseSize, v = ((float)y + 0.5f) / kNoiseSize;
                        const float w = ((float)z + 0.5f) / kNoiseSize;
                        const float n = 0.625f * (1.0f - worley(u, v, w, 4, 11)) + 0.25f * (1.0f - worley(u, v, w, 8, 23)) +
                                        0.125f * (1.0f - worley(u, v, w, 16, 37));
                        const float value = std::clamp((n - 0.25f) / 0.65f, 0.0f, 1.0f);
                        texels[((size_t)z * kNoiseSize + y) * kNoiseSize + x] = (uint8_t)(value * 255.0f + 0.5f);
                    }
        });
    for (std::thread& t : pool) t.join();

    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = VK_FORMAT_R8_UNORM,
        .extent = {kNoiseSize, kNoiseSize, kNoiseSize},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &noiseImage_));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, noiseImage_, &req);
    const VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &noiseMemory_));
    VK_CHECK(vkBindImageMemory(device, noiseImage_, noiseMemory_, 0));
    const VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = noiseImage_,
        .viewType = VK_IMAGE_VIEW_TYPE_3D,
        .format = VK_FORMAT_R8_UNORM,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &noiseView_));

    GpuBuffer staging = createBuffer(ctx, texels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, texels.size(), 0, &mapped));
    memcpy(mapped, texels.data(), texels.size());
    vkUnmapMemory(device, staging.memory);
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transition(cmd, noiseImage_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkBufferImageCopy region{
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageExtent = {kNoiseSize, kNoiseSize, kNoiseSize},
        };
        vkCmdCopyBufferToImage(cmd, staging.buffer, noiseImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        transition(cmd, noiseImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    destroyBuffer(device, staging);
}

void CloudRenderer::destroy(VkDevice device) {
    destroyPipelines(device);
    destroyTarget(device);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroyImageView(device, noiseView_, nullptr);
    vkDestroyImage(device, noiseImage_, nullptr);
    vkFreeMemory(device, noiseMemory_, nullptr);
    for (VkSampler s : {repeatSampler_, clampSampler_, nearestSampler_}) vkDestroySampler(device, s, nullptr);
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    sets_[0] = sets_[1] = VK_NULL_HANDLE;
    noiseView_ = VK_NULL_HANDLE;
    noiseImage_ = VK_NULL_HANDLE;
    noiseMemory_ = VK_NULL_HANDLE;
    repeatSampler_ = clampSampler_ = nearestSampler_ = VK_NULL_HANDLE;
}

void CloudRenderer::createTarget(const VulkanContext& ctx, VkExtent2D fullExtent, VkImageView sceneDepth) {
    extent_ = {std::max(1u, (fullExtent.width + kDownscale - 1) / kDownscale),
               std::max(1u, (fullExtent.height + kDownscale - 1) / kDownscale)};
    for (int k = 0; k < 2; ++k) {
        targets_[k].create(ctx, VK_FORMAT_R16G16B16A16_SFLOAT, extent_, VK_SAMPLE_COUNT_1_BIT,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        fresh_[k] = true;
    }
    for (int k = 0; k < 2; ++k) {
        const VkDescriptorImageInfo depthInfo{nearestSampler_, sceneDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo cloudInfo{clampSampler_, targets_[k].view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo historyInfo{clampSampler_, targets_[1 - k].view(),
                                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets_[k], .dstBinding = 0, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &depthInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets_[k], .dstBinding = 2, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &cloudInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets_[k], .dstBinding = 3, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &historyInfo},
        };
        vkUpdateDescriptorSets(ctx.device(), 3, writes, 0, nullptr);
    }
}

void CloudRenderer::destroyTarget(VkDevice device) {
    for (AttachmentImage& t : targets_) t.destroy(device);
}

void CloudRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    marchPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kMarchFragSpv,
        .layout = layout,
        .target = {.color = VK_FORMAT_R16G16B16A16_SFLOAT},
    });
    compositePipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kCompositeFragSpv,
        .layout = layout,
        .target = target,
        .alphaBlend = true,
        .transmittanceBlend = true,
    });
}

void CloudRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, marchPipeline_, nullptr);
    vkDestroyPipeline(device, compositePipeline_, nullptr);
    marchPipeline_ = compositePipeline_ = VK_NULL_HANDLE;
}

void CloudRenderer::recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout) {
    current_ = 1 - current_;
    AttachmentImage& target = targets_[current_];
    AttachmentImage& history = targets_[1 - current_];
    // Nach dem Anlegen hat das Bild des letzten Frames keinen Inhalt: lesbar machen (der Shader nutzt es dann nicht,
    // FrameLight.cloudHistory.y = 0, siehe historyReady)
    if (fresh_[1 - current_]) {
        transition(cmd, history.image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    // Das Mischen und Rechnen des letzten Frames muss das Bild fertig gelesen haben, bevor es neu beschrieben wird
    transition(cmd, target.image(), fresh_[current_] ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    fresh_[current_] = false;
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // jedes Pixel wird geschrieben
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
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, marchPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[current_], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, target.image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void CloudRenderer::recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[current_], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
