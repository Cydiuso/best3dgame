#include "renderer/lighting/ReflectionProbe.h"

#include <cstring>

#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

constexpr float kNear = 0.1f, kFar = 6000.0f; // m: auch die Berge spiegeln sich im Teich

// Blickrichtung, rechts und oben je Würfelseite – so, wie die GPU eine Richtung einer Seite und einem Pixel
// zuordnet (Vulkan-Spezifikation, "Cube Map Face Selection"). Dadurch landet jedes Bild genau dort, wo der Shader
// später mit textureLod(samplerCube, richtung) nachschlägt.
struct FaceBasis {
    Vec3 forward, right, up;
};
constexpr FaceBasis kFaceBasis[ReflectionProbe::kFaces] = {
    {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  // +X
    {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},  // -X
    {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},  // +Y
    {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},  // -Y
    {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},   // +Z
    {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}}, // -Z
};

// Neues Bild mit 6 Ebenen erst leeren, dann für den Shader lesbar machen (clear füllt alle Ebenen)
template <typename Clear>
void clearToShaderRead(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, Clear clear) {
    const VkImageSubresourceRange all{.aspectMask = aspect, .levelCount = 1, .layerCount = ReflectionProbe::kFaces};
    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
        .dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = all,
    };
    VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                         .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dep);
    clear(all);
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace

ReflectionProbe::Cube ReflectionProbe::createCube(const VulkanContext& ctx, VkFormat format, VkImageUsageFlags usage,
                                                  VkImageAspectFlags aspect) {
    VkDevice device = ctx.device();
    Cube cube;
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {kSize, kSize, 1},
        .mipLevels = 1,
        .arrayLayers = kFaces,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &cube.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, cube.image, &req);
    const VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &allocInfo, nullptr, &cube.memory));
    VK_CHECK(vkBindImageMemory(device, cube.image, cube.memory, 0));

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = cube.image,
        .viewType = VK_IMAGE_VIEW_TYPE_CUBE,
        .format = format,
        .subresourceRange = {.aspectMask = aspect, .levelCount = 1, .layerCount = kFaces},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &cube.cubeView));
    for (int f = 0; f < kFaces; ++f) { // je Seite eine 2D-Ansicht als Zeichenziel
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.subresourceRange = {.aspectMask = aspect, .levelCount = 1, .baseArrayLayer = (uint32_t)f,
                                     .layerCount = 1};
        VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &cube.faceViews[f]));
    }
    return cube;
}

void ReflectionProbe::destroyCube(VkDevice device, Cube& cube) {
    for (VkImageView v : cube.faceViews) vkDestroyImageView(device, v, nullptr);
    vkDestroyImageView(device, cube.cubeView, nullptr);
    vkDestroyImage(device, cube.image, nullptr);
    vkFreeMemory(device, cube.memory, nullptr);
    cube = {};
}

void ReflectionProbe::init(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat,
                           VkSampleCountFlagBits samples) {
    VkDevice device = ctx.device();
    colorFormat_ = colorFormat;
    depthFormat_ = depthFormat;

    color_ = createCube(ctx, colorFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    depthCube_ = createCube(ctx, depthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);

    // Bis die Seiten gezeichnet sind (die ersten Frames): neutrales Dunstgrau in unendlicher Ferne (Tiefe 1),
    // lesbar im Shader
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkClearColorValue haze{.float32 = {0.45f, 0.48f, 0.42f, 1.0f}};
        clearToShaderRead(cmd, color_.image, VK_IMAGE_ASPECT_COLOR_BIT, [&](const VkImageSubresourceRange& all) {
            vkCmdClearColorImage(cmd, color_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &haze, 1, &all);
        });
        // Reversed-Z: 0 = fern. Nicht "far" nennen: unter Windows ein (leeres) Makro aus windef.h
        const VkClearDepthStencilValue farthest{.depth = 0.0f};
        clearToShaderRead(cmd, depthCube_.image, VK_IMAGE_ASPECT_DEPTH_BIT, [&](const VkImageSubresourceRange& all) {
            vkCmdClearDepthStencilImage(cmd, depthCube_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &farthest, 1, &all);
        });
    });

    data_ = createBuffer(ctx, 8 * sizeof(float), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkMapMemory(device, data_.memory, 0, VK_WHOLE_SIZE, 0, &dataMapped_));
    const float none[8] = {0, 0, 0, 1, kNear, kFar, (float)mode_, 0};
    memcpy(dataMapped_, none, sizeof none);

    createTargets(ctx, samples);
}

void ReflectionProbe::createTargets(const VulkanContext& ctx, VkSampleCountFlagBits samples) {
    // Ohne MSAA wird direkt in die Würfelseiten gezeichnet, mit MSAA hierhin und dann aufgelöst
    if (samples == VK_SAMPLE_COUNT_1_BIT) return;
    const VkExtent2D extent{kSize, kSize};
    msaaDepth_.create(ctx, depthFormat_, extent, samples, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                      VK_IMAGE_ASPECT_DEPTH_BIT);
    msaaColor_.create(ctx, colorFormat_, extent, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT);
}

void ReflectionProbe::setSamples(const VulkanContext& ctx, VkSampleCountFlagBits samples) {
    msaaDepth_.destroy(ctx.device());
    msaaColor_.destroy(ctx.device());
    createTargets(ctx, samples);
    invalidate();
}

void ReflectionProbe::destroy(VkDevice device) {
    msaaDepth_.destroy(device);
    msaaColor_.destroy(device);
    destroyCube(device, color_);
    destroyCube(device, depthCube_);
    if (dataMapped_) vkUnmapMemory(device, data_.memory);
    dataMapped_ = nullptr;
    destroyBuffer(device, data_);
}

void ReflectionProbe::place(const Vec3& center, float radius) {
    center_ = center;
    radius_ = radius;
    const float data[8] = {center.x, center.y, center.z, radius, kNear, kFar, (float)mode_, 0};
    memcpy(dataMapped_, data, sizeof data);
    placed_ = true;
    invalidate();
}

void ReflectionProbe::setMode(int mode) {
    mode_ = mode;
    if (dataMapped_) static_cast<float*>(dataMapped_)[6] = (float)mode;
}

int ReflectionProbe::takeDirtyFace() {
    for (int i = 0; i < kFaces; ++i) {
        const int f = (nextFace_ + i) % kFaces;
        if (dirtyFaces_ & (1u << f)) {
            dirtyFaces_ &= ~(1u << f);
            nextFace_ = (f + 1) % kFaces;
            return f;
        }
    }
    return -1;
}

Vec3 ReflectionProbe::faceForward(int face) const { return kFaceBasis[face].forward; }

Mat4 ReflectionProbe::faceViewProj(int face) const {
    // Ansichtsmatrix aus den drei Achsen der Seite (Kamera schaut im Ansichtsraum nach -Z, wie fpsView)
    const FaceBasis& b = kFaceBasis[face];
    Mat4 view;
    const Vec3 rows[3] = {b.right, b.up, -b.forward};
    for (int r = 0; r < 3; ++r) {
        view.m[0 * 4 + r] = rows[r].x;
        view.m[1 * 4 + r] = rows[r].y;
        view.m[2 * 4 + r] = rows[r].z;
        view.m[3 * 4 + r] = -(rows[r].x * center_.x + rows[r].y * center_.y + rows[r].z * center_.z);
    }
    view.m[15] = 1.0f;
    return perspectiveVk(radians(90.0f), 1.0f, kNear, kFar) * view;
}
