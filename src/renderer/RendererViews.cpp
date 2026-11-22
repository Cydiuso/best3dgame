#include "renderer/Renderer.h"

#include <cmath>

#include "renderer/Frustum.h"
#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Nebenansichten vor dem Hauptbild: Shadow Maps der Sonne, Seiten der Reflection Probe, planare Wasserspiegelung

using namespace renderer_detail;

bool Renderer::checkProbeMotions(std::span<const TreeMotion> motions) {
    // Signatur aller Bewegungen in der Nähe; ändert sie sich, ist das Spiegelbild veraltet (ein liegender
    // Stamm, der sich nicht mehr rührt, kostet so nichts)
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
    // Die nahe Kaskade jedes Frame, die anderen abwechselnd: dort fällt ein Frame Verzögerung nicht auf, und es spart
    // etwa ein Drittel der Kosten. Auf "niedrig" kommt jede ferne Kaskade nur jedes vierte Frame dran (eine je Frame,
    // im vierten keine): jede behält ihre eigene Lage, die Schatten stimmen also weiter, nur bewegte Bäume und die
    // Sonne ziehen dort etwas nach (spart auf einer Radeon 890M ~1,5 ms)
    static_assert(ShadowMaps::kCascades == 4);
    const uint32_t frameStep = shadowFrame_++;
    const uint32_t farCascades = shadowMaps_.lowDetail() ? (frameStep % 4 < 3 ? 0b0010u << (frameStep % 4) : 0u)
                                                         : (frameStep % 2 == 0 ? 0b0010u : 0b1100u);
    // Schlanker Ablauf (Handy): auch die nahe Kaskade nur jedes zweite Frame, in den Frames dazwischen eine der
    // fernen reihum – halbiert die Geometrie der Schattenkarten je Frame; Schatten bewegter Figuren folgen dann mit
    // 30 statt 60 Bildern je Sekunde
    const uint32_t mobileCascades = frameStep % 2 == 0 ? 0b0001u : 0b0010u << (frameStep / 2 % 3);
    const uint32_t redraw = shadowMapsFresh_ ? 0b1111u : mobilePath_ ? mobileCascades : (0b0001u | farCascades);
    shadowMapsFresh_ = false;
    shadowMaps_.update(frameIndex_, frame.camera, sceneAspect(), frame.environment.sunDirection, redraw);

    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkPipelineStageFlags2 readers = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    for (int c = 0; c < ShadowMaps::kCascades; ++c) {
        if (!(redraw & (1u << c))) continue;
        // Jede Kaskade liegt in der Ecke ihrer Ebene, so groß wie ihre Auflösung (Rest der Ebene ungenutzt)
        const VkExtent2D extent{shadowMaps_.resolution(c), shadowMaps_.resolution(c)};
        const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
        const VkRect2D scissor{.extent = extent};
        // Die Shader des letzten Frames lesen evtl. noch – darauf warten; alter Inhalt wird verworfen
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
        SceneConstants caster = scene; // Zeit (Wind) wie im Bild, nur aus Sicht der Sonne
        caster.viewProj = shadowMaps_.cascade(c);
        vkCmdPushConstants(cmd, casterLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof caster, &caster);
        // Set 0: das Laub liest sein Blattmuster aus dem Laub-Atlas (treeshadow.frag)
        VkDescriptorSet light = lightSlots_[frameIndex_].set;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, casterLayout_, 0, 1, &light, 0, nullptr);
        const bool studio = frame.studioBackground.has_value(); // dort gibt es keine Bäume
        // Auf "niedrig" auch die mittlere Kaskade (35-130 m) mit einfachen Baumformen statt echter Bäume samt Laub –
        // das Laub ist vor allem Geometrie, auf Handy-GPUs der größte Teil dieser Kaskade
        const bool treeShapes = c == ShadowMaps::kCascades - 1 || (shadowMaps_.lowDetail() && c == 2);
        if (c == ShadowMaps::kCascades - 1) {
            if (!studio && drawn(kSkipFarTrees)) trees_.recordFarShadow(cmd); // Weitsicht: Bäume nur als einfache Formen
        } else {
            // Detailstufe nach der Spielkamera, damit der Schatten zum sichtbaren Baum passt
            // --skip gilt auch hier: so zeigt der Abschnitt "Schatten", was welche Objektart darin kostet
            if (!studio && treeShapes) {
                if (drawn(kSkipFarTrees)) trees_.recordFarShadow(cmd);
            } else if (!studio && drawn(kSkipTrees)) {
                trees_.record(ctx_, cmd, frameIndex_, caster.viewProj, frame.camera.position, treeMotions_,
                              (TreePass)((int)TreePass::Shadow0 + c));
            }
            if (!studio && drawn(kSkipProps)) {
                const Frustum casterFrustum(caster.viewProj); // nur, was in diese Kaskade fällt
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

void Renderer::recordProbeFace(VkCommandBuffer cmd, const SceneConstants& frame, const Environment& env) {
    const int face = probe_.takeDirtyFace();
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

    // Seite war lesbar (Wasser der letzten Frames) -> Zeichenziel; alter Inhalt wird verworfen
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
    // Tiefe der Seite: wie die Farbe vom Lesen (Wasser) zum Zeichnen; mit MSAA zusätzlich das Multisample-Ziel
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
    if (msaa) { // ins kleine Multisample-Ziel zeichnen, am Ende in die Würfelseite auflösen
        color.imageView = probe_.msaaColor().view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = probe_.faceView(face);
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    // Die Tiefe bleibt erhalten: das Wasser liest daraus, wie weit jedes Pixel vom Aufnahmepunkt entfernt ist
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = probe_.depthFaceView(face),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // Reversed-Z (wie das Hauptbild)
    };
    if (msaa) {
        // Tiefe lässt sich nicht mitteln. Nächster Abtastpunkt (Reversed-Z: größter Wert), nicht der erste: die Farbe
        // ist gemittelt – ein Texel zu einem Teil Laub, dessen Tiefe aber "Himmel" sagte, gab im Wasser blasse
        // Umrisse naher Kronen (water.frag nimmt fernes Probe-Licht nur dort, wo die Tiefe fern ist).
        // MAX ist in Vulkan optional; SAMPLE_ZERO immer da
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

    // Gleiche Konstanten wie das Hauptbild, nur aus Sicht der Probe
    SceneConstants scene = frame;
    scene.viewProj = probe_.faceViewProj(face);
    toArray(probe_.center(), frame.cameraPosTime[3], scene.cameraPosTime);
    // -1: Probe – Bäume und Gras ohne Wind (common.glsl windActive). Die Seiten werden nur ab und zu neu gezeichnet;
    // mit Wind spränge das Spiegelbild dann sichtbar von einer Lage in die nächste. Szenenkopie gilt hier nicht.
    scene.sunDir[3] = -1.0f;
    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Ohne Figuren (bewegen sich ständig) und ohne Wasser (spiegelt sich nicht selbst)
    sky_.record(cmd);
    // Bäume nur bis 200 m: dahinter liegt über 80 % Nebel, im kleinen Spiegelbild nicht zu unterscheiden
    trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, probe_.center(), treeMotions_, TreePass::Probe, 200.0f);
    const Frustum probeFrustum(scene.viewProj);
    world_.recordProps(cmd, &probeFrustum); // Schilf und Steine am Ufer spiegeln sich (ohne Wind, wie die Bäume)
    Camera grassCamera; // Gras nur nah am Ufer; die Blickrichtung zählt beim Gras nur waagrecht
    grassCamera.position = probe_.center();
    const Vec3 forward = probe_.faceForward(face);
    grassCamera.yaw = std::atan2(forward.x, -forward.z);
    grassCamera.pitch = 0;
    grass_.record(ctx_, cmd, frameIndex_, grassCamera, probe_.radius() + 10.0f);
    // Gelände bis 3 km: auch die Berge spiegeln sich im Teich
    const Frustum faceFrustum(scene.viewProj);
    terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Probe, probe_.center(), &faceFrustum, 3000.0f);
    vkCmdEndRendering(cmd);

    imageBarrier(cmd, probe_.cubeImage(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .layer = (uint32_t)face,
    });    imageBarrier(cmd, probe_.depthCubeImage(), { // Auflösung schreibt je nach Treiber in einer dieser Stufen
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

    // Das Wasser des letzten Frames hat das Bild gelesen -> Zeichenziel (alter Inhalt verworfen)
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
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // Reversed-Z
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

    // Gleiche Konstanten wie das Hauptbild, aus der gespiegelten Kamera; -2 schaltet das Abschneiden unter der
    // Wasserfläche ein (mirrorclip.glsl). Nebel nach dem Abstand zur Spiegelkamera = Länge des gespiegelten Wegs
    const Camera camera = PlanarReflection::mirrorCamera(frame.camera, mirrorLevel_);
    SceneConstants scene = mainScene;
    scene.viewProj = camera.projection(sceneAspect()) * camera.view();
    toArray(camera.position, mainScene.cameraPosTime[3], scene.cameraPosTime);
    scene.sunDir[3] = -2.0f;
    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Wie das Hauptbild, ohne Wasser und Teilchen. Figuren ohne das eigene Werkzeug vor der Kamera (wirft auch keinen
    // Schatten: dieselbe Grenze)
    sky_.record(cmd);
    trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, camera.position, treeMotions_, TreePass::Mirror);
    trees_.recordFar(cmd);
    const Frustum mirrorFrustum(scene.viewProj);
    world_.recordProps(cmd, &mirrorFrustum);
    if (frame.dynamicObjects) world_.recordDynamicObjects(cmd, false, frame.dynamicShadowIndices);
    models_.record(cmd, modelLayout_, false); // alle in Reichweite (der Sichtkegel der Spiegelkamera ist ein anderer)
    grass_.record(ctx_, cmd, frameIndex_, camera, PlanarReflection::kGrassDistance);
    const Frustum frustum(scene.viewProj);
    terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Mirror, camera.position, &frustum,
                    camera.zFar);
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
