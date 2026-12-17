#include "renderer/lighting/ShadowMaps.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "renderer/Camera.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

// Must match ShadowCascades in shaders/shadow.glsl
struct Uniforms {
    float cascade[ShadowMaps::kCascades][16];
    float texel[ShadowMaps::kCascades];   // pixel size of the cascades in m
    float uvScale[ShadowMaps::kCascades]; // used share of the layer per cascade (corner at 0,0)
    float info[4];                        // x = 1 / size of the layer in pixels
};

// Shadow casters are captured this far beyond the sphere of a cascade (towards the sun): tall trees outside the picture
// still cast their shadow into it (m). Everything else (models, props, figures) is drawn with depth clamp where the GPU
// offers it: farther towards the sun it lands at depth 0 and still casts - a mountain at a low sun shades the same
// places from wherever one looks, also into the small near cascades (Renderer::createPipelines)
constexpr float kCasterReach = 120.0f;

} // namespace

void ShadowMaps::init(const VulkanContext& ctx, VkFormat depthFormat) {
    VkDevice device = ctx.device();

    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = depthFormat,
        .extent = {kSize, kSize, 1},
        .mipLevels = 1,
        .arrayLayers = kCascades,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &image_));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, image_, &req);
    const VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &memory_));
    VK_CHECK(vkBindImageMemory(device, image_, memory_, 0));

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image_,
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        .format = depthFormat,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = kCascades},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &arrayView_));
    for (int c = 0; c < kCascades; ++c) { // per cascade a view as a drawing target
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1,
                                     .baseArrayLayer = (uint32_t)c, .layerCount = 1};
        VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &layerViews_[c]));
    }

    // Comparison sampler: returns directly "point closer to the sun than the depth image" (1) or not (0), averaged over
    // 2x2 pixels with linear filtering (soft edge) – if the format can do that
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(ctx.physicalDevice(), depthFormat, &props);
    const bool linear = props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    const VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .compareEnable = VK_TRUE,
        .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
        .maxLod = 0.0f,
    };
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_));

    // At first everything "infinitely far" (= sun everywhere), readable in the shader
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkImageSubresourceRange all{.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1,
                                          .layerCount = kCascades};
        VkImageMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
            .dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT,
            .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image_,
            .subresourceRange = all,
        };
        VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                             .pImageMemoryBarriers = &barrier};
        vkCmdPipelineBarrier2(cmd, &dep);
        // Do not call it "far": on Windows far is an (empty) macro from windef.h
        const VkClearDepthStencilValue farthest{.depth = 1.0f};
        vkCmdClearDepthStencilImage(cmd, image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &farthest, 1, &all);
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier2(cmd, &dep);
    });

    // Set 0 of the world shaders with shadow maps: binding 0 = depth images, 1 = cascades (leaves and grass already
    // read in the vertex shader)
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = stages},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1, .stageFlags = stages},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)std::size(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSlots},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kSlots},
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSlots,
        .poolSizeCount = (uint32_t)std::size(poolSizes),
        .pPoolSizes = poolSizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));

    for (Slot& slot : slots_) {
        slot.uniforms = createBuffer(ctx, sizeof(Uniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK_CHECK(vkMapMemory(device, slot.uniforms.memory, 0, VK_WHOLE_SIZE, 0, &slot.mapped));
        memset(slot.mapped, 0, sizeof(Uniforms)); // null matrices: everything lies outside -> full sun

        const VkDescriptorSetAllocateInfo alloc{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &setLayout_,
        };
        VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &slot.set));
        const VkDescriptorImageInfo imageInfo2{
            .sampler = sampler_,
            .imageView = arrayView_,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        const VkDescriptorBufferInfo bufferInfo{.buffer = slot.uniforms.buffer, .range = VK_WHOLE_SIZE};
        const VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 0,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             .pImageInfo = &imageInfo2},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 1,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bufferInfo},
        };
        vkUpdateDescriptorSets(device, (uint32_t)std::size(writes), writes, 0, nullptr);
    }
}

void ShadowMaps::destroy(VkDevice device) {
    for (Slot& slot : slots_) {
        if (slot.mapped) vkUnmapMemory(device, slot.uniforms.memory);
        slot.mapped = nullptr;
        destroyBuffer(device, slot.uniforms);
        slot.set = VK_NULL_HANDLE;
    }
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    for (VkImageView& v : layerViews_) {
        vkDestroyImageView(device, v, nullptr);
        v = VK_NULL_HANDLE;
    }
    vkDestroyImageView(device, arrayView_, nullptr);
    vkDestroyImage(device, image_, nullptr);
    vkFreeMemory(device, memory_, nullptr);
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    arrayView_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
}

void ShadowMaps::update(int slot, const Camera& camera, float aspect, const Vec3& sunDirection, uint32_t redraw) {
    const Vec3 l = normalize(sunDirection);
    // Axes of the depth image: across the sun (with the sun almost at the zenith another helper axis)
    const Vec3 helper = std::abs(l.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 right = normalize(cross(helper, l));
    const Vec3 up = cross(l, right);

    const Vec3 forward = forwardFromYawPitch(camera.yaw, camera.pitch);
    const float tanY = std::tan(radians(camera.fovYDegrees) * 0.5f), tanX = tanY * aspect;
    const float k = tanX * tanX + tanY * tanY; // (distance of the corner from the axis / depth)²

    float nearDist = camera.zNear;
    for (int c = 0; c < kCascades; ++c) {
        const float farDist = kSplits[c];
        if (!(redraw & (1u << c))) { // stays as it was last drawn
            nearDist = farDist;
            continue;
        }
        // Smallest sphere around the section nearDist..farDist of the view frustum: center on the view axis. The radius
        // does not depend on the view direction – so the size of the image does not change when looking around.
        const float centerDist = std::min(farDist, 0.5f * (nearDist + farDist) * (1.0f + k));
        float radius = std::sqrt(std::max((farDist - centerDist) * (farDist - centerDist) + farDist * farDist * k,
                                          (centerDist - nearDist) * (centerDist - nearDist) + nearDist * nearDist * k));
        radius = std::ceil(radius * 2.0f) * 0.5f; // rounded to 0.5 m so the grid does not shift
        const Vec3 center = camera.position + forward * centerDist;

        // Snap the center to whole pixels: edges stay at the same spot when moving (no flicker)
        const float texel = 2.0f * radius / (float)resolution(c);
        const float cx = std::floor(dot(right, center) / texel) * texel;
        const float cy = std::floor(dot(up, center) / texel) * texel;
        const float cz = dot(l, center);
        // Depth: 0 = kCasterReach beyond the sphere towards the sun, 1 = back side of the sphere
        const float zNear = cz + radius + kCasterReach, range = 2.0f * radius + kCasterReach;

        Mat4& m = cascades_[c]; // m[column * 4 + row]
        const Vec3 rows[3] = {right * (1.0f / radius), up * (1.0f / radius), l * (-1.0f / range)};
        const float offsets[3] = {-cx / radius, -cy / radius, zNear / range};
        for (int r = 0; r < 3; ++r) {
            m.m[0 * 4 + r] = rows[r].x;
            m.m[1 * 4 + r] = rows[r].y;
            m.m[2 * 4 + r] = rows[r].z;
            m.m[3 * 4 + r] = offsets[r];
        }
        m.m[0 * 4 + 3] = m.m[1 * 4 + 3] = m.m[2 * 4 + 3] = 0.0f;
        m.m[15] = 1.0f;
        texel_[c] = texel;
        nearDist = farDist;
    }

    Uniforms u{};
    for (int c = 0; c < kCascades; ++c) {
        memcpy(u.cascade[c], cascades_[c].m, sizeof u.cascade[c]);
        u.texel[c] = texel_[c];
        u.uvScale[c] = (float)resolution(c) / (float)kSize; // applies, because a level change redraws all
    }
    u.info[0] = 1.0f / (float)kSize;
    memcpy(slots_[slot].mapped, &u, sizeof u);
}
