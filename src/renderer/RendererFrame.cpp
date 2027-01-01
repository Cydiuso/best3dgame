#include "renderer/Renderer.h"

#include <algorithm>

#include "renderer/Frustum.h"
#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Recording of a frame: passes of the scene, scene copy between them, then post-processing and HUD

using namespace renderer_detail;

void Renderer::beginPass(VkCommandBuffer cmd, const Environment& env, bool first, bool reflections, bool studio) {
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    // After the first of two passes everything the second keeps using must be preserved
    const bool keep = first && reflections;
    const VkAttachmentLoadOp load = first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;

    // With MSAA: draw into the multisample target and resolve (average) at the end – into the HDR image, or after the
    // first of two passes into the scene copy (the second then gets the HDR image)
    const float clearAlpha = studio ? 0.0f : 1.0f;
    const VkClearValue clearColor{.color = {{env.horizonColor.x, env.horizonColor.y, env.horizonColor.z, clearAlpha}}};
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = hdr_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = load,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = clearColor,
    };
    if (msaa) {
        color.imageView = msaaColor_.view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = keep ? sceneCopy_.color().view() : hdr_.view();
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    } else if (keep) {
        // Without MSAA: the first of two passes draws directly into the scene copy (no copy afterwards)
        color.imageView = sceneCopy_.color().view();
    } else if (!first) {
        // ... and the second into the HDR image; its first draw transfers the color of the copy into every pixel
        color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = depth_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = load,
        .storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // reversed-Z: 0 = infinitely far
    };
    if (msaa && keep) {
        // Depth cannot be averaged meaningfully: the first sample is enough (supported by every GPU)
        depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        depth.resolveImageView = sceneCopy_.depth().view();
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    } else if (!msaa && keep) {
        depth.imageView = sceneCopy_.depth().view();
    } else if (!msaa && !first) {
        // The depth of the copy is at the same time the depth buffer of the second pass: read-only (water, clouds and
        // particles write no depth), the shaders read it meanwhile
        depth.imageView = sceneCopy_.depth().view();
        depth.imageLayout = SceneCopy::kDepthLayout;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    }
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = sceneExtent_},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
}

void Renderer::prepareSceneCopy(VkCommandBuffer cmd) {
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    // Resolves write in one of these stages depending on the driver
    const VkPipelineStageFlags2 resolveStages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | depthStages;
    const VkAccessFlags2 resolveWrites =
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    if (samples_ != VK_SAMPLE_COUNT_1_BIT) {
        // The resolve at the end of the first pass has already written the copy
        imageBarrier(cmd, sceneCopy_.color().image(), {
            .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = resolveStages,
            .srcAccess = resolveWrites,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        });
        imageBarrier(cmd, sceneCopy_.depth().image(), {
            .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .to = SceneCopy::kDepthLayout,
            .srcStage = resolveStages,
            .srcAccess = resolveWrites,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | depthStages, // (MotionVectors also tests against it)
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
        // The second pass loads MSAA color and depth again
        imageBarrier(cmd, msaaColor_.image(), {
            .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
        imageBarrier(cmd, depth_.image(), {
            .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = depthStages,
            .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStage = depthStages,
            .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
        return;
    }

    // Without MSAA the first pass drew directly into the copy: only make it readable. The depth stays the depth buffer
    // of the second pass (read-only) – hence also the stages of the depth test
    imageBarrier(cmd, sceneCopy_.color().image(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    });
    imageBarrier(cmd, sceneCopy_.depth().image(), {
        .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .to = SceneCopy::kDepthLayout,
        .srcStage = depthStages,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | depthStages,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
}

void Renderer::recordCommands(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame) {
    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VK_CHECK(vkBeginCommandBuffer(cmd, &beginInfo));
    if (sceneReady_) terrain_.recordUpdates(ctx_.device(), cmd); // rows of the terrain the editor has changed (before anything reads them)
    hud_.uploadFont(ctx_, cmd, frameIndex_); // only what was newly rasterized (rare)
    hud_.recordImageRows(ctx_, cmd, frameIndex_); // thumbnails of the editor that have been made
    hud_.recordFilm(ctx_, cmd, frameIndex_); // the next picture of a film
    gpuMarkCount_[frameIndex_] = 0;
    if (timestamps_) vkCmdResetQueryPool(cmd, timestamps_, (uint32_t)frameIndex_ * kMaxGpuMarks, kMaxGpuMarks);
    gpuMark(cmd, "start");
    if (frame.screenOnly) { // a game in 2D: only the HUD on a cleared image
        recordScreenOnly(cmd, imageIndex, frame);
        gpuMark(cmd, "HUD");
        finishCommands(cmd, imageIndex);
        return;
    }

    const VkExtent2D extent = sceneExtent_; // targets of the scene (setSceneRect)
    // Studio: no clouds (also no cloud shadow on the figure), clearing with the background color
    const bool studio = frame.studioBackground.has_value();
    Environment studioEnv = frame.environment;
    // A camera-relative backdrop supplies its own clouds and sun.
    const bool customSky = std::ranges::any_of(frame.models, [](const ModelInstance& m) { return m.sky; });
    if (studio || customSky) {
        studioEnv.cloudCover = 0;
        studioEnv.cirrus = 0;
        if (studio) studioEnv.horizonColor = *frame.studioBackground;
    }
    const Environment& env = studioEnv;

    // Shared constants for sky and world (same layout -> set once)
    SceneConstants scene{
        .viewProj = frame.camera.projection(sceneAspect()) * frame.camera.view(),
    };
    if (motionOn_) scene.viewProj = shiftedClip(scene.viewProj, 2 * jitter_.x / (float)extent.width, 2 * jitter_.y / (float)extent.height);
    toArray(frame.camera.position, frame.time, scene.cameraPosTime);
    toArray(env.horizonColor, frame.camera.zNear, scene.fogColor);
    toArray(normalize(env.sunDirection), 0.0f, scene.sunDir); // w: see below (scene copy valid)
    toArray(env.zenithColor, frame.camera.zFar, scene.zenithColor);

    // Reflections cost a copy of the image; only do it if the pond lies in the view frustum. Without MSAA it is copied
    // from the HDR image.
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    // With "simple" and "off" one pass is enough (the water shader then does not read the copy).
    // Fog banks fade out where they touch ground, trees or water ("soft particles"): for that they need the depth of
    // the image, so the same copy as the reflection – only if there is fog (mornings, nights)
    // Boxes of mist of the map likewise (their ray ends at the scene), only if one lies in the picture
    const Frustum view(scene.viewProj);
    const bool fogBoxes = !studio && std::ranges::any_of(frame.fogVolumes, [&](const FogVolumeInstance& f) {
        return view.sphereVisible(f.center, length(f.half));
    });
    // Surface marks sample opaque depth too, so the quad ends at the edge of its receiver.
    const bool decals = !studio && drawn(kSkipParticles) && std::ranges::any_of(frame.decals, [&](const ParticleInstance& p) {
        return view.sphereVisible(p.position, p.size * 2.0f);
    });
    const bool fog = fogBoxes || std::ranges::any_of(frame.particles, [](const ParticleInstance& p) {
                         return p.kind == (float)ParticleKind::Fog;
                     });
    // Clouds need the depth as well (the ray ends at the terrain)
    const bool clouds = !studio && (env.cloudCover > 0.01f || env.cirrus > 0.01f);
    // Light shafts read the depth (and the cloud image); only with a visible sun
    const bool shafts = !studio && !customSky && shafts_ != LightShafts::Off && env.sunVisible > 0.01f;
    // Ambient occlusion reads the depth of the opaque things
    const bool occlusion = !studio && ambientOcclusion_;
    const bool reflections = !studio && ((reflections_ == Reflections::High && world_.waterVisible(Frustum(scene.viewProj))) ||
                                         decals || fog || clouds || shafts || occlusion || motionOn_);
    scene.sunDir[3] = reflections ? 1.0f : 0.0f; // copy valid in this frame (particle.frag)
    upscaler_ = {};                              // (recordSceneMotion)
    if (!reflections) startMotion(MotionOf::Nothing);

    // Shadow scene of this frame (figures move) – before rendering
    treeMotions_.set(trees_.treeCount(), frame.treeMotions);
    trees_.prepareFar(ctx_, frameIndex_, treeMotions_);
    // Planar reflection: level "high", only if the water is in the picture (otherwise it costs nothing)
    // – onto the flat body of water that is largest in the picture (rivers fall off: SSR and probe there)
    const WaterSurface* mirror = studio || reflections_ != Reflections::High
                                     ? nullptr
                                     : world_.mirrorSurface(Frustum(scene.viewProj), frame.camera.position);
    mirrorThisFrame_ = mirror != nullptr;
    if (mirror) mirrorLevel_ = mirror->level;
    // Terrain shadow map: recompute one strip if needed (before writeLight: that enters the finished map)
    // Without shadows (mode "off") it is not needed
    if (!studio && shadowMode_ != ShadowMode::Off)
        terrainShadow_.update(cmd, terrain_.descriptorSet(), frame.camera.position, normalize(env.sunDirection));
    // Contact shadows of the grass: redraw when the camera has moved a bit (before writeLight: that enters the
    // position)
    if (!studio) grassContact_.update(ctx_, cmd, frameIndex_, grass_, frame.camera.position);
    gpuMark(cmd, "prework"); // terrain shadow, grass patches
    writeLight(frame, env, scene.viewProj, clouds, shafts);
    // Assign the point lights to the clusters of the camera (CPU, directly into the buffer of this frame)
    clusters_->build(frame.camera, sceneAspect(), frame.studioBackground ? std::span<const PointLight>{}
                                                                                    : frame.lights,
                     lightSlots_[frameIndex_].pointsMapped);
    if (frame.dynamicObjects) world_.uploadDynamicObjects(ctx_, frameIndex_, *frame.dynamicObjects);
    if (frame.toonObjects) world_.uploadToonObjects(ctx_, frameIndex_, *frame.toonObjects);
    const auto placed = modelMotion_.place(frame.models, frame.time, customSky ? &frame.camera.position : nullptr);
    models_.prepare(ctx_, frameIndex_, placed, Frustum(scene.viewProj), frame.camera.position, frame.surfaces);
    if (shadowMode_ == ShadowMode::Ray)
        shadow_.build(ctx_, cmd, frameIndex_, frame.dynamicObjects, frame.dynamicShadowIndices, treeMotions_,
                      placed, frame.camera.position, frame.surfaces, frame.studioOnly);
    if (shadowMode_ == ShadowMode::Map) recordShadowMaps(cmd, frame, scene);
    gpuMark(cmd, "shadows");
    outlineThisFrame_ = frame.outline && !frame.outline->empty() && !studio;
    if (outlineThisFrame_) recordOutlineMask(cmd, frame, scene);

    // Reflection probe: redraw at most one outdated face per frame
    // Filling after loading in every frame; while a tree at the pond moves only every third (saves two thirds of the
    // cost, the reflection lags at most ~0.15 s behind)
    const bool moving = checkProbeMotions(frame.treeMotions);
    ++probeFrame_;
    // Only for the level "simple": on "high" the pond reflects planarly (the probe would only be needed for further
    // bodies of water)
    if (!studio && reflections_ == Reflections::Simple && probe_.hasDirtyFace() && (!moving || probeFrame_ % 3 == 0))
        recordProbeFace(cmd, scene, env);
    if (mirrorThisFrame_) recordMirror(cmd, frame, scene);
    gpuMark(cmd, "mirror");

    // HDR image: the post-processing of the last frame has read it (content is discarded)
    imageBarrier(cmd, hdr_.image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    // Depth buffer and MSAA color target are used by both frames in flight: wait for the write accesses of the
    // predecessor (content is discarded, hence UNDEFINED)
    if (msaa) {
        imageBarrier(cmd, msaaColor_.image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
    }
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    imageBarrier(cmd, depth_.image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = depthStages | VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    if (reflections) {
        // Targets of the resolve (MSAA) or of the first pass itself; the shaders of the last frame must have finished
        // reading them (the depth was also the depth buffer of the second pass there)
        imageBarrier(cmd, sceneCopy_.color().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .srcAccess = 0,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
        imageBarrier(cmd, sceneCopy_.depth().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | depthStages,
            .srcAccess = 0,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | depthStages,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
    }

    beginPass(cmd, env, true, reflections, studio);

    const VkViewport viewport{
        .x = 0,
        .y = 0,
        .width = (float)extent.width,
        .height = (float)extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor{.offset = {0, 0}, .extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Order: what hides a lot first (trees, grass) – then hidden pixels of terrain and bark drop out before the
    // fragment shader; this mainly saves the shadow rays there. The sky last (see below)
    if (!studio || frame.studioTrees || !frame.studioOnly.empty()) {
        if (drawn(kSkipTrees))
            trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, frame.camera.position, treeMotions_, TreePass::Main,
                          TreeRenderer::kMaxDistance, frame.studioOnly);
        if (drawn(kSkipFarTrees) && frame.studioOnly.empty()) trees_.recordFar(cmd);
    }
    if (!studio && drawn(kSkipProps)) {
        const Frustum propFrustum(scene.viewProj);
        world_.recordProps(cmd, &propFrustum);
    }
    if (drawn(kSkipFigures)) {
        if (frame.dynamicObjects) world_.recordDynamicObjects(cmd);
        if (frame.toonObjects) world_.recordToonObjects(cmd);
        models_.record(cmd, modelLayout_, true); // binds set 2 (texture); terrain and water bind their own
    }
    if (!studio) {
        if (drawn(kSkipGrass)) grass_.record(ctx_, cmd, frameIndex_, frame.camera);
        const Frustum frustum(scene.viewProj);
        if (drawn(kSkipTerrain) && groundVisible_)
            terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Main, frame.camera.position, &frustum,
                            frame.camera.zFar);
        // Sky only into the pixels still free (depth test on the far plane, SkyRenderer). Terrain and water bind their
        // own set 2 – the sky only needs set 0/1 and the constants of the scene, which still apply
        if (drawn(kSkipSky)) sky_.record(cmd);
    }

    // Water is transparent and reflects what has been drawn so far: hence after everything opaque, with reflections in
    // a second pass (viewport, push constants and sets stay valid across it)
    if (reflections) {
        vkCmdEndRendering(cmd);
        gpuMark(cmd, "scene");
        prepareSceneCopy(cmd);
        gpuMark(cmd, "copy"); // only layout transitions left (without MSAA) or nothing
        if (motionOn_) { // (own layout: the sets and constants of the scene are bound again)
            recordSceneMotion(cmd, frame, placed);
            vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene, &scene);
            bindFrameSets(cmd);
            gpuMark(cmd, "motion");
        }
        // Compute occlusion and clouds between the passes into their small images (they read the depth of the copy)
        if (occlusion) {
            ao_.record(cmd, frame.camera, sceneAspect());
            // Own layout (set 0 + PostConstants): rebind the sets and constants of the scene afterwards
            vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof scene, &scene);
            bindFrameSets(cmd);
            gpuMark(cmd, "occlusion");
        }
        if (clouds) {
            clouds_.recordMarch(cmd, cloudLayout_);
            gpuMark(cmd, "clouds");
        }
        if (shafts) {
            lightShafts_.recordMarch(cmd, shaftLayout_, clouds_.current()); // reads the cloud image
            gpuMark(cmd, "shafts");
        }
        beginPass(cmd, env, false, true, studio);
        vkCmdSetViewport(cmd, 0, 1, &viewport); // the small images had their own
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        // First the opaque things including occlusion (not on water, clouds and particles): without MSAA transfer from
        // the scene copy into the HDR image (also without occlusion), with MSAA blend the occlusion onto the image
        if (!msaa) ao_.recordApply(cmd, aoLayout_, true);
        else if (occlusion) ao_.recordApply(cmd, aoLayout_, false);
    }
    VkDescriptorSet copySet = sceneCopy_.descriptorSet();
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    if (decals) particles_.record(ctx_, cmd, frameIndex_, frame.decals, true);
    if (!studio && drawn(kSkipWater)) world_.recordWater(cmd);
    // Lay the clouds over the scene (before the particles: birds and fog lie in front), then the copy back into set 2
    if (clouds) {
        clouds_.recordComposite(cmd, cloudLayout_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    }
    // Light shafts over scene and clouds (before the particles), then the copy back into set 2
    if (shafts) {
        lightShafts_.recordComposite(cmd, shaftLayout_);
    }
    if (drawn(kSkipFigures)) models_.recordBlended(cmd, modelLayout_, frame.camera, true);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    // Boxes of mist of the map (over water, clouds and shafts: a pit lies in front of them), then the ambience:
    // translucent over everything, also over the water (fog on the pond)
    if (fogBoxes && drawn(kSkipParticles)) particles_.recordFog(ctx_, cmd, frameIndex_, frame.fogVolumes);
    if (!studio && drawn(kSkipParticles)) particles_.record(ctx_, cmd, frameIndex_, frame.particles);
    vkCmdEndRendering(cmd);
    gpuMark(cmd, reflections ? "water+compose" : "scene"); // second pass or the only one

    recordPostAndHud(cmd, imageIndex, frame);
    gpuMark(cmd, "post+HUD");
    finishCommands(cmd, imageIndex);
}

// Motion vectors of the scene in 3D, between its two passes: they need the finished depth of what is opaque
void Renderer::recordSceneMotion(VkCommandBuffer cmd, const FrameData& frame, std::span<const ModelInstance> placed) {
    startMotion(MotionOf::Scene);
    constexpr float kLeap = 10.0f; // m in one picture: nobody flies that fast
    if (length(frame.camera.position - motionEye_) > kLeap) motion_.cut();
    motionEye_ = frame.camera.position;
    MotionPicture picture{.depth = sceneCopy_.depth().view(), .extent = sceneExtent_,
                          .viewProj = frame.camera.projection(sceneAspect()) * frame.camera.view()};
    for (const ModelInstance& one : placed) {
        const ModelRenderer::Geometry mesh = models_.geometry(one.model);
        if (!mesh.indexCount || one.sky || !drawn(kSkipFigures)) continue;
        MotionObject moved{.kind = (uint64_t)one.model, .vertices = mesh.vertices, .indices = mesh.indices, .stride = mesh.stride, .count = mesh.indexCount};
        const Quat turn = modelRotation(one);
        const Vec3 axes[4] = {rotate(turn, {one.scale, 0, 0}), rotate(turn, {0, one.scale, 0}), rotate(turn, {0, 0, one.scale}), one.position};
        for (int c = 0; c < 4; ++c) moved.place.m[c * 4] = axes[c].x, moved.place.m[c * 4 + 1] = axes[c].y, moved.place.m[c * 4 + 2] = axes[c].z;
        moved.place.m[15] = 1;
        picture.objects.push_back(moved);
    }
    motion_.record(ctx_, cmd, frameIndex_, depthFormat_, picture, jitter_);
    upscaler_ = {.color = hdr_.view(), .depth = picture.depth, .motion = motion_.view(), .size = sceneExtent_, .output = sceneArea().extent,
                 .offset = jitter_, .zNear = frame.camera.zNear, .zFar = frame.camera.zFar, .fovY = radians(frame.camera.fovYDegrees),
                 .reset = motion_.reset()};
}

// ... and of the ground in depth of a game in 2D, after prepareOverlay
void Renderer::recordFlatMotion(VkCommandBuffer cmd) {
    upscaler_ = {};
    const MotionPicture* picture = flat_.groundInDepth().motionPicture();
    startMotion(picture ? MotionOf::Flat : MotionOf::Nothing);
    if (!picture) return;
    motion_.record(ctx_, cmd, frameIndex_, flat_.groundInDepth().depthFormat(), *picture, jitter_);
    upscaler_ = {.color = flat_.groundInDepth().pictureView(0), .depth = picture->depth, .motion = motion_.view(), .size = picture->extent,
                 .output = swapchain_.extent(), .offset = jitter_, .reset = motion_.reset()};
    gpuMark(cmd, "motion");
}

void Renderer::finishCommands(VkCommandBuffer cmd, uint32_t imageIndex) {
    VkImage image = swapchain_.image(imageIndex);
    const bool wanted = (!screenshotPath_.empty() && screenshotWindow_ < 0) || (captureRequested_ && captureUi_);
    if (wanted && !screenshotBuffer_.buffer) {
        screenshotExtent_ = swapchain_.extent();
        recordScreenshotCopy(cmd, image); // likewise ends in PRESENT_SRC
    } else {
        imageBarrier(cmd, image, {
            .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_NONE,
            .dstAccess = 0,
        });
    }
    recordOverlayWindows(cmd); // the interface of further windows (their own images)
    VK_CHECK(vkEndCommandBuffer(cmd));
}

void Renderer::recordScreenOnly(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame) {
    const VkExtent2D extent = swapchain_.extent();
    imageBarrier(cmd, swapchain_.image(imageIndex), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = swapchain_.view(imageIndex),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {{0.0035f, 0.0028f, 0.0021f, 1.0f}}}, // 0x0B0907 in sRGB, like the panels
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    if (frame.overlay) prepareOverlay(cmd, extent, *frame.overlay, 0);
    if (motionOn_) recordFlatMotion(cmd);
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (frame.overlay)
        recordOverlay(cmd, extent, *frame.overlay, 0, captureRequested_ && !captureUi_ && captureSlot_ < 0 ? &info : nullptr, swapchain_.image(imageIndex));
    if (motionShown_ && upscaler_.motion) motion_.show(ctx_, cmd, frameIndex_, swapchain_.format(), extent);
    vkCmdEndRendering(cmd);
}

void Renderer::recordPostAndHud(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame) {
    const VkExtent2D extent = swapchain_.extent();
    const bool studio = frame.studioBackground.has_value();
    // Scene finished (with MSAA the resolve into the HDR image happened at the end of the pass) -> readable
    const VkPipelineStageFlags2 resolveStages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
                                                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                                VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    imageBarrier(cmd, hdr_.image(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = resolveStages,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    });
    const bool bloom = bloom_ && !studio;
    if (bloom) post_.recordBloom(cmd);

    // Swapchain image: completely overwritten (old content discarded)
    VkImage image = swapchain_.image(imageIndex);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    // The scene lies in the rectangle sceneArea (editor: between the panels); if it does not fill the whole window, the
    // rest is cleared dark (the UI lies on top), otherwise the final pass writes every pixel
    const VkRect2D area = sceneArea();
    const bool fullWindow = area.extent.width == extent.width && area.extent.height == extent.height;
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = swapchain_.view(imageIndex),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = fullWindow ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {{0.0035f, 0.0028f, 0.0021f, 1.0f}}}, // 0x0B0907 in sRGB, like the panels
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    if (frame.overlay && drawn(kSkipHud)) prepareOverlay(cmd, extent, *frame.overlay, 0);
    vkCmdBeginRendering(cmd, &info);
    const VkViewport sceneViewport{.x = (float)area.offset.x, .y = (float)area.offset.y,
                                   .width = (float)area.extent.width, .height = (float)area.extent.height,
                                   .maxDepth = 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &sceneViewport);
    vkCmdSetScissor(cmd, 0, 1, &area);
    // UI: whole window
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    // Mood of the color grading by the position of the sun: night like the stars (Environment::night), golden hour
    // while the sun is low (up to ~20° above the horizon), day the rest
    const Environment& env = frame.environment;
    const float night = std::clamp(env.night, 0.0f, 1.0f);
    const float golden = (1.0f - night) * (1.0f - smoothstep(0.06f, 0.35f, env.sunDisc.y));
    post_.recordComposite(cmd, {
        .bloom = bloom,
        .grading = colorGrading_,
        .golden = golden,
        .night = night,
        .view = postView_,
        .studio = studio,
        .background = studio ? *frame.studioBackground : Vec3{},
        .aspect = sceneAspect(),
        // the smaller computed, the more sharpening: 0.25 at 75 %, 0.4 at 50 % (by the created targets); never at 100 %
        // – there stretching is only the short transition while dragging an editor panel
        .sharpen = sceneExtent_.width < area.extent.width && renderScale_ != 100 && pixelSize_ == 1
                       ? 0.1f + 0.6f * (1.0f - (float)sceneExtent_.width / (float)area.extent.width)
                       : 0.0f,
    });
    // Outline of chosen objects over the finished image (still in the rectangle of the scene)
    if (outlineThisFrame_) outline_.record(cmd, area.extent, frame.outline->color, frame.outline->width);
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    // (a picture without the UI - editor: thumbnails - is grabbed where the interface begins, also without one)
    const bool capture = captureRequested_ && !captureUi_ && captureSlot_ < 0;
    if (frame.overlay && drawn(kSkipHud)) recordOverlay(cmd, extent, *frame.overlay, 0, capture ? &info : nullptr, image);
    else if (capture) recordOverlay(cmd, extent, Overlay{}, 0, &info, image);
    if (motionShown_ && upscaler_.motion) motion_.show(ctx_, cmd, frameIndex_, swapchain_.format(), extent);
    vkCmdEndRendering(cmd);
}
