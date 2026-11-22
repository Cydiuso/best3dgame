#include "renderer/Renderer.h"

#include <algorithm>

#include "renderer/Frustum.h"
#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Aufzeichnung eines Frames: Durchgänge der Szene, Szenenkopie zwischen ihnen, danach Nachbearbeitung und HUD

using namespace renderer_detail;

void Renderer::beginPass(VkCommandBuffer cmd, const Environment& env, bool first, bool reflections, bool studio) {
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    // Nach dem ersten von zwei Durchgängen muss alles erhalten bleiben, was der zweite weiterbenutzt
    const bool keep = first && reflections;
    const VkAttachmentLoadOp load = first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;

    // Mit MSAA: in das Multisample-Ziel zeichnen und am Ende auflösen (mitteln) – ins HDR-Bild, oder nach dem
    // ersten von zwei Durchgängen in die Szenenkopie (das HDR-Bild bekommt dann der zweite)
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
    }
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = depth_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = load,
        .storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // Reversed-Z: 0 = unendlich fern
    };
    if (msaa && keep) {
        // Tiefe lässt sich nicht sinnvoll mitteln: der erste Abtastpunkt genügt (von jeder GPU unterstützt)
        depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        depth.resolveImageView = sceneCopy_.depth().view();
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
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
    // Auflösungen schreiben je nach Treiber in einer dieser Stufen
    const VkPipelineStageFlags2 resolveStages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | depthStages;
    const VkAccessFlags2 resolveWrites =
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    if (samples_ != VK_SAMPLE_COUNT_1_BIT) {
        // Die Auflösung am Ende des ersten Durchgangs hat die Kopie schon geschrieben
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
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = resolveStages,
            .srcAccess = resolveWrites,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
        // Der zweite Durchgang lädt MSAA-Farbe und Tiefe wieder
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

    // Ohne MSAA: HDR-Bild und Tiefenpuffer in die Kopie übertragen und danach weiter als Ziel benutzen
    VkImage image = hdr_.image();
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
    });
    imageBarrier(cmd, depth_.image(), {
        .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcStage = depthStages,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    // Die Kopie liegt seit dem letzten Frame lesbar da; dessen Wasser-Shader muss fertig sein (Inhalt verworfen)
    imageBarrier(cmd, sceneCopy_.color().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    });
    imageBarrier(cmd, sceneCopy_.depth().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });

    const VkExtent2D extent = sceneExtent_;
    const VkImageCopy colorRegion{
        .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .extent = {extent.width, extent.height, 1},
    };
    VkImageCopy depthRegion = colorRegion;
    depthRegion.srcSubresource.aspectMask = depthRegion.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vkCmdCopyImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sceneCopy_.color().image(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &colorRegion);
    vkCmdCopyImage(cmd, depth_.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sceneCopy_.depth().image(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &depthRegion);

    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    imageBarrier(cmd, depth_.image(), {
        .from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    for (VkImage copy : {sceneCopy_.color().image(), sceneCopy_.depth().image()}) {
        imageBarrier(cmd, copy, {
            .from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
            .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            // Der Ternär-Ausdruck hat den Enum-Typ (int unter MSVC) – ausdrücklich in den Flag-Typ wandeln,
            // sonst meldet MSVC eine einschränkende Konvertierung in der Klammer-Initialisierung
            .aspect = VkImageAspectFlags(copy == sceneCopy_.depth().image() ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                                              : VK_IMAGE_ASPECT_COLOR_BIT),
        });
    }
}

void Renderer::recordCommands(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame) {
    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VK_CHECK(vkBeginCommandBuffer(cmd, &beginInfo));
    gpuMarkCount_[frameIndex_] = 0;
    if (timestamps_) vkCmdResetQueryPool(cmd, timestamps_, (uint32_t)frameIndex_ * kMaxGpuMarks, kMaxGpuMarks);
    gpuMark(cmd, "Anfang");

    VkImage image = swapchain_.image(imageIndex);
    const VkExtent2D extent = sceneExtent_; // Ziele der Szene (setSceneRect)
    // Studio: keine Wolken (auch kein Wolkenschatten auf der Figur), gelöscht wird mit der Hintergrundfarbe
    const bool studio = frame.studioBackground.has_value();
    Environment studioEnv = frame.environment;
    if (studio) {
        studioEnv.cloudCover = 0;
        studioEnv.cirrus = 0;
        studioEnv.horizonColor = *frame.studioBackground;
    }
    const Environment& env = studioEnv;

    // Gemeinsame Konstanten für Himmel und Welt (gleiches Layout -> einmal setzen)
    SceneConstants scene{
        .viewProj = frame.camera.projection(sceneAspect()) * frame.camera.view(),
    };
    toArray(frame.camera.position, frame.time, scene.cameraPosTime);
    toArray(env.horizonColor, frame.camera.zNear, scene.fogColor);
    toArray(normalize(env.sunDirection), 0.0f, scene.sunDir); // w: siehe unten (Szenenkopie gültig)
    toArray(env.zenithColor, frame.camera.zFar, scene.zenithColor);

    // Spiegelungen kosten eine Kopie des Bildes; nur machen, wenn der Teich im Sichtkegel liegt. Ohne MSAA wird
    // aus dem HDR-Bild kopiert.
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    // Bei "einfach" und "aus" reicht ein Durchgang (der Wasser-Shader liest die Kopie dann nicht).
    // Nebelschwaden blenden dort aus, wo sie Boden, Bäume oder Wasser berühren ("Soft Particles"): dafür brauchen sie
    // die Tiefe des Bildes, also dieselbe Kopie wie die Spiegelung – nur wenn Nebel da ist (morgens, nachts)
    const bool fog = std::ranges::any_of(frame.particles,
                                         [](const ParticleInstance& p) { return p.kind == (float)ParticleKind::Fog; });
    // Wolken brauchen die Tiefe ebenfalls (der Strahl endet am Gelände)
    const bool clouds = !studio && (env.cloudCover > 0.01f || env.cirrus > 0.01f);
    // Lichtstrahlen lesen die Tiefe (und das Wolkenbild); nur bei sichtbarer Sonne
    const bool shafts = !studio && shafts_ != LightShafts::Off && env.sunVisible > 0.01f;
    // Umgebungsverdeckung liest die Tiefe des Undurchsichtigen
    const bool occlusion = !studio && ambientOcclusion_;
    const bool reflections = !studio && ((reflections_ == Reflections::High && world_.waterVisible(Frustum(scene.viewProj))) ||
                                         fog || clouds || shafts || occlusion);
    scene.sunDir[3] = reflections ? 1.0f : 0.0f; // Kopie in diesem Frame gültig (particle.frag)

    // Schattenszene dieses Frames (Figuren bewegen sich) – vor dem Rendern
    treeMotions_.set(trees_.treeCount(), frame.treeMotions);
    trees_.prepareFar(ctx_, frameIndex_, treeMotions_);
    // Planare Spiegelung: Stufe "hoch", nur wenn das Wasser im Bild ist (sonst kostet sie nichts)
    // – auf das ebene Gewässer, das im Bild am größten ist (Flüsse fallen ab: dort SSR und Probe)
    const WaterSurface* mirror = studio || reflections_ != Reflections::High
                                     ? nullptr
                                     : world_.mirrorSurface(Frustum(scene.viewProj), frame.camera.position);
    mirrorThisFrame_ = mirror != nullptr;
    if (mirror) mirrorLevel_ = mirror->level;
    // Gelände-Schattenkarte: bei Bedarf einen Streifen neu rechnen (vor writeLight: das trägt die fertige Karte ein)
    // Ohne Schatten (Modus "aus") wird sie nicht gebraucht
    if (!studio && shadowMode_ != ShadowMode::Off)
        terrainShadow_.update(cmd, terrain_.descriptorSet(), frame.camera.position, normalize(env.sunDirection));
    // Kontaktschatten des Grases: neu zeichnen, wenn die Kamera ein Stück gelaufen ist (vor writeLight: das trägt die Lage ein)
    if (!studio) grassContact_.update(ctx_, cmd, frameIndex_, grass_, frame.camera.position);
    gpuMark(cmd, "Vorarbeit"); // Geländeschatten, Grasflecken
    writeLight(frame, env, scene.viewProj, clouds, shafts);
    // Punktlichter den Clustern der Kamera zuordnen (CPU, direkt in den Puffer dieses Frames)
    clusters_->build(frame.camera, sceneAspect(), frame.studioBackground ? std::span<const PointLight>{}
                                                                                    : frame.lights,
                     lightSlots_[frameIndex_].pointsMapped);
    if (frame.dynamicObjects) world_.uploadDynamicObjects(ctx_, frameIndex_, *frame.dynamicObjects);
    if (frame.toonObjects) world_.uploadToonObjects(ctx_, frameIndex_, *frame.toonObjects);
    models_.prepare(ctx_, frameIndex_, frame.models, Frustum(scene.viewProj), frame.camera.position);
    if (shadowMode_ == ShadowMode::Ray)
        shadow_.build(ctx_, cmd, frameIndex_, frame.dynamicObjects, frame.dynamicShadowIndices, treeMotions_,
                      frame.models, frame.camera.position);
    if (shadowMode_ == ShadowMode::Map) recordShadowMaps(cmd, frame, scene);
    gpuMark(cmd, "Schatten");

    // Reflection Probe: höchstens eine veraltete Seite pro Frame nachzeichnen
    // Füllen nach dem Laden in jedem Frame; während sich ein Baum am Teich bewegt nur jedes dritte (spart
    // zwei Drittel der Kosten, die Spiegelung hinkt höchstens ~0,15 s hinterher)
    const bool moving = checkProbeMotions(frame.treeMotions);
    ++probeFrame_;
    // Nur für die Stufe "einfach": auf "hoch" spiegelt der Teich planar (die Probe wäre erst für weitere Gewässer nötig)
    if (!studio && reflections_ == Reflections::Simple && probe_.hasDirtyFace() && (!moving || probeFrame_ % 3 == 0))
        recordProbeFace(cmd, scene, env);
    if (mirrorThisFrame_) recordMirror(cmd, frame, scene);
    gpuMark(cmd, "Spiegel");

    // HDR-Bild: die Nachbearbeitung des letzten Frames hat es gelesen (Inhalt wird verworfen)
    imageBarrier(cmd, hdr_.image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    // Tiefenpuffer und MSAA-Farbziel werden von beiden Frames in Flight benutzt: auf die Schreibzugriffe des
    // Vorgängers warten (Inhalt wird verworfen, daher UNDEFINED)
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
    if (reflections && msaa) {
        // Ziele der Auflösung; der Wasser-Shader des letzten Frames muss sie fertig gelesen haben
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
            .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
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

    // Reihenfolge: was viel verdeckt, zuerst (Bäume, Gras) – dann fallen verdeckte Pixel von Gelände und Rinde
    // schon vor dem Fragment-Shader weg; das spart dort vor allem die Schattenstrahlen. Der Himmel zuletzt (s. u.)
    if (!studio) {
        if (drawn(kSkipTrees)) trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, frame.camera.position, treeMotions_);
        if (drawn(kSkipFarTrees)) trees_.recordFar(cmd);
    }
    if (!studio && drawn(kSkipProps)) world_.recordProps(cmd);
    if (drawn(kSkipFigures)) {
        if (frame.dynamicObjects) world_.recordDynamicObjects(cmd);
        if (frame.toonObjects) world_.recordToonObjects(cmd);
        models_.record(cmd, modelLayout_, true); // bindet Set 2 (Textur); Gelände und Wasser binden ihr eigenes
    }
    if (!studio) {
        if (drawn(kSkipGrass)) grass_.record(ctx_, cmd, frameIndex_, frame.camera);
        const Frustum frustum(scene.viewProj);
        if (drawn(kSkipTerrain))
            terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Main, frame.camera.position, &frustum,
                            frame.camera.zFar);
        // Himmel nur in die Pixel, die noch frei sind (Tiefentest auf der Fernebene, SkyRenderer). Gelände und Wasser
        // binden ein eigenes Set 2 – der Himmel braucht nur Set 0/1 und die Konstanten der Szene, die noch gelten
        if (drawn(kSkipSky)) sky_.record(cmd);
    }

    // Wasser ist durchsichtig und spiegelt das bisher Gezeichnete: daher nach allem Undurchsichtigen, bei
    // Spiegelungen in einem zweiten Durchgang (Viewport, Push-Constants und Sets bleiben über ihn hinweg gültig)
    if (reflections) {
        vkCmdEndRendering(cmd);
        gpuMark(cmd, "Szene");
        prepareSceneCopy(cmd);
        gpuMark(cmd, "Kopie");
        // Verdeckung und Wolken zwischen den Durchgängen in ihre kleinen Bilder rechnen (lesen die Tiefe der Kopie)
        if (occlusion) {
            ao_.record(cmd, frame.camera, sceneAspect());
            // Eigenes Layout (Set 0 + PostConstants): danach Sets und Konstanten der Szene neu binden
            vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof scene, &scene);
            bindFrameSets(cmd);
            gpuMark(cmd, "Verdeckung");
        }
        if (clouds) {
            clouds_.recordMarch(cmd, cloudLayout_);
            gpuMark(cmd, "Wolken");
        }
        if (shafts) {
            lightShafts_.recordMarch(cmd, shaftLayout_, clouds_.current()); // liest das Wolkenbild
            gpuMark(cmd, "Strahlen");
        }
        beginPass(cmd, env, false, true, studio);
        vkCmdSetViewport(cmd, 0, 1, &viewport); // die kleinen Bilder hatten einen eigenen
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        // Verdeckung zuerst: nur auf das Undurchsichtige, nicht auf Wasser, Wolken und Teilchen
        if (occlusion) ao_.recordApply(cmd, aoLayout_);
    }
    VkDescriptorSet copySet = sceneCopy_.descriptorSet();
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    if (!studio && drawn(kSkipWater)) world_.recordWater(cmd);
    // Wolken über die Szene legen (vor den Teilchen: Vögel und Nebel liegen davor), danach die Kopie wieder an Set 2
    if (clouds) {
        clouds_.recordComposite(cmd, cloudLayout_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    }
    // Lichtstrahlen über Szene und Wolken (vor den Teilchen), danach die Kopie wieder an Set 2
    if (shafts) {
        lightShafts_.recordComposite(cmd, shaftLayout_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    }
    // Atmosphäre: durchscheinend über allem, auch über dem Wasser (Nebel auf dem Teich)
    if (!studio && drawn(kSkipParticles)) particles_.record(ctx_, cmd, frameIndex_, frame.particles);
    vkCmdEndRendering(cmd);
    gpuMark(cmd, reflections ? "Wasser+Mischen" : "Szene"); // zweiter Durchgang bzw. der einzige

    recordPostAndHud(cmd, imageIndex, frame);
    gpuMark(cmd, "Nachbearb.+HUD");

    if (!screenshotPath_.empty() && !screenshotBuffer_.buffer) {
        recordScreenshotCopy(cmd, image); // endet ebenfalls in PRESENT_SRC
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
    VK_CHECK(vkEndCommandBuffer(cmd));
}

void Renderer::recordPostAndHud(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame) {
    const VkExtent2D extent = swapchain_.extent();
    const bool studio = frame.studioBackground.has_value();
    // Szene fertig (mit MSAA ist die Auflösung ins HDR-Bild am Ende des Durchgangs geschehen) -> lesbar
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

    // Swapchain-Bild: wird komplett überschrieben (alter Inhalt verworfen)
    VkImage image = swapchain_.image(imageIndex);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    // Die Szene liegt im Rechteck sceneArea (Editor: zwischen den Leisten); füllt sie nicht das ganze Fenster, wird
    // der Rest dunkel gelöscht (die Oberfläche liegt darüber), sonst schreibt der Abschluss jedes Pixel
    const VkRect2D area = sceneArea();
    const bool fullWindow = area.extent.width == extent.width && area.extent.height == extent.height;
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = swapchain_.view(imageIndex),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = fullWindow ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {{0.0035f, 0.0028f, 0.0021f, 1.0f}}}, // 0x0B0907 in sRGB, wie die Leisten
    };
    const VkRenderingInfo info{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    const VkViewport sceneViewport{.x = (float)area.offset.x, .y = (float)area.offset.y,
                                   .width = (float)area.extent.width, .height = (float)area.extent.height,
                                   .maxDepth = 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &sceneViewport);
    vkCmdSetScissor(cmd, 0, 1, &area);
    // Oberfläche: ganzes Fenster
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    // Stimmung der Farbabstimmung nach dem Sonnenstand: Nacht wie die Sterne (Environment::night), Goldstunde, solange
    // die Sonne tief steht (bis ~20° über dem Horizont), am Tag der Rest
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
        // je kleiner gerechnet, desto mehr nachschärfen: 0,25 bei 75 %, 0,4 bei 50 % (nach den angelegten Zielen); bei
        // 100 % nie – dort ist Strecken nur der kurze Übergang beim Ziehen einer Editor-Leiste
        .sharpen = sceneExtent_.width < area.extent.width && renderScale_ != 100
                       ? 0.1f + 0.6f * (1.0f - (float)sceneExtent_.width / (float)area.extent.width)
                       : 0.0f,
    });
    if (captureRequested_) {
        // Bild ohne Oberfläche abgreifen (Editor: Vorschaubilder), dann die Oberfläche darüber weiterzeichnen
        vkCmdEndRendering(cmd);
        recordScreenshotCopy(cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo keep = color;
        keep.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        VkRenderingInfo again = info;
        again.pColorAttachments = &keep;
        vkCmdBeginRendering(cmd, &again);
    }
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (frame.overlay) hud_.record(ctx_, cmd, frameIndex_, extent, *frame.overlay);
    vkCmdEndRendering(cmd);
}
