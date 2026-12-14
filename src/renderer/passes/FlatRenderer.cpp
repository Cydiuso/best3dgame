// The picture of a map in 2D on the GPU (see FlatRenderer.h)
#include "renderer/passes/FlatRenderer.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <span>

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

} // namespace

void FlatRenderer::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    // Binding 0: the sprite atlas, binding 1: the data of the layer (see flat.frag)
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)std::size(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    constexpr uint32_t kSets = kMaxTargets * DynamicBuffer::kMaxSlots * kMaxLayers;
    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSets},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSets},
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSets,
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
    layout_ = createPipelineLayout(device, sizeof(PushConstants), setLayout_);
    quadBuffers_.assign(kMaxTargets, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT});
    dataBuffers_.assign(kMaxTargets * kMaxLayers, DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT});
}

void FlatRenderer::createPipelines(VkDevice device, const TargetFormat& target) {
    srgbTarget_ = target.color == VK_FORMAT_B8G8R8A8_SRGB || target.color == VK_FORMAT_R8G8B8A8_SRGB;
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
    });
}

void FlatRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void FlatRenderer::destroy(VkDevice device) {
    for (DynamicBuffer& b : quadBuffers_) b.destroy(device);
    for (DynamicBuffer& b : dataBuffers_) b.destroy(device);
    quadBuffers_.clear();
    dataBuffers_.clear();
    destroyPipelines(device);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    layout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
}

void FlatRenderer::prepare(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, int target,
                           VkImageView sprites, VkSampler sampler) {
    const int t = std::clamp(target, 0, kMaxTargets - 1);
    Target& shown = targets_[t];
    const std::span<const FlatLayer> layers = overlay.flats();
    shown.count = (int)std::min(layers.size(), (size_t)kMaxLayers);
    shown.quads = VK_NULL_HANDLE;
    if (shown.count == 0) return;

    // The quads of all layers in one buffer, each layer a run of it
    quads_.clear();
    for (int i = 0; i < shown.count; ++i) {
        const FlatLayer& layer = layers[(size_t)i];
        Shown& s = shown.layers[i];
        s.first = (uint32_t)quads_.size();
        s.count = (uint32_t)layer.quads.size();
        for (FlatQuad q : layer.quads) {
            // 0xRRGGBBAA -> bytes R, G, B, A in memory
            q.color = ((q.color >> 24) & 0xFF) | ((q.color >> 8) & 0xFF00) | ((q.color << 8) & 0xFF0000) |
                      ((q.color & 0xFF) << 24);
            quads_.push_back(q);
        }
        // (clipped to its rectangle of the screen; whole pixels)
        const float x0 = std::max(layer.viewX, 0.0f), y0 = std::max(layer.viewY, 0.0f);
        const float x1 = layer.viewX + layer.viewW, y1 = layer.viewY + layer.viewH;
        s.clip = {{(int32_t)x0, (int32_t)y0},
                  {(uint32_t)std::max(x1 - x0, 0.0f), (uint32_t)std::max(y1 - y0, 0.0f)}};
    }
    shown.quads = quadBuffers_[(size_t)t].upload(ctx, frameSlot, std::as_bytes(std::span(quads_)));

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
        std::copy(l.ambient, l.ambient + 3, head.ambient);
        std::copy(l.sunDirection, l.sunDirection + 3, head.sunDirection);
        std::copy(l.sun, l.sun + 3, head.sun);
        const size_t words = ((size_t)layer.cols * (size_t)layer.rows + 31) / 32;
        const bool masked = words > 0 && layer.solid.size() >= words && layer.shade.size() >= words;
        head.mask[0] = layer.col0;
        head.mask[1] = layer.row0;
        head.mask[2] = masked ? layer.cols : 0;
        head.mask[3] = masked ? layer.rows : 0;
        for (size_t k = 0; k < lamps; ++k) {
            const FlatLight& from = layer.lights[k];
            LayerData::Lamp& lamp = head.lamps[k];
            lamp.place[0] = from.x;
            lamp.place[1] = from.y;
            lamp.place[2] = from.radius;
            lamp.place[3] = from.strength;
            std::copy(from.color, from.color + 3, lamp.color);
        }
        const size_t maskBytes = masked ? words * sizeof(uint32_t) : sizeof(uint32_t); // (never an empty array)
        data_.assign(sizeof head + 2 * maskBytes, std::byte{0});
        std::memcpy(data_.data(), &head, sizeof head);
        if (masked) {
            std::memcpy(data_.data() + sizeof head, layer.solid.data(), maskBytes);
            std::memcpy(data_.data() + sizeof head + maskBytes, layer.shade.data(), maskBytes);
        }
        VkBuffer data = dataBuffers_[(size_t)(t * kMaxLayers + i)].upload(ctx, frameSlot, data_);

        // (the slot's last frame is done - the renderer waited for its fence - so its set may be written again)
        const VkDescriptorSet set = sets_[t][frameSlot][i];
        const VkDescriptorImageInfo imageInfo{.sampler = sampler, .imageView = sprites,
                                              .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorBufferInfo bufferInfo{.buffer = data, .offset = 0, .range = VK_WHOLE_SIZE};
        const VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &imageInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bufferInfo},
        };
        vkUpdateDescriptorSets(ctx.device(), (uint32_t)std::size(writes), writes, 0, nullptr);
        shown.layers[i].set = set;
    }
}

void FlatRenderer::draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t index) {
    const Target& shown = targets_[std::clamp(target, 0, kMaxTargets - 1)];
    if (index >= (size_t)shown.count || shown.quads == VK_NULL_HANDLE) return;
    const Shown& s = shown.layers[index];
    // (its rectangle inside the screen)
    VkRect2D clip = s.clip;
    clip.offset.x = std::min(clip.offset.x, (int32_t)screen.width);
    clip.offset.y = std::min(clip.offset.y, (int32_t)screen.height);
    clip.extent.width = std::min(clip.extent.width, screen.width - (uint32_t)clip.offset.x);
    clip.extent.height = std::min(clip.extent.height, screen.height - (uint32_t)clip.offset.y);
    if (s.count == 0 || clip.extent.width == 0 || clip.extent.height == 0) return;
    const PushConstants pc{
        .screen = {(float)screen.width, (float)screen.height},
        .srgbTarget = srgbTarget_ ? 1.0f : 0.0f,
    };
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &s.set, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdSetScissor(cmd, 0, 1, &clip);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &shown.quads, &offset);
    vkCmdDraw(cmd, 6, s.count, 0, s.first);
    const VkRect2D whole{.extent = screen};
    vkCmdSetScissor(cmd, 0, 1, &whole);
}
