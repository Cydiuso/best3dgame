// The picture of a map in 2D on the GPU (see FlatRenderer.h)
#include "renderer/passes/FlatRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <ranges>
#include <span>
#include <utility>

#include "core/Log.h"
#include "math/Random.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "flat.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "flat.frag.inc"
};
const uint32_t kLightVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kLightFragSpv[] = {
#include "flatlight.frag.inc"
};
const uint32_t kIslandFragSpv[] = {
#include "flatisland.frag.inc"
};

const uint32_t kEnlargeFragSpv[] = {
#include "reliefcopy.frag.inc"
};

const VkFormat kLightFormat = VK_FORMAT_R16G16B16A16_SFLOAT; // (lamp light goes beyond 1)
const VkFormat kIslandFormat = VK_FORMAT_R8G8B8A8_SRGB;
// Behind the tiles of the waves the image of the sea has a layer of random numbers: flat.frag `lattice` reads smooth noise from it
constexpr uint32_t kSeaLayers = (uint32_t)SeaWaves::kTiles + 1;

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
             VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess, uint32_t firstLevel = 0,
             uint32_t levels = VK_REMAINING_MIP_LEVELS) {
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
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = firstLevel, .levelCount = levels,
                             .layerCount = VK_REMAINING_ARRAY_LAYERS},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                               .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cmd, &dep);
}

// must match the push constants of reliefcopy.frag
struct EnlargeConstants { float srgbTarget, scaled, target[2], faded; };

// must match the push_constant block in flat.vert/.frag
struct PushConstants {
    float screen[2];
    float srgbTarget; // 1 = the target stores sRGB, linearize colors beforehand
    float pad_;
};

// (a FlatQuad is uploaded as it is; its color with the bytes turned for the GPU)
const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(FlatQuad), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(FlatQuad, x)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(FlatQuad, u0)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(FlatQuad, color)},
    {.location = 3, .binding = 0, .format = VK_FORMAT_R32_SFLOAT, .offset = (uint32_t)offsetof(FlatQuad, angle)},
    {.location = 4, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = (uint32_t)offsetof(FlatQuad, kind)},
    {.location = 5, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(FlatQuad, fx)},
};

// Four random numbers 0..1 per texel (RGBA16F), the same on every device
std::vector<uint16_t> seaNoise() {
    Random random(20261227);
    std::vector<uint16_t> texels((size_t)SeaWaves::kSize * SeaWaves::kSize * 4);
    for (uint16_t& t : texels) t = halfFloat(random.uniform());
    return texels;
}

// Where sun or moon stand behind a ground in depth, for the shafts of light past its edges: as the clouds behind it know it
ReliefRenderer::Shine shineOf(std::span<const FlatLayer> layers, int ground, VkExtent2D screen, int shafts) {
    ReliefRenderer::Shine shine;
    const float day = std::clamp(layers[(size_t)ground].sky.daylight, 0.0f, 1.0f), low = 1 - std::abs(2 * day - 1); // (dawn and dusk)
    shine.daylight = layers[(size_t)ground].sky.daylight < 0 ? 1.0f : day;
    if (shafts <= 0) return shine;
    for (int i = 0; i < ground; ++i) {
        const FlatLayer& layer = layers[(size_t)i];
        if (layer.quads.empty() || layer.quads.front().kind != (float)FlatLayer::Clouds || layer.lightSize <= 0) continue;
        const FlatQuad& q = layer.quads.front();
        if (q.u1 == q.u0 || q.v1 == q.v0) continue;
        shine.x = (q.x + (layer.sky.x - q.u0) / (q.u1 - q.u0) * q.w) / (float)screen.width;
        shine.y = (q.y + (layer.sky.y - q.v0) / (q.v1 - q.v0) * q.h) / (float)screen.height;
        shine.size = layer.lightSize / std::abs(q.v1 - q.v0) * std::abs(q.h) / (float)screen.height;
        shine.time = q.fx[2];
        // Strongest when it stands low, by a high sun hardly any; clouds before it take some
        const float in = std::clamp(1.6f - 2.0f * std::max(std::abs(shine.x - 0.5f) - 0.5f, 0.0f), 0.0f, 1.0f);
        shine.strength = in * (0.05f + 0.40f * low) * (1 - 0.4f * layer.sky.cover) * (shafts > 1 ? 1.2f : 1.0f);
        const float sun[3] = {1.0f, 0.86f, 0.62f}, moon[3] = {0.30f, 0.50f, 1.0f}, evening[3] = {1.0f, 0.52f, 0.20f};
        for (int c = 0; c < 3; ++c) shine.color[c] = (moon[c] * (1 - day) + sun[c] * day) * (1 - low) + evening[c] * low;
        return shine;
    }
    return shine;
}

} // namespace

void FlatRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    VkPhysicalDeviceProperties gpu;
    vkGetPhysicalDeviceProperties(ctx.physicalDevice(), &gpu);
    const int side = (int)std::min(gpu.limits.maxImageDimension2D, 32768u) / 128 * 128; // (ensureLight rounds up to 128)
    maxLightCols_ = std::max(side / 2, 128);
    maxLightRows_ = std::max(side, 128);

    // Binding 0: the sprite atlas, binding 1: the data of the layer, binding 2: its light image, binding 3: the image
    // of its ground of pixels, binding 4: the waves of the sea, binding 5: the picture of a ground in depth that will lie over
    // the layer, binding 6: the small image of the island (see flat.frag)
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 3, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 4, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 5, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 6, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    // The pass of the light image: binding 0, the data of the layer (flatlight.frag)
    const VkDescriptorSetLayoutBinding lightBinding{
        .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo lightLayoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &lightBinding,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &lightLayoutInfo, nullptr, &lightSetLayout_));
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)std::size(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    // The small image of the island: binding 0, the picture it is made from (flatisland.frag)
    const VkDescriptorSetLayoutBinding islandBinding{.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                     .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo islandLayoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &islandBinding,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &islandLayoutInfo, nullptr, &islandSetLayout_));
    constexpr uint32_t kSets = kMaxTargets * DynamicBuffer::kMaxSlots * kMaxLayers;
    constexpr uint32_t kIslandSets = kMaxTargets * (DynamicBuffer::kMaxSlots + kMaxLayers); // (and those of the soft layers)
    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6 * kSets + kIslandSets},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * kSets},
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2 * kSets + kIslandSets,
        .poolSizeCount = (uint32_t)std::size(poolSizes),
        .pPoolSizes = poolSizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    VkDescriptorSetLayout layouts[kSets];
    std::fill(std::begin(layouts), std::end(layouts), setLayout_);
    const VkDescriptorSetAllocateInfo alloc{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = kSets,
        .pSetLayouts = layouts,
    };
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &sets_[0][0][0]));
    std::fill(std::begin(layouts), std::end(layouts), lightSetLayout_);
    VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &lightSets_[0][0][0]));
    for (Island& island : islands_)
        for (VkDescriptorSet& set : island.source) {
            const VkDescriptorSetAllocateInfo one{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool = pool_,
                .descriptorSetCount = 1,
                .pSetLayouts = &islandSetLayout_,
            };
            VK_CHECK(vkAllocateDescriptorSets(device, &one, &set));
        }
    for (auto& ofTarget : softs_)
        for (Soft& soft : ofTarget) {
            const VkDescriptorSetAllocateInfo one{
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool = pool_,
                .descriptorSetCount = 1,
                .pSetLayouts = &islandSetLayout_,
            };
            VK_CHECK(vkAllocateDescriptorSets(device, &one, &soft.set));
        }
    enlargeLayout_ = createPipelineLayout(device, sizeof(EnlargeConstants), islandSetLayout_);
    layout_ = createPipelineLayout(device, sizeof(PushConstants), setLayout_);
    lightLayout_ = createPipelineLayout(device, 0, lightSetLayout_);
    // (the light image has its own format: its pipeline does not depend on the target of the screen)
    lightPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kLightVertSpv,
        .fragmentSpirv = kLightFragSpv,
        .layout = lightLayout_,
        .target = {.color = kLightFormat},
    });
    islandLayout_ = createPipelineLayout(device, 0, islandSetLayout_);
    islandPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kLightVertSpv,
        .fragmentSpirv = kIslandFragSpv,
        .layout = islandLayout_,
        .target = {.color = kIslandFormat},
    });
    paintedPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = {.color = kIslandFormat},
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
        .premultipliedAlpha = true,
        .shaderVariant = 1,
    });
    quadBuffers_.assign(kMaxTargets, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT});
    dataBuffers_.assign(kMaxTargets * kMaxLayers, DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT});
    groundStaging_.assign(kMaxTargets * kMaxLayers + 1, DynamicBuffer{VK_BUFFER_USAGE_TRANSFER_SRC_BIT});
    seaStaging_.assign(kMaxTargets, DynamicBuffer{VK_BUFFER_USAGE_TRANSFER_SRC_BIT});
    const float anisotropy = std::min(ctx.maxAnisotropy(), 8.0f);
    const VkSamplerCreateInfo seaSampler{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .anisotropyEnable = anisotropy > 1.0f ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = anisotropy,
        .maxLod = VK_LOD_CLAMP_NONE,
    };
    VK_CHECK(vkCreateSampler(device, &seaSampler, nullptr, &seaSampler_));
    VkSamplerCreateInfo islandSampler = seaSampler;
    islandSampler.addressModeU = islandSampler.addressModeV = islandSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    islandSampler.anisotropyEnable = VK_FALSE;
    islandSampler.maxAnisotropy = 1;
    VK_CHECK(vkCreateSampler(device, &islandSampler, nullptr, &islandSampler_));
}

FlatRenderer::Built FlatRenderer::build(VkDevice device, const PictureQuality& quality) const {
    Built made{.quality = quality, .flat = true};
    made.pipeline = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = target_,
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
        .premultipliedAlpha = true, // (a flame and the shimmer over water also add light)
        .shaderVariant = quality.water | quality.clouds << 4,
    });
    made.soft = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = {.color = kIslandFormat},
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
        .premultipliedAlpha = true,
        .shaderVariant = quality.water | quality.clouds << 4,
    });
    made.enlarge = createGraphicsPipeline(device, {
        .vertexSpirv = kLightVertSpv,
        .fragmentSpirv = kEnlargeFragSpv,
        .layout = enlargeLayout_,
        .target = target_,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
    return made;
}

void FlatRenderer::createPipelines(VkDevice device, const TargetFormat& target) {
    srgbTarget_ = target.color == VK_FORMAT_B8G8R8A8_SRGB || target.color == VK_FORMAT_R8G8B8A8_SRGB;
    target_ = target;
    const Built made = build(device, quality_);
    pipeline_ = made.pipeline, softPipeline_ = made.soft, enlargePipeline_ = made.enlarge;
    relief_.setTarget(device, target, srgbTarget_);
}

void FlatRenderer::destroy(VkDevice device, Built& built) {
    for (VkPipeline* one : {&built.pipeline, &built.soft, &built.enlarge}) vkDestroyPipeline(device, *one, nullptr), *one = VK_NULL_HANDLE;
    ReliefRenderer::destroy(device, built.relief);
}

void FlatRenderer::setQuality(const VulkanContext& ctx, const PictureQuality& quality, bool wait) {
    wanted_ = quality;
    if (building_.valid()) {
        if (!wait) return; // (adoptQuality sees that another one is wanted)
        Built outdated = building_.get();
        destroy(ctx.device(), outdated);
    }
    if (quality == quality_) return;
    const bool flat = pipeline_ && (quality_.water != quality.water || quality_.clouds != quality.clouds);
    const bool relief = relief_.ready();
    // (only what differs; what has nothing to build changes at once)
    auto work = [this, device = ctx.device(), quality, flat, relief] {
        Built made = flat ? build(device, quality) : Built{.quality = quality};
        if (relief) made.relief = relief_.build(device, quality);
        return made;
    };
    if (wait || (!flat && !relief)) adopt(ctx, work());
    else building_ = std::async(std::launch::async, work);
}

void FlatRenderer::adoptQuality(const VulkanContext& ctx) {
    if (!building_.valid() || building_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    Built built = building_.get();
    if (built.quality == wanted_) return adopt(ctx, built);
    destroy(ctx.device(), built);
    setQuality(ctx, wanted_, false);
}

void FlatRenderer::adopt(const VulkanContext& ctx, Built built) {
    VkDevice device = ctx.device();
    VK_CHECK(vkDeviceWaitIdle(device)); // (frames on their way still use the old ones)
    if (built.flat) {
        std::swap(pipeline_, built.pipeline), std::swap(softPipeline_, built.soft), std::swap(enlargePipeline_, built.enlarge);
    }
    quality_ = built.quality;
    if (quality_.scale >= 100) dropSoft(device);
    // (the first ground in depth may have come while this was built: then it has pipelines of the old levels)
    if (relief_.ready() && !built.relief.pipeline) built.relief = relief_.build(device, quality_);
    relief_.setQuality(ctx, quality_, built.relief);
    destroy(device, built); // (the old ones)
}

void FlatRenderer::dropSoft(VkDevice device) {
    for (auto& ofTarget : softs_)
        for (Soft& soft : ofTarget) soft.image.destroy(device), soft.extent = {};
}

void FlatRenderer::destroyPipelines(VkDevice device) {
    for (VkPipeline* pipeline : {&pipeline_, &softPipeline_, &enlargePipeline_}) {
        vkDestroyPipeline(device, *pipeline, nullptr);
        *pipeline = VK_NULL_HANDLE;
    }
}

void FlatRenderer::destroy(VkDevice device) {
    if (building_.valid()) {
        Built unused = building_.get();
        destroy(device, unused);
    }
    relief_.destroy(device);
    dropSoft(device);
    vkDestroyPipelineLayout(device, enlargeLayout_, nullptr);
    enlargeLayout_ = VK_NULL_HANDLE;
    for (DynamicBuffer& b : quadBuffers_) b.destroy(device);
    for (DynamicBuffer& b : dataBuffers_) b.destroy(device);
    for (DynamicBuffer& b : groundStaging_) b.destroy(device);
    for (DynamicBuffer& b : seaStaging_) b.destroy(device);
    seaStaging_.clear();
    for (SeaImage& sea : seas_) {
        vkDestroyImageView(device, sea.view, nullptr);
        vkDestroyImage(device, sea.image, nullptr);
        vkFreeMemory(device, sea.memory, nullptr);
        sea = {};
    }
    for (Island& island : islands_) dropIsland(device, island);
    for (VkSampler* sampler : {&seaSampler_, &islandSampler_}) {
        vkDestroySampler(device, *sampler, nullptr);
        *sampler = VK_NULL_HANDLE;
    }
    for (VkPipeline* pipeline : {&islandPipeline_, &paintedPipeline_}) {
        vkDestroyPipeline(device, *pipeline, nullptr);
        *pipeline = VK_NULL_HANDLE;
    }
    vkDestroyPipelineLayout(device, islandLayout_, nullptr);
    vkDestroyDescriptorSetLayout(device, islandSetLayout_, nullptr);
    islandLayout_ = VK_NULL_HANDLE;
    islandSetLayout_ = VK_NULL_HANDLE;
    quadBuffers_.clear();
    dataBuffers_.clear();
    groundStaging_.clear();
    auto drop = [&](GroundImage& g) {
        vkDestroyImageView(device, g.view, nullptr);
        vkDestroyImage(device, g.image, nullptr);
        vkFreeMemory(device, g.memory, nullptr);
        g = {};
    };
    for (auto& ofTarget : grounds_)
        for (GroundImage& g : ofTarget) drop(g);
    drop(noGround_);
    destroyPipelines(device);
    for (auto& ofTarget : lights_)
        for (LightImage& light : ofTarget) {
            vkDestroyImageView(device, light.view, nullptr);
            vkDestroyImage(device, light.image, nullptr);
            vkFreeMemory(device, light.memory, nullptr);
            light = {};
        }
    vkDestroyPipeline(device, lightPipeline_, nullptr);
    vkDestroyPipelineLayout(device, lightLayout_, nullptr);
    vkDestroyDescriptorSetLayout(device, lightSetLayout_, nullptr);
    lightPipeline_ = VK_NULL_HANDLE;
    lightLayout_ = VK_NULL_HANDLE;
    lightSetLayout_ = VK_NULL_HANDLE;
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    layout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
}

void FlatRenderer::ensureLight(const VulkanContext& ctx, LightImage& light, uint32_t width, uint32_t height) {
    if (light.image && light.width >= width && light.height >= height) return;
    VkDevice device = ctx.device();
    if (light.image) { // (it grows: rare - another size of the window, another zoom of the editor)
        VK_CHECK(vkDeviceWaitIdle(device)); // frames in flight still read it
        vkDestroyImageView(device, light.view, nullptr);
        vkDestroyImage(device, light.image, nullptr);
        vkFreeMemory(device, light.memory, nullptr);
    }
    // (in steps, so a window that is dragged larger does not make it anew with every pixel)
    light.width = std::max(light.width, (width + 127u) / 128u * 128u);
    light.height = std::max(light.height, (height + 63u) / 64u * 64u);
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kLightFormat,
        .extent = {light.width, light.height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &light.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, light.image, &req);
    const VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &light.memory));
    VK_CHECK(vkBindImageMemory(device, light.image, light.memory, 0));
    const VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = light.image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = kLightFormat,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &light.view));
    logInfo("Light image of a map in 2D: {} x {} (two fields of picture pixels side by side)", light.width, light.height);
}

void FlatRenderer::updateGround(const VulkanContext& ctx, VkCommandBuffer cmd, GroundImage& ground,
                                const FlatGroundImage& from, DynamicBuffer& staging, int frameSlot) {
    const uint32_t width = (uint32_t)std::max(from.width, 1), height = (uint32_t)std::max(from.height, 1);
    if (ground.image && ground.version == from.version && ground.width == width && ground.height == height) return;
    VkDevice device = ctx.device();
    if (ground.image && (ground.width != width || ground.height != height)) { // (another map: rare)
        VK_CHECK(vkDeviceWaitIdle(device)); // frames in flight still read it
        vkDestroyImageView(device, ground.view, nullptr);
        vkDestroyImage(device, ground.image, nullptr);
        vkFreeMemory(device, ground.memory, nullptr);
        ground = {};
    }
    if (!ground.image) {
        const VkImageCreateInfo imageInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM, // (sRGB values as the sprite atlas: flat.frag linearizes)
            .extent = {width, height, 1},
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &ground.image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, ground.image, &req);
        const VkMemoryAllocateInfo allocInfo{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = req.size,
            .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
        };
        VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &ground.memory));
        VK_CHECK(vkBindImageMemory(device, ground.image, ground.memory, 0));
        const VkImageViewCreateInfo viewInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = ground.image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
        };
        VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &ground.view));
        ground.width = width;
        ground.height = height;
    }
    // The colours into this frame's staging buffer, then into the image (frames before this one in the queue have
    // read it: the barrier waits for their fragment shaders)
    const size_t bytes = (size_t)width * height * 4;
    const std::vector<std::byte> clear(from.rgba ? 0 : bytes, std::byte{0});
    const std::span<const std::byte> data = from.rgba && from.rgba->size() >= bytes
                                                ? std::as_bytes(std::span(from.rgba->data(), bytes))
                                                : std::span<const std::byte>(clear);
    if (data.size() < bytes) return; // (a ground whose colours are not there yet)
    const bool partial = ground.ready && from.previousVersion != 0 && from.previousVersion == ground.version &&
                         from.firstRow >= 0 && from.endRow > from.firstRow && from.endRow <= (int)height;
    const int first = partial ? from.firstRow : 0;
    const uint32_t rows = partial ? (uint32_t)(from.endRow - first) : height;
    const size_t stride = (size_t)width * 4;
    const VkBuffer buffer = staging.upload(ctx, frameSlot, data.subspan((size_t)first * stride, rows * stride));
    barrier(cmd, ground.image, ground.ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy region{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageOffset = {0, first, 0},
        .imageExtent = {width, rows, 1},
    };
    vkCmdCopyBufferToImage(cmd, buffer, ground.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier(cmd, ground.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    ground.version = from.version;
    ground.ready = true;
}

void FlatRenderer::updateSea(const VulkanContext& ctx, VkCommandBuffer cmd, int target, int frameSlot, double time, float wind) {
    SeaImage& sea = seas_[target];
    if (sea.image && sea.time == time && sea.wind == wind) return;
    VkDevice device = ctx.device();
    if (!waves_) waves_ = std::make_unique<SeaWaves>();
    const bool fresh = !sea.image;
    if (fresh) {
        const VkImageCreateInfo imageInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = VK_FORMAT_R16G16B16A16_SFLOAT,
            .extent = {SeaWaves::kSize, SeaWaves::kSize, 1},
            .mipLevels = SeaWaves::kLevels,
            .arrayLayers = kSeaLayers,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &sea.image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, sea.image, &req);
        const VkMemoryAllocateInfo allocInfo{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = req.size,
            .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
        };
        VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &sea.memory));
        VK_CHECK(vkBindImageMemory(device, sea.image, sea.memory, 0));
        const VkImageViewCreateInfo viewInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = sea.image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
            .format = VK_FORMAT_R16G16B16A16_SFLOAT,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = SeaWaves::kLevels,
                                 .layerCount = kSeaLayers},
        };
        VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &sea.view));
    }
    std::span<const std::byte> texels = waves_->at(time, wind);
    if (fresh) { // (once: the waves and behind them the random numbers)
        data_.assign(texels.begin(), texels.end());
        const std::vector<uint16_t> noise = seaNoise();
        const auto bytes = std::as_bytes(std::span(noise));
        data_.insert(data_.end(), bytes.begin(), bytes.end());
        texels = data_;
    }
    const VkBuffer buffer = seaStaging_[(size_t)target].upload(ctx, frameSlot, texels);
    barrier(cmd, sea.image, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    std::vector<VkBufferImageCopy> regions;
    for (int tile = 0; tile < SeaWaves::kTiles; ++tile)
        for (int level = 0; level < SeaWaves::kLevels; ++level) {
            const uint32_t side = (uint32_t)SeaWaves::kSize >> level;
            regions.push_back({
                .bufferOffset = SeaWaves::offset(tile, level),
                .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = (uint32_t)level,
                                     .baseArrayLayer = (uint32_t)tile, .layerCount = 1},
                .imageExtent = {side, side, 1},
            });
        }
    if (fresh)
        regions.push_back({
            .bufferOffset = SeaWaves::offset(SeaWaves::kTiles, 0),
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseArrayLayer = (uint32_t)SeaWaves::kTiles, .layerCount = 1},
            .imageExtent = {SeaWaves::kSize, SeaWaves::kSize, 1},
        });
    vkCmdCopyBufferToImage(cmd, buffer, sea.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)regions.size(), regions.data());
    barrier(cmd, sea.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    sea.time = time;
    sea.wind = wind;
}

bool FlatRenderer::prepare(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Overlay& overlay,
                           int target, VkExtent2D screen, VkImageView sprites, VkSampler sampler) {
    const int t = std::clamp(target, 0, kMaxTargets - 1);
    Target& shown = targets_[t];
    relief_.begin(t);
    const std::span<const FlatLayer> layers = overlay.flats();
    int  covered = 0; // the layers before it lie behind a ground in depth
    int  coast = -1;  // the ground the near water stands around
    shown.count = (int)std::min(layers.size(), (size_t)kMaxLayers);
    shown.quads = VK_NULL_HANDLE;
    shown.last = -1;
    if (shown.count == 0) return false;
    // Ground in depth, sea and sky in fewer pixels than the target has
    const float less = std::clamp((float)quality_.scale / 100.0f, 0.25f, 1.0f);
    const VkExtent2D small{std::max((uint32_t)std::lround((float)screen.width * less), 1u), std::max((uint32_t)std::lround((float)screen.height * less), 1u)};
    const float scale = (float)small.width / (float)screen.width;

    // The quads of all layers in one buffer, each layer a run of it
    quads_.clear();
    bool deep = false;
    for (int i = 0; i < shown.count; ++i) {
        const FlatLayer& layer = layers[(size_t)i];
        Shown& s = shown.layers[i];
        s.first = (uint32_t)quads_.size();
        s.count = (uint32_t)layer.quads.size();
        s.relief = !deep && layer.relief && relief_.prepare(ctx, cmd, frameSlot, t, layer, small, scale);
        deep |= s.relief;
        if (s.relief) covered = shown.last = shown.glowOf = i;
        s.soft = less < 1 && !layer.quads.empty() && std::ranges::all_of(layer.quads, [](const FlatQuad& q) {
            return q.kind == (float)FlatLayer::Water || q.kind == (float)FlatLayer::Clouds;
        });
        for (FlatQuad q : layer.quads) {
            // 0xRRGGBBAA -> bytes R, G, B, A in memory
            q.color = ((q.color >> 24) & 0xFF) | ((q.color >> 8) & 0xFF00) | ((q.color << 8) & 0xFF0000) |
                      ((q.color & 0xFF) << 24);
            quads_.push_back(q);
        }
        // (clipped to its rectangle of the screen; whole pixels)
        float x0 = std::max(layer.viewX, 0.0f), y0 = std::max(layer.viewY, 0.0f);
        float x1 = layer.viewX + layer.viewW, y1 = layer.viewY + layer.viewH;
        if (layer.cut) {
            x0 = std::max(x0, layer.cutX), y0 = std::max(y0, layer.cutY);
            x1 = std::min(x1, layer.cutX + layer.cutW), y1 = std::min(y1, layer.cutY + layer.cutH);
        }
        if (s.soft) { // (only as much as its rectangles cover is enlarged)
            float left = x1, top = y1, right = x0, low = y0;
            for (const FlatQuad& q : layer.quads) {
                left = std::min(left, std::min(q.x, q.x + q.w)), right = std::max(right, std::max(q.x, q.x + q.w) + 1);
                top = std::min(top, std::min(q.y, q.y + q.h)), low = std::max(low, std::max(q.y, q.y + q.h) + 1);
            }
            x0 = std::max(x0, left), x1 = std::min(x1, right), y0 = std::max(y0, top), y1 = std::min(y1, low);
        }
        s.clip = {{(int32_t)x0, (int32_t)y0},
                  {(uint32_t)std::max(x1 - x0, 0.0f), (uint32_t)std::max(y1 - y0, 0.0f)}};
        // The scene in depth is larger than the pixels of its ground: a shell flies above it, rocks stand out at sea
        s.reliefClip = {.extent = screen};
        if (layer.cut) {
            const float left = std::max(layer.cutX, 0.0f), top = std::max(layer.cutY, 0.0f);
            s.reliefClip = {{(int32_t)left, (int32_t)top}, {(uint32_t)std::max(layer.cutX + layer.cutW - left, 0.0f), (uint32_t)std::max(layer.cutY + layer.cutH - top, 0.0f)}};
        }
    }
    shown.quads = quadBuffers_[(size_t)t].upload(ctx, frameSlot, std::as_bytes(std::span(quads_)));
    // The painted ground has let its image go (the ground in depth is what is seen): so do its copies here
    if (std::ranges::any_of(layers, [](const FlatLayer& l) { return l.relief && l.ground.rgba && l.ground.rgba->empty(); }) &&
        std::ranges::any_of(grounds_[t], [](const GroundImage& g) { return g.image != VK_NULL_HANDLE; })) {
        VkDevice device = ctx.device();
        VK_CHECK(vkDeviceWaitIdle(device)); // frames in flight may still read them (once per match)
        for (int i = 0; i < kMaxLayers; ++i) {
            GroundImage& g = grounds_[t][i];
            vkDestroyImageView(device, g.view, nullptr);
            vkDestroyImage(device, g.image, nullptr);
            vkFreeMemory(device, g.memory, nullptr);
            g = {};
            groundStaging_[(size_t)(t * kMaxLayers + i)].destroy(device);
        }
    }

    // The waves of the first water of this target (its other passes show the same moment)
    double seaTime = std::max(seas_[t].time, 0.0);
    float  seaWind = seas_[t].wind;
    for (int i = shown.count - 1; i >= 0; --i)
        for (const FlatQuad& q : layers[(size_t)i].quads)
            if (q.kind == (float)FlatLayer::Water) seaTime = q.fx[2], seaWind = layers[(size_t)i].wind;
    updateSea(ctx, cmd, t, frameSlot, seaTime, seaWind);

    // The ground the near water stands around. Water behind it asks for the same small image
    for (int i = 0; i < shown.count; ++i) {
        const FlatLayer& layer = layers[(size_t)i];
        if (layer.shoreLayersBack <= 0 || layer.shoreLayersBack > i) continue;
        const FlatLayer& land = layers[(size_t)(i - layer.shoreLayersBack)];
        if (land.ground.rgba && !land.quads.empty()) coast = i - layer.shoreLayersBack;
    }
    if (coast >= 0) ensureIsland(ctx, islands_[t], small);
    // (what is bound where a layer has nothing to read: one clear texel)
    updateGround(ctx, cmd, noGround_, FlatGroundImage{.width = 1, .height = 1}, groundStaging_.back(), frameSlot);

    for (int i = 0; i < shown.count; ++i) {
        const FlatLayer& layer = layers[(size_t)i];
        // Its light, its lamps and behind them the two planes of the shadow mask
        LayerData head{};
        const FlatLighting& l = layer.light;
        const size_t lamps = std::min(layer.lights.size(), (size_t)FlatLayer::kMaxLights);
        head.origin[0] = l.originX;
        head.origin[1] = l.originY;
        head.origin[2] = l.pixelsPerMeter;
        head.origin[3] = (float)lamps;
        head.depth[0] = l.depthTop;
        head.depth[1] = l.depthBottom;
        head.depth[2] = l.haze;
        std::copy(l.hazeTint, l.hazeTint + 3, head.hazeTint);
        head.hazeTint[3] = layer.mist;
        std::copy(l.voidColor, l.voidColor + 3, head.voidColor);
        head.voidColor[3] = layer.lens;
        std::copy(l.ambient, l.ambient + 3, head.ambient);
        std::copy(l.sunDirection, l.sunDirection + 3, head.sunDirection);
        std::copy(l.sun, l.sun + 3, head.sun);
        const bool water = !layer.quads.empty() && layer.quads.front().kind == (float)FlatLayer::Water;
        const bool hidden = i < covered, shore = water && coast >= 0, soft = shown.layers[i].soft;
        if (shore && i > covered && shown.last >= 0) shown.last = i;
        head.island[0] = (float)(soft ? small.width : screen.width);
        head.island[1] = (float)(soft ? small.height : screen.height);
        head.island[2] = !hidden ? 0.0f : less < 1 ? 2.0f : 1.0f;
        head.island[3] = shore ? 1.0f : 0.0f;
        std::copy(layer.toneA, layer.toneA + 4, head.toneA);
        std::copy(layer.toneB, layer.toneB + 4, head.toneB);
        std::copy(layer.cave, layer.cave + 4, head.cave);
        head.look[0] = layer.lightSize;
        head.look[1] = layer.surf;
        head.look[2] = layer.swirl;
        head.look[3] = layer.stars;
        const FlatGroundImage& image = layer.ground;
        head.fillRect[0] = image.fillX;
        head.fillRect[1] = image.fillY;
        head.fillRect[2] = image.fillW;
        head.fillRect[3] = image.fillH;
        head.fillParams[0] = (float)image.originCol;
        head.fillParams[1] = (float)image.originRow;
        head.fillParams[2] = image.fillScale;
        head.fillParams[3] = image.relief;
        if (layer.film.w > 0) { // (a fire: its film takes the place of the fill)
            const FlatFilm& film = layer.film;
            const int rect[] = {film.x, film.y, film.w, film.h};
            std::copy(std::begin(rect), std::end(rect), head.fillRect);
            head.fillParams[0] = (float)film.columns;
            head.fillParams[1] = (float)film.rows;
            head.fillParams[2] = film.rate;
        }
        head.sky[0] = layer.sky.x;
        head.sky[1] = layer.sky.y;
        head.sky[2] = layer.sky.daylight;
        head.sky[3] = layer.sky.cover;
        head.waves[0] = layer.waveDrift;
        head.waves[1] = layer.wind;
        head.waves[3] = layer.shimmer;
        for (int k = 0; k < SeaWaves::kTiles * SeaWaves::kLevels; ++k)
            head.seaLost[k] = waves_->lostSlope(k / SeaWaves::kLevels, k % SeaWaves::kLevels);
        const size_t words = ((size_t)layer.cols * (size_t)layer.rows + 31) / 32;
        const bool masked = words > 0 && layer.solid.size() >= words && layer.shade.size() >= words;
        head.mask[0] = layer.col0;
        head.mask[1] = layer.row0;
        head.mask[2] = masked ? layer.cols : 0;
        head.mask[3] = masked ? layer.rows : 0;
        // The light image covers the picture pixels of the view (one more: the view rarely begins on a whole one)
        const float pp = std::max(l.pixelsPerMeter / 8.0f, 0.01f); // screen pixels per picture pixel
        const int lightCols = std::clamp((int)std::ceil(layer.viewW / pp) + 1, 1, maxLightCols_);
        const int lightRows = std::clamp((int)std::ceil(layer.viewH / pp) + 1, 1, maxLightRows_);
        head.lightMap[0] = (int)std::floor((layer.viewX - l.originX) / pp);
        head.lightMap[1] = (int)std::floor((layer.viewY - l.originY) / pp);
        head.lightMap[2] = lightCols;
        head.lightMap[3] = lightRows;
        for (size_t k = 0; k < lamps; ++k) {
            const FlatLight& from = layer.lights[k];
            LayerData::Lamp& lamp = head.lamps[k];
            lamp.place[0] = from.x;
            lamp.place[1] = from.y;
            lamp.place[2] = from.radius;
            lamp.place[3] = from.strength;
            std::copy(from.color, from.color + 3, lamp.color);
            lamp.line[0] = from.halfX, lamp.line[1] = from.halfY;
            if (soft) { // (in the pixels it is drawn with)
                for (int c = 0; c < 3; ++c) lamp.place[c] *= scale;
                lamp.line[0] *= scale, lamp.line[1] *= scale;
            }
        }
        const size_t maskBytes = masked ? words * sizeof(uint32_t) : sizeof(uint32_t); // (never an empty array)
        data_.assign(sizeof head + 2 * maskBytes, std::byte{0});
        std::memcpy(data_.data(), &head, sizeof head);
        if (masked) {
            std::memcpy(data_.data() + sizeof head, layer.solid.data(), maskBytes);
            std::memcpy(data_.data() + sizeof head + maskBytes, layer.shade.data(), maskBytes);
        }
        VkBuffer data = dataBuffers_[(size_t)(t * kMaxLayers + i)].upload(ctx, frameSlot, data_);

        // (the slot's last frame is done - the renderer waited for its fence - so its sets may be written again)
        LightImage& light = lights_[t][i];
        const VkExtent2D lightExtent{2u * (uint32_t)lightCols, (uint32_t)lightRows}; // (two fields side by side)
        // Screen-only ground can use a local light directly, without the shadow pass.
        // Look at each recorded quad, since the current drawing state can change between them.
        const bool needsMap = std::any_of(layer.quads.begin(), layer.quads.end(), [](const FlatQuad& q) {
            return ((int)q.flags & FlatLayer::Lit) != 0;
        });
        if (needsMap) ensureLight(ctx, light, lightExtent.width, lightExtent.height);
        const VkDescriptorSet set = sets_[t][frameSlot][i], lightSet = lightSets_[t][frameSlot][i];
        const VkDescriptorImageInfo imageInfo{.sampler = sampler, .imageView = sprites,
                                              .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo lightInfo{.sampler = sampler, .imageView = needsMap ? light.view : sprites,
                                              .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorBufferInfo bufferInfo{.buffer = data, .offset = 0, .range = VK_WHOLE_SIZE};
        // Its ground of pixels (or the see-through one: the binding is never empty; a ground in depth stands in its place)
        const bool painted = layer.ground.rgba && !layer.ground.rgba->empty() && !layer.relief;
        if (painted) updateGround(ctx, cmd, grounds_[t][i], layer.ground, groundStaging_[(size_t)(t * kMaxLayers + i)], frameSlot);
        const VkDescriptorImageInfo groundInfo{.sampler = sampler, .imageView = painted ? grounds_[t][i].view : noGround_.view,
                                               .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo overInfo{.sampler = sampler, .imageView = hidden ? relief_.pictureView(t) : noGround_.view,
                                             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo islandInfo{.sampler = islandSampler_, .imageView = shore ? islands_[t].whole : noGround_.view,
                                               .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo seaInfo{.sampler = seaSampler_, .imageView = seas_[t].view,
                                            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &imageInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bufferInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 2, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &lightInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 3, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &groundInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 4, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &seaInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 5, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &overInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 6, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &islandInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = lightSet, .dstBinding = 0, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bufferInfo},
        };
        const uint32_t count = (uint32_t)std::size(writes) - (needsMap ? 0u : 1u);
        vkUpdateDescriptorSets(ctx.device(), count, writes, 0, nullptr);
        shown.layers[i].set = set;
        if (!needsMap) continue;

        // The light image of this frame: what it held is of no use (the map has moved)
        barrier(cmd, light.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        const VkRenderingAttachmentInfo color{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = light.view,
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // (every pixel of the part in use is written)
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        const VkRenderingInfo info{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.extent = lightExtent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &color,
        };
        vkCmdBeginRendering(cmd, &info);
        const VkViewport viewport{0, 0, (float)lightExtent.width, (float)lightExtent.height, 0, 1};
        const VkRect2D scissor{{0, 0}, lightExtent};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lightPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lightLayout_, 0, 1, &lightSet, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
        barrier(cmd, light.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    if (coast >= 0) shrinkIsland(ctx.device(), cmd, frameSlot, t, coast, screen, small);
    for (int i = 0; i < shown.count; ++i)
        if (shown.layers[i].soft) drawSoft(ctx, cmd, t, i, screen, small);
    if (deep && (quality_.bloom || quality_.shafts > 0)) relief_.prepareGlow(ctx, cmd, t, shineOf(layers, covered, screen, quality_.shafts));
    return true;
}

void FlatRenderer::dropIsland(VkDevice device, Island& island) {
    for (VkImageView view : {island.view, island.whole}) vkDestroyImageView(device, view, nullptr);
    vkDestroyImage(device, island.image, nullptr);
    vkFreeMemory(device, island.memory, nullptr);
    island.view = island.whole = VK_NULL_HANDLE;
    island.image = VK_NULL_HANDLE;
    island.memory = VK_NULL_HANDLE;
    island.extent = {};
}

void FlatRenderer::ensureIsland(const VulkanContext& ctx, Island& island, VkExtent2D screen) {
    const VkExtent2D extent{std::max((screen.width + 3) / 4, 1u << (kIslandLevels - 1)), std::max((screen.height + 3) / 4, 1u << (kIslandLevels - 1))};
    if (island.extent.width == extent.width && island.extent.height == extent.height) return;
    VkDevice device = ctx.device();
    if (island.image) VK_CHECK(vkDeviceWaitIdle(device)); // (another size of the window: frames in flight still read it)
    dropIsland(device, island);
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kIslandFormat,
        .extent = {extent.width, extent.height, 1},
        .mipLevels = kIslandLevels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &island.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, island.image, &req);
    const VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &island.memory));
    VK_CHECK(vkBindImageMemory(device, island.image, island.memory, 0));
    auto viewOf = [&](uint32_t levels, VkImageView& view) {
        const VkImageViewCreateInfo viewInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = island.image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = kIslandFormat,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = levels, .layerCount = 1},
        };
        VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &view));
    };
    viewOf(1, island.view);
    viewOf(kIslandLevels, island.whole);
    island.extent = extent;
}

void FlatRenderer::shrinkIsland(VkDevice device, VkCommandBuffer cmd, int frameSlot, int target, int ground, VkExtent2D screen, VkExtent2D small) {
    Island&      island = islands_[target];
    const Shown& s = targets_[target].layers[ground];
    // (the frame before may still read it in its sea; what it held is of no use)
    barrier(cmd, island.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = island.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = island.extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    // (a pixel is four by four of the picture; the image may be a little larger)
    const VkViewport viewport{0, 0, (float)small.width / 4, (float)small.height / 4, 0, 1};
    const VkRect2D   scissor{{0, 0}, {std::min((small.width + 3) / 4, island.extent.width), std::min((small.height + 3) / 4, island.extent.height)}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (s.relief) {
        const VkDescriptorImageInfo picture{.sampler = islandSampler_, .imageView = relief_.pictureView(target),
                                            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorSet set = island.source[frameSlot];
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
                                         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &picture};
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, islandPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, islandLayout_, 0, 1, &set, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    } else { // a painted ground: its quad once more, small
        const PushConstants pc{.screen = {(float)screen.width, (float)screen.height}, .srgbTarget = 1};
        const VkDeviceSize  offset = 0;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, paintedPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &s.set, 0, nullptr);
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdBindVertexBuffers(cmd, 0, 1, &targets_[target].quads, &offset);
        vkCmdDraw(cmd, 6, 1, 0, s.first);
    }
    vkCmdEndRendering(cmd);
    // Each level from the one before
    VkOffset3D size{(int32_t)island.extent.width, (int32_t)island.extent.height, 1};
    for (uint32_t level = 0; level < kIslandLevels; ++level) {
        const bool first = level == 0, last = level + 1 == kIslandLevels;
        barrier(cmd, island.image, first ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, first ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_2_BLIT_BIT,
                first ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT, level, 1);
        if (last) break;
        barrier(cmd, island.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                // (the frame before may still read this level: every one waits for the drawing that began this picture)
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT, 0, VK_PIPELINE_STAGE_2_BLIT_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT, level + 1, 1);
        const VkOffset3D half{std::max(size.x / 2, 1), std::max(size.y / 2, 1), 1};
        const VkImageBlit region{
            .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level, .layerCount = 1},
            .srcOffsets = {{0, 0, 0}, size},
            .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level + 1, .layerCount = 1},
            .dstOffsets = {{0, 0, 0}, half},
        };
        vkCmdBlitImage(cmd, island.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, island.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
                       VK_FILTER_LINEAR);
        size = half;
    }
    barrier(cmd, island.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_BLIT_BIT,
            VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void FlatRenderer::draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t index) {
    const Target& shown = targets_[std::clamp(target, 0, kMaxTargets - 1)];
    if (index >= (size_t)shown.count || shown.quads == VK_NULL_HANDLE) return;
    const Shown& s = shown.layers[index];
    auto inside = [&](VkRect2D clip) { // (of the screen)
        clip.offset.x = std::min(clip.offset.x, (int32_t)screen.width);
        clip.offset.y = std::min(clip.offset.y, (int32_t)screen.height);
        clip.extent.width = std::min(clip.extent.width, screen.width - (uint32_t)clip.offset.x);
        clip.extent.height = std::min(clip.extent.height, screen.height - (uint32_t)clip.offset.y);
        return clip;
    };
    if (s.relief) {
        const VkRect2D all = inside(s.reliefClip);
        vkCmdSetScissor(cmd, 0, 1, &all);
        if (all.extent.width > 0 && all.extent.height > 0) relief_.draw(cmd, screen, std::clamp(target, 0, kMaxTargets - 1));
        const VkRect2D whole{.extent = screen};
        vkCmdSetScissor(cmd, 0, 1, &whole);
    }
    // (when all of the scene is drawn: its light over all of it)
    const auto glow = [&] {
        if ((int)index != shown.last) return;
        const VkRect2D all = inside(shown.layers[shown.glowOf].reliefClip), whole{.extent = screen};
        if (all.extent.width == 0 || all.extent.height == 0) return;
        vkCmdSetScissor(cmd, 0, 1, &all);
        relief_.drawGlow(cmd, screen, std::clamp(target, 0, kMaxTargets - 1));
        vkCmdSetScissor(cmd, 0, 1, &whole);
    };
    const VkRect2D clip = inside(s.clip);
    if (s.count == 0 || clip.extent.width == 0 || clip.extent.height == 0) return glow();
    const PushConstants pc{
        .screen = {(float)screen.width, (float)screen.height},
        .srgbTarget = srgbTarget_ ? 1.0f : 0.0f,
    };
    vkCmdSetScissor(cmd, 0, 1, &clip);
    if (s.soft) {
        const EnlargeConstants enlarge{srgbTarget_ ? 1.0f : 0.0f, 0.5f, {(float)screen.width, (float)screen.height}};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, enlargePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, enlargeLayout_, 0, 1, &softs_[std::clamp(target, 0, kMaxTargets - 1)][index].set, 0, nullptr);
        vkCmdPushConstants(cmd, enlargeLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof enlarge, &enlarge);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        const VkRect2D whole{.extent = screen};
        vkCmdSetScissor(cmd, 0, 1, &whole);
        return glow();
    }
    const uint32_t skipped = s.relief ? 1 : 0; // (the painted ground)
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &s.set, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &shown.quads, &offset);
    if (s.count > skipped) vkCmdDraw(cmd, 6, s.count - skipped, 0, s.first + skipped);
    const VkRect2D whole{.extent = screen};
    vkCmdSetScissor(cmd, 0, 1, &whole);
    glow();
}

FlatRenderer::Behind FlatRenderer::behind(int target, VkExtent2D screen) const {
    const int     t = std::clamp(target, 0, kMaxTargets - 1);
    const Target& shown = targets_[t];
    if (shown.last < 0 || !relief_.pictureSet(t)) return {};
    const VkRect2D& clip = shown.layers[shown.glowOf].reliefClip;
    if (clip.offset.x > 0 || clip.offset.y > 0 || clip.extent.width < screen.width || clip.extent.height < screen.height) return {}; // (cut off at a panel)
    return {shown.glowOf, relief_.pictureSet(t), relief_.smaller(t, screen)};
}

void FlatRenderer::drawSoft(const VulkanContext& ctx, VkCommandBuffer cmd, int target, int index, VkExtent2D screen, VkExtent2D small) {
    Soft&        soft = softs_[target][index];
    const Shown& s = targets_[target].layers[index];
    if (soft.extent.width != small.width || soft.extent.height != small.height) {
        if (soft.extent.width) VK_CHECK(vkDeviceWaitIdle(ctx.device())); // (another size of the window: frames in flight still read it)
        soft.image.destroy(ctx.device());
        soft.image.create(ctx, kIslandFormat, small, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
        soft.extent = small;
        const VkDescriptorImageInfo picture{.sampler = islandSampler_, .imageView = soft.image.view(), .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = soft.set, .dstBinding = 0, .descriptorCount = 1,
                                         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &picture};
        vkUpdateDescriptorSets(ctx.device(), 1, &write, 0, nullptr);
    }
    barrier(cmd, soft.image.image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = soft.image.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, // (nothing covered)
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo info{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {.extent = small}, .layerCount = 1,
                               .colorAttachmentCount = 1, .pColorAttachments = &color};
    vkCmdBeginRendering(cmd, &info);
    // (its rectangles keep their places on the screen: only the pixels are larger)
    const VkViewport viewport{0, 0, (float)small.width, (float)small.height, 0, 1};
    const VkRect2D   scissor{{0, 0}, small};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    const PushConstants pc{.screen = {(float)screen.width, (float)screen.height}, .srgbTarget = 1};
    const VkDeviceSize  offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, softPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &s.set, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdBindVertexBuffers(cmd, 0, 1, &targets_[target].quads, &offset);
    vkCmdDraw(cmd, 6, s.count, 0, s.first);
    vkCmdEndRendering(cmd);
    barrier(cmd, soft.image.image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}
