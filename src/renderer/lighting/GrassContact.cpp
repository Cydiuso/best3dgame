#include "renderer/lighting/GrassContact.h"

#include <cmath>
#include <cstddef>

#include "renderer/GrassData.h"
#include "renderer/passes/GrassRenderer.h"
#include "renderer/passes/PostShared.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VulkanContext.h"

using namespace post_detail;

namespace {

const uint32_t kVertSpv[] = {
#include "grasscontact.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "grasscontact.frag.inc"
};

// Muss zu Params in shaders/grasscontact.vert passen
struct Params {
    float area[4]; // Ecke x, z (m), 1 / Kantenlänge (1/m)
};

constexpr VkFormat kFormat = VK_FORMAT_R8_UNORM; // Verdeckung 0..1, Summe der Flecken (Mischen sättigt bei 1)
constexpr float    kTexel = 2.0f * GrassContact::kHalfExtent / (float)GrassContact::kSize;

// Wie die Instanzen des Grases (GrassRenderer), nur ein Viereck je Büschel
const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(GrassInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT,
     .offset = (uint32_t)offsetof(GrassInstance, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM,
     .offset = (uint32_t)offsetof(GrassInstance, rotation)},
};

} // namespace

void GrassContact::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    sampler_ = makeSampler(device, VK_FILTER_LINEAR);
    layout_ = createPipelineLayout(device, sizeof(Params));
    // Addieren: Ausgabe (Verdeckung, 0, 0, Alpha 0) mit vormultipliziertem Mischen = Ziel + Ausgabe
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = layout_,
        .target = {.color = kFormat},
        .vertexInput = {kBindings, kAttributes},
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
    image_.create(ctx, kFormat, {kSize, kSize}, VK_SAMPLE_COUNT_1_BIT,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    // Gleich lesbar: Set 0 verweist immer darauf (ungültig, bis das erste Gras gezeichnet ist: area().w = 0)
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        transition(cmd, image_.image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
}

void GrassContact::destroy(VkDevice device) {
    image_.destroy(device);
    vkDestroyPipeline(device, pipeline_, nullptr);
    vkDestroyPipelineLayout(device, layout_, nullptr);
    vkDestroySampler(device, sampler_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
}

void GrassContact::area(float out[4]) const {
    out[0] = originX_;
    out[1] = originZ_;
    out[2] = 1.0f / (2.0f * kHalfExtent);
    out[3] = valid_ ? 1.0f : 0.0f;
}

void GrassContact::update(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, GrassRenderer& grass,
                          const Vec3& camera) {
    const float centerX = originX_ + kHalfExtent, centerZ = originZ_ + kHalfExtent;
    const bool moved = std::max(std::abs(camera.x - centerX), std::abs(camera.z - centerZ)) > kRecenterDistance;
    if (!dirty_ && valid_ && !moved) return;
    dirty_ = false;
    // Ecke auf ganze Pixel: dieselben Büschel landen immer auf denselben Pixeln (kein Flimmern beim Neuzeichnen)
    originX_ = std::round(camera.x / kTexel) * kTexel - kHalfExtent;
    originZ_ = std::round(camera.z / kTexel) * kTexel - kHalfExtent;

    // Frames davor lesen das Bild evtl. noch (dieselbe Queue): die Barriere wartet darauf
    transition(cmd, image_.image(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = image_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRect2D full{.extent = {kSize, kSize}};
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = full,
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{.width = (float)kSize, .height = (float)kSize, .maxDepth = 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &full);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const Params params{.area = {originX_, originZ_, 1.0f / (2.0f * kHalfExtent), 0.0f}};
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof params,
                       &params);
    // Etwas über den Rand hinaus: Flecken von Büscheln knapp außerhalb reichen hinein
    grass.drawTufts(ctx, cmd, frameSlot, originX_ - 1.0f, originZ_ - 1.0f, originX_ + 2.0f * kHalfExtent + 1.0f,
                    originZ_ + 2.0f * kHalfExtent + 1.0f, 6);
    vkCmdEndRendering(cmd);
    transition(cmd, image_.image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    valid_ = true;
}
