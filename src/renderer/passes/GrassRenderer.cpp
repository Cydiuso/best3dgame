#include "renderer/passes/GrassRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

#include "renderer/Camera.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "grass.vert.inc"
};
const uint32_t kVertRtSpv[] = {
#include "grass.vert.rt.inc"
};
const uint32_t kVertSmSpv[] = {
#include "grass.vert.sm.inc"
};
const uint32_t kFragSpv[] = {
#include "grass.frag.inc"
};
const uint32_t kFragRtSpv[] = {
#include "grass.frag.rt.inc"
};
const uint32_t kFragSmSpv[] = {
#include "grass.frag.sm.inc"
};

constexpr uint32_t kVerticesPerTuft = 18; // 3 Sprites à 2 Dreiecke

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(GrassInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(GrassInstance, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(GrassInstance, rotation)},
};

} // namespace

void GrassRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target) {
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = shaderFor(target.shadows, kVertSpv, kVertSmSpv, kVertRtSpv),
        .fragmentSpirv = shaderFor(target.shadows, kFragSpv, kFragSmSpv, kFragRtSpv),
        .layout = sceneLayout,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        // Im schlanken Ablauf für Handy-GPUs auch das Gras je 2x2 Pixel: die Halmkanten werden dabei 2 Pixel grob
        // (das Ausschneiden läuft mit), auf dichten Handy-Displays kaum zu sehen – am PC bleibt das Gras fein
        .coarseShading = target.mobile,
        .alphaToCoverage = true,
    });
}

void GrassRenderer::destroy(VkDevice device) {
    instances_.destroy(device);
    destroyPipelines(device);
}

void GrassRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void GrassRenderer::setData(const GrassData& data) {
    data_ = data;
    ++version_;
}

void GrassRenderer::uploadSlot(const VulkanContext& ctx, int frameSlot) {
    if (slotVersion_[frameSlot] == version_) return;
    slotBuffer_[frameSlot] = instances_.upload(ctx, frameSlot, std::as_bytes(std::span(data_.instances)));
    slotVersion_[frameSlot] = version_;
}

void GrassRenderer::drawTufts(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, float minX, float minZ,
                              float maxX, float maxZ, uint32_t verticesPerTuft) {
    if (data_.instances.empty()) return;
    uploadSlot(ctx, frameSlot);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &slotBuffer_[frameSlot], &offset);
    // Benachbarte Stücke liegen im Puffer hintereinander -> zu einem Draw zusammenfassen
    uint32_t runFirst = 0, runCount = 0;
    for (const GrassChunk& c : data_.chunks) {
        if (c.maxX < minX || c.minX > maxX || c.maxZ < minZ || c.minZ > maxZ) continue;
        if (runCount && runFirst + runCount == c.firstInstance) {
            runCount += c.instanceCount;
            continue;
        }
        if (runCount) vkCmdDraw(cmd, verticesPerTuft, runCount, 0, runFirst);
        runFirst = c.firstInstance;
        runCount = c.instanceCount;
    }
    if (runCount) vkCmdDraw(cmd, verticesPerTuft, runCount, 0, runFirst);
}

void GrassRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Camera& camera,
                           float maxDistance) {
    if (data_.instances.empty()) return;
    uploadSlot(ctx, frameSlot);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &slotBuffer_[frameSlot], &offset);

    const float camX = camera.position.x, camZ = camera.position.z;
    const Vec3 forward = forwardFromYawPitch(camera.yaw, 0.0f);
    const float maxDistSq = maxDistance * maxDistance;

    // Benachbarte sichtbare Chunks liegen im Buffer hintereinander -> zu einem Draw zusammenfassen
    uint32_t runFirst = 0, runCount = 0;
    lastTufts_ = 0;
    auto flush = [&] {
        if (runCount) vkCmdDraw(cmd, kVerticesPerTuft, runCount, 0, runFirst);
        lastTufts_ += (int)runCount;
        runCount = 0;
    };

    for (const GrassChunk& c : data_.chunks) {
        // Abstand der Kamera zum Rechteck
        float dx = std::max({c.minX - camX, 0.0f, camX - c.maxX});
        float dz = std::max({c.minZ - camZ, 0.0f, camZ - c.maxZ});
        bool visible = dx * dx + dz * dz <= maxDistSq;

        // Komplett hinter der Kamera?
        if (visible) {
            float cx = (c.minX + c.maxX) * 0.5f - camX, cz = (c.minZ + c.maxZ) * 0.5f - camZ;
            float halfDiagonal = 0.5f * std::hypot(c.maxX - c.minX, c.maxZ - c.minZ);
            visible = cx * forward.x + cz * forward.z > -halfDiagonal;
        }

        if (!visible) {
            flush();
            continue;
        }
        // Ausdünnen (GrassData.h): die Büschel liegen nach Rang sortiert, also nur den vorderen Teil zeichnen –
        // alle, die an der nächsten Stelle des Stücks noch stehen (grass.vert blendet sie je nach Ort einzeln aus)
        const float keep = grassKeep(std::sqrt(dx * dx + dz * dz)) * 255.0f / (1.0f - kGrassRankFade);
        const GrassInstance* first = data_.instances.data() + c.firstInstance;
        const uint32_t count = (uint32_t)(std::partition_point(first, first + c.instanceCount,
                                          [&](const GrassInstance& g) { return (float)g.rotation < keep; }) - first);
        if (runCount && runFirst + runCount == c.firstInstance) {
            runCount += count;
        } else {
            flush();
            runFirst = c.firstInstance;
            runCount = count;
        }
        if (count < c.instanceCount) flush(); // Lücke im Puffer: das nächste Stück beginnt einen neuen Draw
    }
    flush();
}
