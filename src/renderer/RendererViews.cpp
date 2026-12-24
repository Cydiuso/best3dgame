#include "renderer/Renderer.h"

#include <cmath>

#include "renderer/Frustum.h"
#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Side views before the main image: shadow maps of the sun, faces of the reflection probe, planar water reflection

using namespace renderer_detail;

bool Renderer::checkProbeMotions(std::span<const TreeMotion> motions) {
    // Signature of all motions nearby; if it changes, the mirror image is outdated (a lying trunk that no longer moves
    // thus costs nothing)
    float signature = 0;
    for (const TreeMotion& m : motions) {
        if (m.tree >= trees_.treeCount()) continue;
        if (length(trees_.treePosition(m.tree) - probe_.center()) > probe_.radius() + 15.0f) continue;
        signature += (float)(m.tree + 1) * 0.001f + m.tilt + m.fade + m.grow + (m.crown ? 1.0f : 0.0f);
        if (m.freeTrunk)
            signature += m.trunkBase.x + m.trunkBase.y + m.trunkBase.z + m.trunkTurn.x + m.trunkTurn.y + m.trunkTurn.z;
    }
    const bool changed = signature != probeMotionSignature_;
    if (changed) probe_.invalidate();
    probeMotionSignature_ = signature;
    return changed;
}

void Renderer::recordShadowMaps(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene) {
    static_assert(ShadowMaps::kSlots == kFramesInFlight);
    // The near cascade every frame, the others alternating: one frame of delay is not noticeable there, and it saves
    // about a third of the cost. On "low" every far cascade only gets its turn every fourth frame (one per frame, none
    // in the fourth): each keeps its own position, so the shadows stay correct, only moving trees and the sun lag a bit
    // there (saves ~1.5 ms on a Radeon 890M)
    static_assert(ShadowMaps::kCascades == 4);
    const uint32_t frameStep = shadowFrame_++;
    const uint32_t farCascades = shadowMaps_.lowDetail() ? (frameStep % 4 < 3 ? 0b0010u << (frameStep % 4) : 0u)
                                                         : (frameStep % 2 == 0 ? 0b0010u : 0b1100u);
    // Lean path (phone): the near cascade too only every second frame, in the frames in between one of the far ones in
    // turn – halves the geometry of the shadow maps per frame; shadows of moving figures then follow at 30 instead of
    // 60 frames per second
    const uint32_t mobileCascades = frameStep % 2 == 0 ? 0b0001u : 0b0010u << (frameStep / 2 % 3);
    const uint32_t redraw = shadowMapsFresh_ ? 0b1111u : mobilePath_ ? mobileCascades : (0b0001u | farCascades);
    shadowMapsFresh_ = false;
    shadowMaps_.update(frameIndex_, frame.camera, sceneAspect(), frame.environment.sunDirection, redraw);

    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkPipelineStageFlags2 readers = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    for (int c = 0; c < ShadowMaps::kCascades; ++c) {
        if (!(redraw & (1u << c))) continue;
        // Every cascade lies in the corner of its layer, as large as its resolution (rest of the layer unused)
        const VkExtent2D extent{shadowMaps_.resolution(c), shadowMaps_.resolution(c)};
        const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
        const VkRect2D scissor{.extent = extent};
        // The shaders of the last frame may still be reading – wait for that; old content is discarded
        imageBarrier(cmd, shadowMaps_.image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = readers,
            .srcAccess = 0,
            .dstStage = depthStages,
            .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
            .layer = (uint32_t)c,
        });
        const VkRenderingAttachmentInfo depth{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = shadowMaps_.layerView(c),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.depthStencil = {.depth = 1.0f}},
        };
        const VkRenderingInfo renderingInfo{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {0, 0}, .extent = extent},
            .layerCount = 1,
            .pDepthAttachment = &depth,
        };
        vkCmdBeginRendering(cmd, &renderingInfo);
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        SceneConstants caster = scene; // time (wind) as in the picture, only from the sun's point of view
        caster.viewProj = shadowMaps_.cascade(c);
        vkCmdPushConstants(cmd, casterLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof caster, &caster);
        // Set 0: the leaves read their leaf pattern from the leaf atlas (treeshadow.frag)
        VkDescriptorSet light = lightSlots_[frameIndex_].set;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, casterLayout_, 0, 1, &light, 0, nullptr);
        const bool studio = frame.studioBackground.has_value(); // there are no props there, trees only if asked for
        const bool trees = !studio || frame.studioTrees || !frame.studioOnly.empty();
        // On "low" the middle cascade (35-130 m) too with simple tree shapes instead of real trees with leaves – the
        // leaves are mainly geometry, on phone GPUs the largest part of this cascade
        const bool treeShapes = c == ShadowMaps::kCascades - 1 || (shadowMaps_.lowDetail() && c == 2);
        if (c == ShadowMaps::kCascades - 1) {
            if (trees && drawn(kSkipFarTrees)) trees_.recordFarShadow(cmd); // far view: trees only as simple shapes
        } else {
            // Detail level by the game camera, so the shadow matches the visible tree
            // --skip applies here too: this way the section "Schatten" shows what each object kind costs in it
            if (trees && treeShapes) {
                if (drawn(kSkipFarTrees)) trees_.recordFarShadow(cmd);
            } else if (trees && drawn(kSkipTrees)) {
                trees_.record(ctx_, cmd, frameIndex_, caster.viewProj, frame.camera.position, treeMotions_,
                              (TreePass)((int)TreePass::Shadow0 + c), TreeRenderer::kMaxDistance, frame.studioOnly);
            }
            if (!studio && drawn(kSkipProps)) {
                // Only what falls into this cascade - with depth clamp also all that lies towards the sun before it
                const Frustum casterFrustum(caster.viewProj, !ctx_.depthClampSupported());
                world_.recordProps(cmd, &casterFrustum, true);
            }
            if (drawn(kSkipFigures)) {
                if (frame.dynamicObjects) world_.recordDynamicObjects(cmd, true, frame.dynamicShadowIndices);
                if (frame.toonObjects) world_.recordToonObjects(cmd, true);
                models_.recordShadow(cmd);
            }
        }
        vkCmdEndRendering(cmd);
        imageBarrier(cmd, shadowMaps_.image(), {
            .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = depthStages,
            .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStage = readers,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
            .layer = (uint32_t)c,
        });
    }
}

// The chosen objects once more from the camera of the picture, depth only: with the pipelines of the shadow maps (set 0
// for the leaf pattern as there). Trees stand still in them (no wind) – the outline does not sway with the crown.
void Renderer::recordOutlineMask(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene) {
    const OutlineData& outline = *frame.outline;
    const auto placed = modelMotion_.place(outline.models, frame.time, &frame.camera.position);
    models_.prepareOutline(ctx_, frameIndex_, placed, outline.surfaceRanges);
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkExtent2D extent = outline_.extent();
    // The final pass of the last frame may still be reading – wait for that; old content is discarded
    imageBarrier(cmd, outline_.maskImage(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = outline_.maskView(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 1.0f}}, // 1 = nothing drawn here (outline.frag)
    };
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, casterLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    VkDescriptorSet light = lightSlots_[frameIndex_].set;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, casterLayout_, 0, 1, &light, 0, nullptr);
    // Real trees however far away (in the picture they are an image from 300 m on, the mask needs their shape)
    if (!outline.trees.empty())
        trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, frame.camera.position, treeMotions_, TreePass::Outline,
                      1.0e6f, outline.trees);
    if (frame.dynamicObjects) world_.recordDynamicRanges(cmd, outline.meshRanges);
    models_.recordOutline(cmd);
    vkCmdEndRendering(cmd);
    imageBarrier(cmd, outline_.maskImage(), {
        .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = depthStages,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
}

void Renderer::recordProbeFace(VkCommandBuffer cmd, const SceneConstants& frame, const Environment& env) {
    const int face = probe_.takeDirtyFace();
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

    // The face was readable (water of the last frames) -> drawing target; old content is discarded
    imageBarrier(cmd, probe_.cubeImage(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .layer = (uint32_t)face,
    });
    if (msaa) {
        imageBarrier(cmd, probe_.msaaColor().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
    }
    // Depth of the face: like the color from reading (water) to drawing; with MSAA additionally the multisample target
    imageBarrier(cmd, probe_.depthCubeImage(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = depthStages | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        .layer = (uint32_t)face,
    });
    if (msaa) {
        imageBarrier(cmd, probe_.msaaDepth().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = depthStages,
            .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStage = depthStages,
            .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
    }

    const VkClearValue clearColor{.color = {{env.horizonColor.x, env.horizonColor.y, env.horizonColor.z, 1.0f}}};
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = probe_.faceView(face),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = clearColor,
    };
    if (msaa) { // draw into the small multisample target, resolve into the cube face at the end
        color.imageView = probe_.msaaColor().view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = probe_.faceView(face);
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    // The depth is preserved: the water reads from it how far every pixel is from the capture point
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = probe_.depthFaceView(face),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // reversed-Z (like the main image)
    };
    if (msaa) {
        // Depth cannot be averaged. Nearest sample (reversed-Z: largest value), not the first: the color is averaged –
        // a texel partly leaves whose depth said "sky" gave pale outlines of nearby crowns in the water (water.frag
        // only takes distant probe light where the depth is far).
        // MAX is optional in Vulkan; SAMPLE_ZERO is always there
        static const VkResolveModeFlagBits probeDepthResolve = [&] {
            VkPhysicalDeviceDepthStencilResolveProperties resolve{
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES};
            VkPhysicalDeviceProperties2 props{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &resolve};
            vkGetPhysicalDeviceProperties2(ctx_.physicalDevice(), &props);
            return (resolve.supportedDepthResolveModes & VK_RESOLVE_MODE_MAX_BIT) ? VK_RESOLVE_MODE_MAX_BIT
                                                                                    : VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        }();
        depth.imageView = probe_.msaaDepth().view();
        depth.resolveMode = probeDepthResolve;
        depth.resolveImageView = probe_.depthFaceView(face);
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    const VkExtent2D extent{ReflectionProbe::kSize, ReflectionProbe::kSize};
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    // The same constants as the main image, only from the probe's point of view
    SceneConstants scene = frame;
    scene.viewProj = probe_.faceViewProj(face);
    toArray(probe_.center(), frame.cameraPosTime[3], scene.cameraPosTime);
    // -1: probe – trees and grass without wind (common.glsl windActive). The faces are only redrawn now and then; with
    // wind the mirror image would visibly jump from one pose to the next. The scene copy does not apply here.
    scene.sunDir[3] = -1.0f;
    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Without figures (they move all the time) and without water (does not reflect itself)
    sky_.record(cmd);
    // Trees only up to 200 m: beyond that lies over 80 % fog, indistinguishable in the small mirror image
    trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, probe_.center(), treeMotions_, TreePass::Probe, 200.0f);
    const Frustum probeFrustum(scene.viewProj);
    world_.recordProps(cmd, &probeFrustum); // reed and stones at the shore are reflected (without wind, like the trees)
    Camera grassCamera; // grass only close to the shore; the view direction only counts horizontally for the grass
    grassCamera.position = probe_.center();
    const Vec3 forward = probe_.faceForward(face);
    grassCamera.yaw = std::atan2(forward.x, -forward.z);
    grassCamera.pitch = 0;
    grass_.record(ctx_, cmd, frameIndex_, grassCamera, probe_.radius() + 10.0f);
    // Terrain up to 3 km: the mountains are reflected in the pond too
    const Frustum faceFrustum(scene.viewProj);
    if (groundVisible_) terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Probe, probe_.center(), &faceFrustum, 3000.0f);
    vkCmdEndRendering(cmd);

    imageBarrier(cmd, probe_.cubeImage(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .layer = (uint32_t)face,
    });    imageBarrier(cmd, probe_.depthCubeImage(), { // the resolve writes in one of these stages depending on the driver
        .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = depthStages | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        .layer = (uint32_t)face,
    });
}

void Renderer::recordMirror(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& mainScene) {
    const bool msaa = planar_.msaa();
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

    // The water of the last frame has read the image -> drawing target (old content discarded)
    imageBarrier(cmd, planar_.color().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    if (msaa) {
        imageBarrier(cmd, planar_.msaaColor().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
    }
    imageBarrier(cmd, planar_.depth().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = depthStages,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });

    const Environment& env = frame.environment;
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = planar_.color().view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {{env.horizonColor.x, env.horizonColor.y, env.horizonColor.z, 1.0f}}},
    };
    if (msaa) {
        color.imageView = planar_.msaaColor().view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = planar_.color().view();
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = planar_.depth().view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // reversed-Z
    };
    const VkExtent2D extent = planar_.extent();
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    // The same constants as the main image, from the mirrored camera; -2 turns on the clipping below the water surface
    // (mirrorclip.glsl). Fog by the distance to the mirror camera = length of the mirrored path
    const Camera camera = PlanarReflection::mirrorCamera(frame.camera, mirrorLevel_);
    SceneConstants scene = mainScene;
    scene.viewProj = camera.projection(sceneAspect()) * camera.view();
    toArray(camera.position, mainScene.cameraPosTime[3], scene.cameraPosTime);
    scene.sunDir[3] = -2.0f;
    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Like the main image, without water and particles. Figures without the own tool in front of the camera (also casts
    // no shadow: the same limit)
    sky_.record(cmd);
    trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, camera.position, treeMotions_, TreePass::Mirror);
    trees_.recordFar(cmd);
    const Frustum mirrorFrustum(scene.viewProj);
    world_.recordProps(cmd, &mirrorFrustum);
    if (frame.dynamicObjects) world_.recordDynamicObjects(cmd, false, frame.dynamicShadowIndices);
    models_.record(cmd, modelLayout_, false); // all within reach (the view frustum of the mirror camera is a different one)
    grass_.record(ctx_, cmd, frameIndex_, camera, PlanarReflection::kGrassDistance);
    const Frustum frustum(scene.viewProj);
    if (groundVisible_)
        terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Mirror, camera.position, &frustum,
                        camera.zFar);
    models_.recordBlended(cmd, modelLayout_, camera, false);
    vkCmdEndRendering(cmd);

    imageBarrier(cmd, planar_.color().image(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    });
}
