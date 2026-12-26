// A ground of pixels in depth on the GPU (see ReliefRenderer.h)
#include "renderer/passes/ReliefRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <span>

#include "core/Log.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

#include <cstdlib>
static int dbgFlags() { static const int f = std::getenv("B3D_R") ? std::atoi(std::getenv("B3D_R")) : 0; return f; }
namespace {

const uint32_t kVertSpv[] = {
#include "relief.vert.inc"
};
const uint32_t kCasterSpv[] = {
#include "relief.vert.caster.inc"
};
const uint32_t kFragSpv[] = {
#include "relief.frag.inc"
};
const uint32_t kCopyVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kCopyFragSpv[] = {
#include "reliefcopy.frag.inc"
};

constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_SRGB; // (samples are averaged in linear light)
constexpr float    kFront = 4.0f;                            // m in front of the plane: nothing stands nearer to the eye
constexpr int      kMaxScorched = 48;
constexpr uint64_t kKeep = DynamicBuffer::kMaxSlots + 2;     // pictures until a mesh nobody shows is freed

// must match the block Relief of relief.glsl (std140)
struct ReliefBlock {
    Mat4  shadow;
    float place[4], eye[4], sunDirection[4], sunColor[4], skyColor[4], groundColor[4];
    float rock[4], rockLow[4], groove[4], wet[4], cover[4], coverDry[4];
    float heights[4], extent[4], haze[4];
    float scorched[kMaxScorched][4];
    float lampPlace[FlatLayer::kMaxLights][4];
    float lampColor[FlatLayer::kMaxLights][4];
};
static_assert(sizeof(ReliefBlock) == 64 + 15 * 16 + (kMaxScorched + 2 * FlatLayer::kMaxLights) * 16);

void put(float (&to)[4], const Vec3& v, float w) { to[0] = v.x, to[1] = v.y, to[2] = v.z, to[3] = w; }

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(ReliefVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(ReliefVertex, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R8G8B8A8_SNORM, .offset = (uint32_t)offsetof(ReliefVertex, normal)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(ReliefVertex, color)},
    {.location = 3, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(ReliefVertex, extra)},
};

void barrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
             VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 b{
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
        .subresourceRange = {.aspectMask = aspect, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cmd, &dep);
}
constexpr VkPipelineStageFlags2 kDepthStages =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
constexpr VkAccessFlags2 kDepthAccess =
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

} // namespace

void ReliefRenderer::init(const VulkanContext& ctx) {
    ready_ = true;
    VkDevice device = ctx.device();
    VkPhysicalDeviceProperties gpu;
    vkGetPhysicalDeviceProperties(ctx.physicalDevice(), &gpu);
    const VkSampleCountFlags both = gpu.limits.framebufferColorSampleCounts & gpu.limits.framebufferDepthSampleCounts;
    sampleCount_ = both & VK_SAMPLE_COUNT_4_BIT ? VK_SAMPLE_COUNT_4_BIT : both & VK_SAMPLE_COUNT_2_BIT ? VK_SAMPLE_COUNT_2_BIT : VK_SAMPLE_COUNT_1_BIT;
    if (dbgFlags() & 2) sampleCount_ = VK_SAMPLE_COUNT_2_BIT;
    if (dbgFlags() & 32) sampleCount_ = VK_SAMPLE_COUNT_1_BIT;
    depthFormat_ = AttachmentImage::chooseDepthFormat(ctx.physicalDevice());
    shadow_.create(ctx, depthFormat_, {kShadowSize, kShadowSize}, VK_SAMPLE_COUNT_1_BIT,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .compareEnable = VK_TRUE,
        .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
    };
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &shadowSampler_));
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_NEAREST;
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &copySampler_));
    samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &noiseSampler_));

    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)std::size(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorSetLayoutBinding picture{.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &picture;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &copySetLayout_));
    constexpr uint32_t kSets = kMaxTargets * DynamicBuffer::kMaxSlots;
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kSets},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kSets + kMaxTargets},
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSets + kMaxTargets,
        .poolSizeCount = (uint32_t)std::size(sizes),
        .pPoolSizes = sizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    auto allocate = [&](VkDescriptorSetLayout of, VkDescriptorSet& set) {
        const VkDescriptorSetAllocateInfo info{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &of,
        };
        VK_CHECK(vkAllocateDescriptorSets(device, &info, &set));
    };
    for (auto& ofTarget : sets_)
        for (VkDescriptorSet& set : ofTarget) allocate(setLayout_, set);
    for (Target& t : targets_) allocate(copySetLayout_, t.copy);
    layout_ = createPipelineLayout(device, 0, setLayout_);
    copyLayout_ = createPipelineLayout(device, sizeof(float), copySetLayout_);
    blocks_.assign(kMaxTargets, DynamicBuffer{VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT});

    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = {.color = kPictureFormat, .depth = depthFormat_, .samples = sampleCount_},
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        .shaderVariant = 1, // (kDetail of reliefrock.glsl)
    });
    shadowPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kCasterSpv,
        .layout = layout_,
        .target = {.depth = depthFormat_},
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
        .depthClamp = ctx.depthClampSupported(),
    });
    setTarget(device, screenTarget_, srgb_);
    logInfo("Ground in depth: {} samples per pixel, shadows {} x {}", (int)sampleCount_, kShadowSize, kShadowSize);
}

void ReliefRenderer::uploadNoise(const VulkanContext& ctx, VkCommandBuffer cmd) {
    noiseReady_ = true;
    VkDevice device = ctx.device();
    const VkExtent3D extent{(uint32_t)kReliefNoise, (uint32_t)kReliefNoise, (uint32_t)kReliefNoise};
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = extent,
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &noise_));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, noise_, &req);
    const VkMemoryAllocateInfo mai{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &noiseMemory_));
    VK_CHECK(vkBindImageMemory(device, noise_, noiseMemory_, 0));
    const VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = noise_,
        .viewType = VK_IMAGE_VIEW_TYPE_3D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &noiseView_));
    const auto bytes = std::as_bytes(std::span(reliefNoise()));
    noiseStaging_ = createBuffer(ctx, bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, noiseStaging_.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    std::memcpy(mapped, bytes.data(), bytes.size());
    vkUnmapMemory(device, noiseStaging_.memory);
    barrier(cmd, noise_, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy copy{.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1}, .imageExtent = extent};
    vkCmdCopyBufferToImage(cmd, noiseStaging_.buffer, noise_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    barrier(cmd, noise_, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void ReliefRenderer::setTarget(VkDevice device, const TargetFormat& target, bool srgb) {
    screenTarget_ = target;
    srgb_ = srgb;
    if (!ready_) return;
    vkDestroyPipeline(device, copyPipeline_, nullptr);
    copyPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kCopyVertSpv,
        .fragmentSpirv = kCopyFragSpv,
        .layout = copyLayout_,
        .target = target,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
}

void ReliefRenderer::destroy(VkDevice device) {
    if (!ready_) return;
    for (auto& [number, mesh] : meshes_) destroyBuffer(device, mesh.buffer);
    meshes_.clear();
    for (DynamicBuffer& b : blocks_) b.destroy(device);
    blocks_.clear();
    for (Target& t : targets_) {
        t.samples.destroy(device);
        t.depth.destroy(device);
        t.picture.destroy(device);
        t = {};
    }
    shadow_.destroy(device);
    vkDestroyImageView(device, noiseView_, nullptr);
    vkDestroyImage(device, noise_, nullptr);
    vkFreeMemory(device, noiseMemory_, nullptr);
    destroyBuffer(device, noiseStaging_);
    noise_ = VK_NULL_HANDLE, noiseView_ = VK_NULL_HANDLE, noiseMemory_ = VK_NULL_HANDLE;
    noiseReady_ = false;
    for (VkPipeline p : {pipeline_, shadowPipeline_, copyPipeline_}) vkDestroyPipeline(device, p, nullptr);
    pipeline_ = shadowPipeline_ = copyPipeline_ = VK_NULL_HANDLE;
    for (VkPipelineLayout l : {layout_, copyLayout_}) vkDestroyPipelineLayout(device, l, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    for (VkDescriptorSetLayout l : {setLayout_, copySetLayout_}) vkDestroyDescriptorSetLayout(device, l, nullptr);
    for (VkSampler s : {shadowSampler_, copySampler_, noiseSampler_}) vkDestroySampler(device, s, nullptr);
    ready_ = false;
}

void ReliefRenderer::resize(const VulkanContext& ctx, Target& t, VkExtent2D extent) {
    if (t.extent.width == extent.width && t.extent.height == extent.height) return;
    VkDevice device = ctx.device();
    if (t.extent.width) VK_CHECK(vkDeviceWaitIdle(device)); // (another size of the window: frames in flight still read it)
    t.samples.destroy(device);
    t.depth.destroy(device);
    t.picture.destroy(device);
    if (sampleCount_ != VK_SAMPLE_COUNT_1_BIT)
        t.samples.create(ctx, kPictureFormat, extent, sampleCount_,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    t.depth.create(ctx, depthFormat_, extent, sampleCount_,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    t.picture.create(ctx, kPictureFormat, extent, VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    t.extent = extent;
    const VkDescriptorImageInfo image{copySampler_, t.picture.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t.copy, .dstBinding = 0, .descriptorCount = 1,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &image};
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

const ReliefRenderer::GpuMesh& ReliefRenderer::meshOf(const VulkanContext& ctx, const ReliefMesh& mesh) {
    GpuMesh& gpu = meshes_[mesh.number];
    gpu.used = pictures_;
    if (gpu.indexCount) return gpu;
    // Written straight into memory the processor sees, in the fast one of the GPU where there is such: a crater brings
    // a few of these (some 100 KB), without waiting for the GPU
    const auto vertices = std::as_bytes(std::span(mesh.vertices)), indices = std::as_bytes(std::span(mesh.indices));
    gpu.buffer = createBuffer(ctx, vertices.size() + indices.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(ctx.device(), gpu.buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    std::memcpy(mapped, vertices.data(), vertices.size());
    std::memcpy((std::byte*)mapped + vertices.size(), indices.data(), indices.size());
    vkUnmapMemory(ctx.device(), gpu.buffer.memory);
    gpu.vertexBytes = (uint32_t)vertices.size();
    gpu.indexCount = (uint32_t)mesh.indices.size();
    return gpu;
}

bool ReliefRenderer::prepare(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, int target, const FlatLayer& layer,
                             VkExtent2D screen) {
    Target& t = targets_[target];
    t.drawn = false;
    if (!layer.relief || layer.quads.empty() || layer.relief->groundWidth <= 0 || layer.relief->meshes.empty() || screen.width == 0 || screen.height == 0) return false;
    if (!ready_) init(ctx);
    if (!noiseReady_) uploadNoise(ctx, cmd);
    resize(ctx, t, screen);
    ++pictures_;
    const ReliefPicture& look = *layer.relief;
    const FlatQuad&      quad = layer.quads.front();
    const float ppm = quad.w / look.groundWidth;
    const float originX = quad.x - look.groundLeft * ppm, originY = quad.y + look.groundTop * ppm;

    ReliefBlock block{};
    put(block.place, {originX, originY, ppm}, look.distance);
    block.eye[0] = look.eyeX, block.eye[1] = look.eyeY, block.eye[2] = (float)screen.width, block.eye[3] = (float)screen.height;
    // The light of the hour: from left to right over the sky and a good part from the front, so the face of the rock
    // has light and its ledges throw shadows
    const float day = layer.sky.daylight < 0 ? 1.0f : std::clamp(layer.sky.daylight, 0.0f, 1.0f);
    const float low = 1.0f - std::abs(2.0f * day - 1.0f); // dawn and dusk
    const float up = layer.sky.daylight < 0 ? 0.8f : std::max(layer.sky.y, 0.0f);
    const Vec3  sun = normalize(Vec3{(layer.sky.daylight < 0 ? -0.5f : layer.sky.x) * 0.80f - 0.38f, 0.22f + 0.75f * up, 0.60f});
    auto blend = [](const Vec3& a, const Vec3& b, float k) { return a * (1 - k) + b * k; };
    const float rises = smoothstep(0.0f, 0.22f, up);
    put(block.sunDirection, sun, day);
    Vec3 beam = blend({0.20f, 0.36f, 0.62f}, {2.55f, 2.22f, 1.68f}, day);
    beam = blend(beam, {1.75f, 0.86f, 0.36f}, low * 0.8f) * rises;
    Vec3 above = blend({0.10f, 0.15f, 0.34f}, {0.50f, 0.66f, 0.86f}, day);
    above = blend(above, {0.50f, 0.42f, 0.55f}, low * 0.6f);
    const Vec3 below = blend({0.05f, 0.07f, 0.16f}, {0.34f, 0.27f, 0.22f}, day);
    put(block.skyColor, above, look.time);
    put(block.groundColor, below, std::clamp(look.wind, -1.0f, 1.0f));
    put(block.rock, look.rock, look.brightness);
    put(block.rockLow, look.rockLow, look.strata);
    put(block.groove, look.groove, look.edges);
    put(block.wet, look.wet, 0);
    put(block.cover, look.cover, look.saturation);
    put(block.coverDry, look.coverDry, 0);
    block.heights[0] = look.lowHeight;
    block.heights[1] = std::max(look.highHeight, look.lowHeight + 0.1f);
    block.heights[2] = look.waterline;
    block.heights[3] = std::max(look.plates, 0.2f);
    put(block.haze, blend({0.08f, 0.11f, 0.25f}, {0.62f, 0.74f, 0.82f}, day), 0.30f);

    // The part of the plane in the picture (m), and a little around it for what stands in front
    const float left = -originX / ppm, right = ((float)screen.width - originX) / ppm;
    const float top = originY / ppm, bottom = (originY - (float)screen.height) / ppm;
    int scorched = 0;
    for (const ReliefPicture::Scorch& s : look.scorched)
        if (scorched < kMaxScorched && s.x + 2 * s.radius > left && s.x - 2 * s.radius < right && s.y + 2 * s.radius > bottom && s.y - 2 * s.radius < top)
            block.scorched[scorched][0] = s.x, block.scorched[scorched][1] = s.y, block.scorched[scorched][2] = s.radius, block.scorched[scorched++][3] = s.strength;
    const int lamps = (int)std::min(layer.lights.size(), (size_t)FlatLayer::kMaxLights);
    for (int i = 0; i < lamps; ++i) {
        const FlatLight& lamp = layer.lights[(size_t)i];
        put(block.lampPlace[i], {(lamp.x - originX) / ppm, (originY - lamp.y) / ppm, lamp.radius / ppm}, lamp.strength);
        put(block.lampColor[i], {lamp.color[0], lamp.color[1], lamp.color[2]}, 0);
    }
    put(block.extent, {look.depth, (float)scorched, (float)lamps}, kFront);

    // The depth image of the sun covers what can be seen; its size goes in steps and its place in whole pixels, so
    // shadows do not crawl while the view moves
    const float back = look.depth + 1.5f;
    const Vec3  sideways = normalize(cross({0, 1, 0}, sun)), upwards = cross(sun, sideways);
    const Vec3  middle{(left + right) / 2, (top + bottom) / 2, (kFront - back) / 2};
    const Vec3  half{(right - left) / 2 * (1 + back / look.distance) + 1, (top - bottom) / 2 * (1 + back / look.distance) + 1, (kFront + back) / 2};
    auto reach = [&](const Vec3& axis) { return std::abs(axis.x) * half.x + std::abs(axis.y) * half.y + std::abs(axis.z) * half.z; };
    auto stepped = [](float r) { return std::exp2(std::ceil(std::log2(std::max(r, 1.0f)) * 8) / 8); };
    const float wide = stepped(reach(sideways)), high = stepped(reach(upwards)), deep = reach(sun) + 40.0f;
    const float texelX = 2 * wide / kShadowSize, texelY = 2 * high / kShadowSize;
    const float cx = std::floor(dot(middle, sideways) / texelX) * texelX, cy = std::floor(dot(middle, upwards) / texelY) * texelY;
    const float cz = dot(middle, sun);
    Mat4 toSun;
    std::fill(std::begin(toSun.m), std::end(toSun.m), 0.0f);
    auto row = [&](int r, const Vec3& axis, float scale, float shift) { // (column by column)
        toSun.m[r] = axis.x * scale, toSun.m[4 + r] = axis.y * scale, toSun.m[8 + r] = axis.z * scale, toSun.m[12 + r] = shift;
    };
    row(0, sideways, 1 / wide, -cx / wide);
    row(1, upwards, 1 / high, -cy / high);
    row(2, sun, -0.5f / deep, 0.5f + 0.5f * cz / deep); // 0 = towards the sun
    toSun.m[15] = 1;
    block.shadow = toSun;
    put(block.sunColor, beam, std::max(texelX, texelY));

    const VkBuffer blockBuffer = blocks_[(size_t)target].upload(ctx, frameSlot, std::as_bytes(std::span(&block, 1)));
    const VkDescriptorSet set = sets_[target][frameSlot];
    const VkDescriptorBufferInfo bufferInfo{blockBuffer, 0, sizeof block};
    const VkDescriptorImageInfo  shadowInfo{shadowSampler_, shadow_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo  noiseInfo{noiseSampler_, noiseView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bufferInfo},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &shadowInfo},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &noiseInfo},
    };
    vkUpdateDescriptorSets(ctx.device(), (uint32_t)std::size(writes), writes, 0, nullptr);

    auto drawMeshes = [&](bool shadows) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
        for (const std::shared_ptr<const ReliefMesh>& mesh : look.meshes) {
            const Vec3 center = (mesh->lo + mesh->hi) * 0.5f, size = (mesh->hi - mesh->lo) * 0.5f;
            if (shadows) { // what lies on the way to the sun throws its shadow into the picture too
                const float x = std::abs(dot(center, sideways) - cx) - (std::abs(sideways.x) * size.x + std::abs(sideways.y) * size.y + std::abs(sideways.z) * size.z);
                const float y = std::abs(dot(center, upwards) - cy) - (std::abs(upwards.x) * size.x + std::abs(upwards.y) * size.y + std::abs(upwards.z) * size.z);
                if (x > wide || y > high) continue;
            } else if (mesh->hi.x < middle.x - half.x || mesh->lo.x > middle.x + half.x || mesh->hi.y < middle.y - half.y || mesh->lo.y > middle.y + half.y)
                continue;
            const GpuMesh& gpu = meshOf(ctx, *mesh);
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &gpu.buffer.buffer, &offset);
            vkCmdBindIndexBuffer(cmd, gpu.buffer.buffer, gpu.vertexBytes, VK_INDEX_TYPE_UINT32);
            if (const uint32_t count = shadows ? mesh->casters : (dbgFlags() & 4) ? mesh->casters : (dbgFlags() & 8) ? 0 : gpu.indexCount) vkCmdDrawIndexed(cmd, count, 1, 0, 0, 0);
        }
    };
    auto area = [&](VkExtent2D extent) {
        const VkViewport viewport{0, 0, (float)extent.width, (float)extent.height, 0, 1};
        const VkRect2D   scissor{{0, 0}, extent};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    };

    barrier(cmd, shadow_.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, kDepthStages, kDepthAccess);
    const VkRenderingAttachmentInfo shadowDepth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = shadow_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 1.0f}},
    };
    const VkRenderingInfo shadowPass{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = {kShadowSize, kShadowSize}},
        .layerCount = 1,
        .pDepthAttachment = &shadowDepth,
    };
    vkCmdBeginRendering(cmd, &shadowPass);
    area({kShadowSize, kShadowSize});
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
    if (rises > 0 && !(dbgFlags() & 1)) drawMeshes(true);
    vkCmdEndRendering(cmd);
    barrier(cmd, shadow_.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    const bool several = sampleCount_ != VK_SAMPLE_COUNT_1_BIT;
    const VkPipelineStageFlags2 color = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    for (VkImage image : {t.picture.image(), t.samples.image()})
        if (image)
            barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | color, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, color, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier(cmd, t.depth.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, kDepthStages, kDepthAccess);
    const VkRenderingAttachmentInfo picture{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = several ? t.samples.view() : t.picture.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .resolveMode = several ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
        .resolveImageView = several ? t.picture.view() : VK_NULL_HANDLE,
        .resolveImageLayout = several ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = several ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = t.depth.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // (reversed: 0 = far away)
    };
    const VkRenderingInfo pass{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = screen},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &picture,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &pass);
    area(screen);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    drawMeshes(false);
    vkCmdEndRendering(cmd);
    barrier(cmd, t.picture.image(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            color, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    t.drawn = true;

    // What no picture has shown for a while (a crater took its place, another map): no frame in flight reads it any more
    std::erase_if(meshes_, [&](auto& entry) {
        if (entry.second.used + kKeep * kMaxTargets >= pictures_) return false;
        const bool shown = std::ranges::any_of(look.meshes, [&](const auto& m) { return m->number == entry.first; });
        if (shown) return false; // (only out of the view: it stays)
        destroyBuffer(ctx.device(), entry.second.buffer);
        return true;
    });
    return true;
}

void ReliefRenderer::draw(VkCommandBuffer cmd, int target) {
    const Target& t = targets_[target];
    if (!t.drawn) return;
    const float srgb = srgb_ ? 1.0f : 0.0f;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copyPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copyLayout_, 0, 1, &t.copy, 0, nullptr);
    vkCmdPushConstants(cmd, copyLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof srgb, &srgb);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
