#include "renderer/lighting/SceneCopy.h"
#include "renderer/passes/CloudRenderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <thread>
#include <vector>

#include "core/Log.h"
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
const uint32_t kResolveFragSpv[] = {
#include "cloudresolve.frag.inc"
};
const uint32_t kCompositeFragSpv[] = {
#include "cloudcomposite.frag.inc"
};

constexpr int kNoiseSize = 128; // edge length of the 3D noise texture (texels)

// Tileable Worley noise ("cells"): distance to the nearest random point, points per cell of a grid with cells cells per
// edge; the grid repeats, so the texture does too (no seams when repeating).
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

// Tileable gradient noise (Perlin) -1..1, grid with cells cells per edge, repeats like worley()
float perlin(float x, float y, float z, int cells, uint32_t seed) {
    const float fx = x * (float)cells, fy = y * (float)cells, fz = z * (float)cells;
    const int ix = (int)std::floor(fx), iy = (int)std::floor(fy), iz = (int)std::floor(fz);
    const float rx = fx - (float)ix, ry = fy - (float)iy, rz = fz - (float)iz;
    // Gradient at a grid corner: one of the 12 edge directions of a cube
    auto corner = [&](int dx, int dy, int dz) {
        const int wx = ((ix + dx) % cells + cells) % cells, wy = ((iy + dy) % cells + cells) % cells;
        const int wz = ((iz + dz) % cells + cells) % cells;
        const int g = (int)(hashToUnit(wx, wy, seed + (uint32_t)wz * 7919u) * 12.0f) % 12;
        static constexpr float kGrad[12][3] = {{1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1},
                                               {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}};
        return kGrad[g][0] * (rx - (float)dx) + kGrad[g][1] * (ry - (float)dy) + kGrad[g][2] * (rz - (float)dz);
    };
    auto fade = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    const float u = fade(rx), v = fade(ry), w = fade(rz);
    const float x00 = lerp(corner(0, 0, 0), corner(1, 0, 0), u), x10 = lerp(corner(0, 1, 0), corner(1, 1, 0), u);
    const float x01 = lerp(corner(0, 0, 1), corner(1, 0, 1), u), x11 = lerp(corner(0, 1, 1), corner(1, 1, 1), u);
    return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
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

    // Set 2: 0 = depth of the scene, 1 = 3D noise, 2 = fine cloud image (read when blending), 3 = fine image of the
    // last frame and 4 = result of the rays (both read when upscaling)
    constexpr uint32_t kBindings = 5;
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
    const VkDescriptorImageInfo noiseInfo{repeatSampler_, noiseView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (VkDescriptorSet set : sets_) {
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1,
                                         .descriptorCount = 1,
                                         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         .pImageInfo = &noiseInfo};
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }
}

namespace {

// The texels of the noise texture (kNoiseSize^3, two channels). Costs about 0.25 s on all cores and needs no GPU.
std::vector<uint8_t> computeNoise() {
    // Two channels (Nubis, Schneider/Guerrilla):
    // R = billowy noise: inverted Worley in three sizes stacked (large billows, smaller ones inside) – eats details
    // into the edges (taken inverted: wispy edges)
    // G = base shape "Perlin-Worley": Perlin noise into which Worley billows are pressed – connected cloud bodies with
    // round bulges instead of single spheres
    const auto start = std::chrono::steady_clock::now();
    std::vector<uint8_t> texels((size_t)kNoiseSize * kNoiseSize * kNoiseSize * 2);
    std::vector<float> shape((size_t)kNoiseSize * kNoiseSize * kNoiseSize);
    const int threads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            for (int z = t; z < kNoiseSize; z += threads)
                for (int y = 0; y < kNoiseSize; ++y)
                    for (int x = 0; x < kNoiseSize; ++x) {
                        const float u = ((float)x + 0.5f) / kNoiseSize, v = ((float)y + 0.5f) / kNoiseSize;
                        const float w = ((float)z + 0.5f) / kNoiseSize;
                        const float billow = 0.625f * (1.0f - worley(u, v, w, 4, 11)) +
                                             0.25f * (1.0f - worley(u, v, w, 8, 23)) +
                                             0.125f * (1.0f - worley(u, v, w, 16, 37));
                        const size_t i = ((size_t)z * kNoiseSize + y) * kNoiseSize + x;
                        texels[i * 2] = (uint8_t)(std::clamp((billow - 0.25f) / 0.65f, 0.0f, 1.0f) * 255.0f + 0.5f);
                        const float p = 0.5f + 0.5f * (perlin(u, v, w, 4, 51) + 0.5f * perlin(u, v, w, 8, 52) +
                                                       0.25f * perlin(u, v, w, 16, 53));
                        const float cells = 0.625f * (1.0f - worley(u, v, w, 4, 61)) +
                                            0.25f * (1.0f - worley(u, v, w, 8, 62)) +
                                            0.125f * (1.0f - worley(u, v, w, 16, 63));
                        // Remap(perlin, 0, 1, worley, 1): where Worley billows are, the Perlin noise is raised
                        shape[i] = cells + std::clamp(p, 0.0f, 1.0f) * (1.0f - cells);
                    }
        });
    for (std::thread& t : pool) t.join();
    // Stretch the base shape to 0..1 so the cover works evenly in the shader. At the bottom 1 % may be cut off (there
    // is no cloud there anyway), not at the top: areas with exactly 1 would be smooth inside, without erosion
    std::vector<float> sorted = shape;
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 100, sorted.end());
    const float lo = sorted[sorted.size() / 100];
    const float hi = *std::max_element(shape.begin(), shape.end());
    for (size_t i = 0; i < shape.size(); ++i)
        texels[i * 2 + 1] = (uint8_t)(std::clamp((shape[i] - lo) / (hi - lo), 0.0f, 1.0f) * 255.0f + 0.5f);
    logInfo("Cloud noise in {:.0f} ms ({}³)", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(),
            kNoiseSize);
    return texels;
}

std::future<std::vector<uint8_t>> earlyNoise; // started by precompute(), taken by createNoise()

} // namespace

void CloudRenderer::precompute() {
    if (!earlyNoise.valid()) earlyNoise = std::async(std::launch::async, computeNoise);
}

void CloudRenderer::createNoise(const VulkanContext& ctx) {
    VkDevice device = ctx.device();

    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = VK_FORMAT_R8G8_UNORM,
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
        .format = VK_FORMAT_R8G8_UNORM,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &noiseView_));
}

void CloudRenderer::prepareWorld(const VulkanContext& ctx) {
    if (noiseFilled_) return;
    noiseFilled_ = true;
    VkDevice device = ctx.device();
    const std::vector<uint8_t> texels = earlyNoise.valid() ? earlyNoise.get() : computeNoise();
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
    // Rays at a quarter of the edge length, but at most maxMarchWidth_ wide (large windows: otherwise the computation
    // time would grow with the pixel count, about ~3 ms at 4K). The fine image is exactly twice as large (2x2 per ray).
    const uint32_t div = std::max(kMarchDownscale, (fullExtent.width + maxMarchWidth_ - 1) / maxMarchWidth_);
    marchExtent_ = {std::max(1u, (fullExtent.width + div - 1) / div), std::max(1u, (fullExtent.height + div - 1) / div)};
    extent_ = {marchExtent_.width * 2, marchExtent_.height * 2};
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (int k = 0; k < 2; ++k) {
        targets_[k].create(ctx, VK_FORMAT_R16G16B16A16_SFLOAT, extent_, VK_SAMPLE_COUNT_1_BIT, usage,
                           VK_IMAGE_ASPECT_COLOR_BIT);
        fresh_[k] = true;
    }
    march_.create(ctx, VK_FORMAT_R16G16B16A16_SFLOAT, marchExtent_, VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_COLOR_BIT);
    marchFresh_ = true;
    // Make readable right away: other passes (light shafts) bind the images also in frames without clouds. The content
    // stays invalid (fresh_), the transitions in recordMarch discard it.
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        for (AttachmentImage* image : {&targets_[0], &targets_[1], &march_})
            transition(cmd, image->image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    for (int k = 0; k < 2; ++k) {
        const VkDescriptorImageInfo depthInfo{nearestSampler_, sceneDepth, SceneCopy::kDepthLayout};
        const VkDescriptorImageInfo cloudInfo{clampSampler_, targets_[k].view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo historyInfo{clampSampler_, targets_[1 - k].view(),
                                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo marchInfo{clampSampler_, march_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        auto write = [&](uint32_t binding, const VkDescriptorImageInfo* info) {
            return VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets_[k],
                                        .dstBinding = binding, .descriptorCount = 1,
                                        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = info};
        };
        const VkWriteDescriptorSet writes[] = {write(0, &depthInfo), write(2, &cloudInfo), write(3, &historyInfo),
                                               write(4, &marchInfo)};
        vkUpdateDescriptorSets(ctx.device(), 4, writes, 0, nullptr);
    }
}

void CloudRenderer::destroyTarget(VkDevice device) {
    for (AttachmentImage& t : targets_) t.destroy(device);
    march_.destroy(device);
}

void CloudRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    marchPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kMarchFragSpv,
        .layout = layout,
        .target = {.color = VK_FORMAT_R16G16B16A16_SFLOAT},
    });
    resolvePipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFullscreenVertSpv,
        .fragmentSpirv = kResolveFragSpv,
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
    vkDestroyPipeline(device, resolvePipeline_, nullptr);
    vkDestroyPipeline(device, compositePipeline_, nullptr);
    marchPipeline_ = resolvePipeline_ = compositePipeline_ = VK_NULL_HANDLE;
}

// Draw a fullscreen triangle with pipeline into image (outside a render pass); afterwards it is readable
static void drawFullscreen(VkCommandBuffer cmd, VkPipelineLayout layout, VkPipeline pipeline, VkDescriptorSet set,
                           const AttachmentImage& image, VkExtent2D extent, bool fresh) {
    // Whoever read it in the last frame must be finished before it is written anew
    transition(cmd, image.image(), fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = image.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // every pixel is written
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &set, 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    transition(cmd, image.image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void CloudRenderer::recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout) {
    current_ = 1 - current_;
    // After creation the image of the last frame has no content: make it readable (the upscaling then does not use it,
    // FrameLight.cloudHistory.y = 0, see historyReady)
    if (fresh_[1 - current_]) {
        transition(cmd, targets_[1 - current_].image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        fresh_[1 - current_] = false;
    }
    drawFullscreen(cmd, layout, marchPipeline_, sets_[current_], march_, marchExtent_, marchFresh_);
    marchFresh_ = false;
    drawFullscreen(cmd, layout, resolvePipeline_, sets_[current_], targets_[current_], extent_, fresh_[current_]);
    fresh_[current_] = false;
}

void CloudRenderer::recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[current_], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
