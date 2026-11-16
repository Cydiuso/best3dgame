#include "renderer/lighting/TerrainShadow.h"

#include <cmath>

#include "renderer/passes/PostShared.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

using namespace post_detail;

namespace {

const uint32_t kPostVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kTerrainShadowFragSpv[] = {
#include "terrainshadow.frag.inc"
};

// Muss zu Params in shaders/terrainshadow.frag passen
struct Params {
    float area[4]; // Ecke x, z (m), Kantenlänge eines Pixels (m), höchster Gipfel (m)
    float sun[4];  // Richtung zur Lichtquelle
};

constexpr VkFormat kFormat = VK_FORMAT_R16G16_SFLOAT; // Höhe bis ±65504 m, im Tal auf ~0,1 m genau

constexpr float kTexel = 2.0f * TerrainShadow::kHalfExtent / (float)TerrainShadow::kSize;

} // namespace

void TerrainShadow::init(const VulkanContext& ctx, VkDescriptorSetLayout terrainSetLayout,
                         VkDescriptorSetLayout emptySetLayout) {
    VkDevice device = ctx.device();
    sampler_ = makeSampler(device, VK_FILTER_LINEAR); // Höhen bilinear: weiche, nicht treppige Schattenkanten
    const VkDescriptorSetLayout sets[] = {emptySetLayout, emptySetLayout, terrainSetLayout};
    layout_ = createPipelineLayout(device, sizeof(Params), sets);
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kPostVertSpv,
        .fragmentSpirv = kTerrainShadowFragSpv,
        .layout = layout_,
        .target = {.color = kFormat},
    });
    for (AttachmentImage& image : images_)
        image.create(ctx, kFormat, {kSize, kSize}, VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    // Gleich lesbar: Set 0 verweist immer auf eine der Karten (ungültig, bis die erste gerechnet ist: area().w = 0)
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        for (const AttachmentImage& image : images_)
            transition(cmd, image.image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
}

void TerrainShadow::destroy(VkDevice device) {
    for (AttachmentImage& image : images_) image.destroy(device);
    vkDestroyPipeline(device, pipeline_, nullptr);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
}

void TerrainShadow::invalidate(float maxHeight) {
    maxHeight_ = maxHeight;
    maps_[0].valid = maps_[1].valid = false;
    dirty_ = true;
}

void TerrainShadow::area(float out[4]) const {
    const Map& map = maps_[front_];
    out[0] = map.originX;
    out[1] = map.originZ;
    out[2] = 1.0f / (2.0f * kHalfExtent);
    out[3] = map.valid ? 1.0f : 0.0f;
}

void TerrainShadow::update(VkCommandBuffer cmd, VkDescriptorSet terrainSet, const Vec3& camera, const Vec3& light) {
    if (terrainSet == VK_NULL_HANDLE || maxHeight_ <= 0.0f) return; // noch kein Gelände
    const int back = 1 - front_;

    // Neu rechnen? Sonne gewandert, Kamera aus dem Bereich gelaufen oder neues Gelände (das bricht auch eine laufende
    // Neuberechnung ab: sie fängt mit dem neuen Gelände von vorn an)
    const Map& current = maps_[front_];
    const float centerX = current.originX + kHalfExtent, centerZ = current.originZ + kHalfExtent;
    const bool moved = std::hypot(camera.x - centerX, camera.z - centerZ) > kRecenterDistance;
    const bool turned = dot(current.light, light) < std::cos(kRebuildAngle);
    const bool building = nextStrip_ >= 0;
    if (dirty_ || (!building && (!current.valid || moved || turned))) {
        dirty_ = false;
        Map& next = maps_[back];
        next.originX = std::round(camera.x / kCenterSnap) * kCenterSnap - kHalfExtent;
        next.originZ = std::round(camera.z / kCenterSnap) * kCenterSnap - kHalfExtent;
        next.light = light;
        next.valid = false;
        nextStrip_ = 0;
        // Die Karte war lesbar (Frames vorher, evtl. noch in Arbeit auf derselben Queue) -> Zeichenziel
        if (!building)
            transition(cmd, images_[back].image(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, 0,
                       VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    } else if (!building) {
        return;
    }

    // Ein Streifen Zeilen; jedes Pixel darin wird geschrieben
    const Map& next = maps_[back];
    const uint32_t rows = kSize / kStrips;
    const VkRect2D strip{.offset = {0, (int32_t)(rows * (uint32_t)nextStrip_)}, .extent = {kSize, rows}};
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = images_[back].view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = strip,
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{.width = (float)kSize, .height = (float)kSize, .maxDepth = 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &strip);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2, 1, &terrainSet, 0, nullptr);
    const Params params{
        .area = {next.originX, next.originZ, kTexel, maxHeight_},
        .sun = {next.light.x, next.light.y, next.light.z, 0.0f},
    };
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof params,
                       &params);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);

    if (++nextStrip_ < (int)kStrips) return;
    // Fertig: lesbar machen (auch für Vertex-Shader: Gras, Bäume, Teilchen) und tauschen
    transition(cmd, images_[back].image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    maps_[back].valid = true;
    front_ = back;
    nextStrip_ = -1;
}
