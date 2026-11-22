#include "renderer/passes/TreeRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

#include "renderer/Frustum.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "tree.vert.inc"
};
const uint32_t kVertRtSpv[] = {
#include "tree.vert.rt.inc"
};
const uint32_t kVertSmSpv[] = {
#include "tree.vert.sm.inc"
};
const uint32_t kVertCasterSpv[] = {
#include "tree.vert.caster.inc"
};
const uint32_t kShadowFragSpv[] = {
#include "treeshadow.frag.inc"
};
const uint32_t kDepthFragSpv[] = {
#include "treedepth.frag.inc"
};
const uint32_t kBarkFragSpv[] = {
#include "bark.frag.inc"
};
const uint32_t kBarkFragRtSpv[] = {
#include "bark.frag.rt.inc"
};
const uint32_t kBarkFragSmSpv[] = {
#include "bark.frag.sm.inc"
};
const uint32_t kLeavesFragSpv[] = {
#include "leaves.frag.inc"
};
const uint32_t kLeavesFragRtSpv[] = {
#include "leaves.frag.rt.inc"
};
const uint32_t kLeavesFragSmSpv[] = {
#include "leaves.frag.sm.inc"
};
const uint32_t kFarShadowVertSpv[] = {
#include "treefarshadow.vert.inc"
};
const uint32_t kFarShadowFragSpv[] = {
#include "treefarshadow.frag.inc"
};
const uint32_t kFarVertSpv[] = {
#include "treefar.vert.inc"
};
const uint32_t kFarFragSpv[] = {
#include "treefar.frag.inc"
};

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    {.binding = 1, .stride = (uint32_t)sizeof(TreeInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, normal)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, color)},
    {.location = 3, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, position)},
    {.location = 4, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, scale)},
    {.location = 5, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, turn)},
    {.location = 6, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(TreeInstance, shift)},
};

// Teile eines Baums, die getrennt gezeichnet werden. Nach dem Aufschlag ist die Krone zerfallen: nur noch der Stamm
enum Part { kWhole, kUpper, kStumpOnly, kTrunk, kPartCount };

// Kippen um die Schnittfläche (Bogenmaß) in Richtung yaw (wie ein Blickwinkel) als Drehung
Quat tiltTurn(float tilt, float yaw) {
    if (tilt == 0.0f) return {};
    const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
    return quatFromAxisAngle(Vec3{dir.z, 0, -dir.x}, tilt); // Achse = cross(oben, dir): oben kippt Richtung dir
}
size_t bucketOf(uint32_t model, int lod, Part part) {
    return ((size_t)model * kTreeLodCount + (size_t)lod) * kPartCount + part;
}

// Ferne Bäume (Bild bzw. Schattenform): Instanzen fest (alle Bäume, TreeRenderer::FarTree), dazu je Frame ein Byte
// je Baum (ausblenden)
constexpr uint32_t kFarTreeStride = 32;
const VkVertexInputBindingDescription kFarBindings[] = {
    {.binding = 0, .stride = kFarTreeStride, .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
    {.binding = 1, .stride = 1, .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kFarAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 0},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 16},
    {.location = 2, .binding = 1, .format = VK_FORMAT_R8_UINT, .offset = 0},
};

} // namespace

void TreeRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target) {
    // Grenze echter Baum -> Bild nach dem Shaderdetail (treefar.vert liest kSimpleShading und passt dazu)
    farStart_ = target.mobile ? kMobileFarStart : target.simpleShading ? kSimpleFarStart : kFarStart;
    farEnd_ = target.mobile ? kMobileMaxDistance : target.simpleShading ? kSimpleMaxDistance : kMaxDistance;
    lodDistance_ = target.simpleShading ? kSimpleLodDistance : kLodDistance;
    GraphicsPipelineDesc desc{
        .vertexSpirv = shaderFor(target.shadows, kVertSpv, kVertSmSpv, kVertRtSpv),
        .fragmentSpirv = shaderFor(target.shadows, kBarkFragSpv, kBarkFragSmSpv, kBarkFragRtSpv),
        .layout = sceneLayout,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
    };
    barkPipeline_ = createGraphicsPipeline(device, desc);

    desc.fragmentSpirv = shaderFor(target.shadows, kLeavesFragSpv, kLeavesFragSmSpv, kLeavesFragRtSpv);
    desc.alphaToCoverage = true;
    leafPipeline_ = createGraphicsPipeline(device, desc);

    // Ohne MSAA: Tiefe vorab, dann Farbe bei gleicher Tiefe (derselbe Vertex-Shader: gleiche Tiefe, tree.vert
    // "invariant")
    if (target.depthPrepass && target.samples == VK_SAMPLE_COUNT_1_BIT) {
        desc.alphaToCoverage = false;
        desc.depthWrite = false;
        desc.depthEqual = true;
        desc.shaderVariant = 1; // kAfterPrepass
        desc.coarseShading = true; // die Umrisse stehen schon in voller Auflösung in der Tiefe
        leafAfterPipeline_ = createGraphicsPipeline(device, desc);
        desc.fragmentSpirv = shaderFor(target.shadows, kBarkFragSpv, kBarkFragSmSpv, kBarkFragRtSpv);
        barkAfterPipeline_ = createGraphicsPipeline(device, desc);
        desc.fragmentSpirv = kDepthFragSpv;
        // Vertex-Shader ohne Schatten: dieselbe Lage (tree.vert "invariant"), aber ohne die Schattenabfrage je
        // Laubecke, die nur die Farbe braucht – Handy-GPUs rechnen jede Ecke zweimal
        desc.vertexSpirv = kVertSpv;
        desc.depthWrite = true;
        desc.depthEqual = false;
        desc.colorWrite = false;
        desc.coarseShading = false;
        desc.shaderVariant = 0;
        depthPipeline_ = createGraphicsPipeline(device, desc);
    }

    // Ferne Bäume: Instanzen fest (alle Bäume), dazu je Frame ein Byte je Baum (ausblenden)
    farPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFarVertSpv,
        .fragmentSpirv = kFarFragSpv,
        .layout = sceneLayout,
        .target = target,
        .vertexInput = {kFarBindings, kFarAttributes},
        .depthTest = true,
        .depthWrite = true,
        .shaderVariant = target.mobile ? 1 : 0, // treefar.vert kTreeVariant: Grenze zum Bild
    });
}

void TreeRenderer::createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat) {
    // Rinde ohne Fragment-Shader wäre billiger, aber die Überblendung der Detailstufen (lodKeep) braucht ihn
    GraphicsPipelineDesc desc{
        .vertexSpirv = kVertCasterSpv, // ohne Wind
        .fragmentSpirv = kShadowFragSpv,
        .layout = layout,
        .target = {.depth = depthFormat},
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
    };
    barkShadowPipeline_ = createGraphicsPipeline(device, desc);
    leafShadowPipeline_ = createGraphicsPipeline(device, desc);

    // Weitsicht: alle Bäume als einfache Formen (Daten wie die fernen Bäume)
    farShadowPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFarShadowVertSpv,
        .fragmentSpirv = kFarShadowFragSpv,
        .layout = layout,
        .target = {.depth = depthFormat},
        .vertexInput = {kFarBindings, kFarAttributes},
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
    });
}

void TreeRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, barkPipeline_, nullptr);
    vkDestroyPipeline(device, leafPipeline_, nullptr);
    for (VkPipeline* p : {&depthPipeline_, &barkAfterPipeline_, &leafAfterPipeline_}) {
        vkDestroyPipeline(device, *p, nullptr);
        *p = VK_NULL_HANDLE;
    }
    vkDestroyPipeline(device, barkShadowPipeline_, nullptr);
    vkDestroyPipeline(device, leafShadowPipeline_, nullptr);
    vkDestroyPipeline(device, farPipeline_, nullptr);
    vkDestroyPipeline(device, farShadowPipeline_, nullptr);
    barkPipeline_ = leafPipeline_ = barkShadowPipeline_ = leafShadowPipeline_ = farPipeline_ = VK_NULL_HANDLE;
    farShadowPipeline_ = VK_NULL_HANDLE;
}

void TreeRenderer::destroy(VkDevice device) {
    destroyMesh(device, mesh_);
    destroyBuffer(device, farTrees_);
    farHidden_.destroy(device);
    for (DynamicBuffer& b : instanceBuffers_) b.destroy(device);
    destroyPipelines(device);
}

void TreeRenderer::upload(const VulkanContext& ctx, const TreeData& data) {
    vkDeviceWaitIdle(ctx.device());
    destroyMesh(ctx.device(), mesh_);
    destroyBuffer(ctx.device(), farTrees_);
    mesh_ = uploadMesh(ctx, data.mesh);
    models_ = data.models;
    buckets_.assign(models_.size() * kTreeLodCount * kPartCount, {});
    setPlacements(ctx, data.trees);
}

void TreeRenderer::setPlacements(const VulkanContext& ctx, std::span<const TreePlacement> trees) {
    vkDeviceWaitIdle(ctx.device()); // der Puffer der fernen Bäume wird noch gelesen
    destroyBuffer(ctx.device(), farTrees_);
    trees_.assign(trees.begin(), trees.end());

    // Raster: Zellen um alle Bäume, je Zelle die Bäume darin und ihre Höhe (Fuß bis Wipfel)
    float extent = 0;
    for (const TreePlacement& t : trees_) extent = std::max({extent, std::abs(t.x), std::abs(t.z)});
    gridSide_ = std::max(1, (int)std::ceil((extent + 1.0f) * 2.0f / kCell));
    gridHalf_ = (float)gridSide_ * kCell * 0.5f;
    cells_.assign((size_t)gridSide_ * gridSide_, {});
    auto cellOf = [&](const TreePlacement& t) {
        const int cx = std::clamp((int)std::floor((t.x + gridHalf_) / kCell), 0, gridSide_ - 1);
        const int cz = std::clamp((int)std::floor((t.z + gridHalf_) / kCell), 0, gridSide_ - 1);
        return (size_t)cz * gridSide_ + cx;
    };
    for (const TreePlacement& t : trees_) ++cells_[cellOf(t)].count;
    uint32_t first = 0;
    for (Cell& c : cells_) {
        c.first = first;
        first += c.count;
        c.count = 0;
        c.lo = 1e9f;
        c.hi = -1e9f;
    }
    cellTrees_.resize(trees_.size());
    for (size_t i = 0; i < trees_.size(); ++i) {
        const TreePlacement& t = trees_[i];
        Cell& c = cells_[cellOf(t)];
        cellTrees_[c.first + c.count++] = (uint32_t)i;
        const TreeModelRanges& m = models_[t.model];
        c.lo = std::min(c.lo, t.y - 1.0f);
        c.hi = std::max(c.hi, t.y + (m.height + m.boundRadius) * t.scale); // auch gekippt/fallend noch darin
    }

    // Ferne Bäume: alle fest im GPU-Speicher
    static_assert(sizeof(FarTree) == kFarTreeStride);
    std::vector<FarTree> farList; // nicht "far": unter Windows ein (leeres) Makro aus windef.h
    farList.reserve(trees_.size());
    for (const TreePlacement& t : trees_) {
        const TreeModelRanges& m = models_[t.model];
        farList.push_back({t.x, t.y, t.z, m.height * t.scale, m.crownRadius * t.scale, (float)m.species, t.tint, 0});
    }
    if (!farList.empty())
        farTrees_ = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(farList)));
}

void TreeRenderer::prepareFar(const VulkanContext& ctx, int frameSlot, const TreeMotionTable& motions) {
    farHiddenFrame_ = VK_NULL_HANDLE;
    if (!farTrees_.buffer) return;
    // Bewegte Bäume (gefällt, fallend, nachwachsend) nicht als Bild: das zeigte sie aufrecht und ganz
    hiddenScratch_.assign(trees_.size(), 0);
    for (size_t i = 0; i < trees_.size(); ++i)
        if (motions.find(i)) hiddenScratch_[i] = 1;
    farHiddenFrame_ = farHidden_.upload(ctx, frameSlot, std::as_bytes(std::span(hiddenScratch_)));
}

void TreeRenderer::recordFar(VkCommandBuffer cmd) const {
    if (!farHiddenFrame_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, farPipeline_);
    const VkBuffer buffers[] = {farTrees_.buffer, farHiddenFrame_};
    const VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdDraw(cmd, 6, (uint32_t)trees_.size(), 0, 0);
}

void TreeRenderer::recordFarShadow(VkCommandBuffer cmd) const {
    if (!farHiddenFrame_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, farShadowPipeline_);
    const VkBuffer buffers[] = {farTrees_.buffer, farHiddenFrame_};
    const VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdDraw(cmd, 6, (uint32_t)trees_.size(), 0, 0);
}

void TreeRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Mat4& viewProj,
                          const Vec3& cameraPosition, const TreeMotionTable& motions, TreePass pass,
                          float maxDistance) {
    const bool shadow = pass >= TreePass::Shadow0;
    if (pass == TreePass::Main) drawn_[0] = drawn_[1] = triangles_ = 0;
    // Im Hauptbild und Spiegel enden die echten Bäume, wo das Bild übernimmt (Shaderdetail "einfach": näher)
    const bool imaged = pass == TreePass::Main || pass == TreePass::Mirror;
    if (imaged) maxDistance = std::min(maxDistance, farEnd_);
    if (mesh_.indexCount == 0 || trees_.empty()) return;

    // Sichtbare Bäume einsammeln und nach Modell, Stufe und Teil sortieren; nur in den Rasterzellen um die Kamera
    const Frustum frustum(viewProj);
    for (auto& b : buckets_) b.clear();
    const int cx0 = std::max(0, (int)std::floor((cameraPosition.x - maxDistance + gridHalf_) / kCell));
    const int cx1 = std::min(gridSide_ - 1, (int)std::floor((cameraPosition.x + maxDistance + gridHalf_) / kCell));
    const int cz0 = std::max(0, (int)std::floor((cameraPosition.z - maxDistance + gridHalf_) / kCell));
    const int cz1 = std::min(gridSide_ - 1, (int)std::floor((cameraPosition.z + maxDistance + gridHalf_) / kCell));
    // Ein Baum: sichtbar? dann seine Teile in die Eimer
    auto visit = [&](size_t i) {
        const TreeMotion* motion = motions.find(i);
        const TreePlacement t = placedTree(trees_[i], motion);
        const TreeModelRanges& m = models_[t.model];
        const Vec3 foot{t.x, t.y, t.z};
        const float scale = t.scale * (motion ? motion->grow : 1.0f);
        const bool tilted = motion && (motion->tilt != 0.0f || motion->freeTrunk);
        // Gekippt: Kugel um den Fußpunkt, die den Baum in jeder Lage umfasst
        const Vec3 center = tilted ? foot : foot + Vec3{0, m.height * 0.5f * scale, 0};
        float radius = tilted ? (m.height * 0.5f + m.boundRadius) * scale : m.boundRadius * scale;
        // Ein rollender Stamm kann sich weit vom Fußpunkt entfernen
        if (motion && motion->freeTrunk) radius += length(motion->trunkBase - foot);
        const float dist = length(foot - cameraPosition);
        if (dist - radius > maxDistance) return;
        if (!frustum.sphereVisible(center, radius)) return;
        // Im Hauptbild (und seinem Spiegelbild) ab kFarStart ausblenden: dort übernimmt das ferne Bild
        // (Rastermuster, kein Springen)
        const float farFade = imaged && !motion ? 1.0f - smoothstep(farStart_, farEnd_, dist) : 1.0f;
        if (farFade <= 0.0f) return;

        float share = 1.0f - std::clamp((dist - (lodDistance_ - kLodBand * 0.5f)) / kLodBand, 0.0f, 1.0f);
        // Probe: ohne Überblenden (lodKeep wählt per Pixelmuster) – in der niedrig aufgelösten Würfelseite würde das
        // Muster zu Blöcken, die das Wasser vergrößert spiegelt. Die Probe steht still, ein harter Wechsel fällt nicht auf
        if (pass == TreePass::Probe) share = share >= 0.5f ? 1.0f : 0.0f;
        auto add = [&](Part part, const Quat& turn, const Vec3& shift, float fade) {
            TreeInstance inst{{t.x, t.y, t.z}, t.rotation, scale, t.tint, 0.0f, share * fade,
                              {turn.x, turn.y, turn.z, turn.w}, {shift.x, shift.y, shift.z}, m.cutHeight};
            if (share > 0.0f && fade > 0.0f) buckets_[bucketOf(t.model, 0, part)].push_back(inst);
            if (share < 1.0f && fade > 0.0f) {
                inst.keepFrom = share;
                inst.keepTo = share + (1.0f - share) * fade;
                buckets_[bucketOf(t.model, 1, part)].push_back(inst);
            }
        };
        if (!motion) {
            add(kWhole, {}, {}, farFade);
            return;
        }
        const Quat crownTurn = tiltTurn(motion->tilt, motion->tiltYaw);
        if (motion->crown && motion->crownGone) {
            // Krone zerfallen: nur der Stamm – frei, wo die Physik ihn hat, sonst noch auf der Fallkurve
            const Vec3 pivot{t.x, t.y + m.cutHeight * scale, t.z};
            if (motion->freeTrunk) add(kTrunk, motion->trunkTurn, motion->trunkBase - pivot, motion->fade);
            else add(kTrunk, crownTurn, {}, motion->fade);
        } else if (motion->crown) {
            add(motion->stump ? kUpper : kWhole, crownTurn, {}, motion->fade);
        }
        if (motion->stump) add(kStumpOnly, {}, {}, 1.0f);
    };
    for (int cz = cz0; cz <= cz1; ++cz)
    for (int cx = cx0; cx <= cx1; ++cx) {
    const Cell& cell = cells_[(size_t)cz * gridSide_ + cx];
    if (cell.count == 0) continue;
    // Zelle um die Kronenbreite vergrößert (Bäume ragen über ihre Zelle hinaus)
    const Vec3 lo{-gridHalf_ + (float)cx * kCell - 12.0f, cell.lo, -gridHalf_ + (float)cz * kCell - 12.0f};
    const Vec3 hi{lo.x + kCell + 24.0f, cell.hi, lo.z + kCell + 24.0f};
    if (!frustum.boxVisible(lo, hi)) continue;
    for (uint32_t k = cell.first; k < cell.first + cell.count; ++k) {
        const size_t i = cellTrees_[k];
        // Gezogene Bäume (Editor) stehen woanders als in ihrer Rasterzelle: unten einzeln
        if (const TreeMotion* motion = motions.find(i); motion && motion->placed) continue;
        visit(i);
    }
    }
    for (const TreeMotion& motion : motions.all())
        if (motion.placed && motion.tree < trees_.size()) visit(motion.tree);

    // Im Bild von vorn nach hinten: nahe Kronen verdecken die dahinter, deren Pixel fallen dann schon beim Tiefentest
    // weg (Laubkarten liegen vielfach übereinander – im Vollbild der größte Teil der Baumkosten)
    if (!shadow) {
        const auto distance2 = [&](const TreeInstance& t) {
            const float dx = t.position[0] - cameraPosition.x, dz = t.position[2] - cameraPosition.z;
            return dx * dx + dz * dz;
        };
        const auto nearer = [&](const TreeInstance& a, const TreeInstance& b) { return distance2(a) < distance2(b); };
        for (auto& b : buckets_) std::sort(b.begin(), b.end(), nearer);
    }
    instances_.clear();
    firstInstance_.clear();
    for (const auto& b : buckets_) {
        firstInstance_.push_back((uint32_t)instances_.size());
        instances_.insert(instances_.end(), b.begin(), b.end());
    }
    if (instances_.empty()) return;
    VkBuffer instanceBuffer =
        instanceBuffers_[(size_t)pass].upload(ctx, frameSlot, std::as_bytes(std::span(instances_)));

    const VkBuffer vertexBuffers[] = {mesh_.vertexBuffer.buffer, instanceBuffer};
    const VkDeviceSize offsets[] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, mesh_.indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);

    // Erst Laub, dann Rinde: Äste hinter Blättern fallen so schon beim Tiefentest weg (vor dem teuren
    // Fragment-Shader mit Schattenstrahl). Im Bild ohne MSAA davor beides nur in die Tiefe (Schritte 3 und 2), die
    // Farbe danach nur noch bei gleicher Tiefe
    const bool prepass = !shadow && depthPipeline_ != VK_NULL_HANDLE;
    for (int step = prepass ? 3 : 1; step >= 0; --step) { // ungerade = Laub, gerade = Rinde
        const bool bark = step % 2 == 0;
        VkPipeline pipeline = shadow     ? (bark ? barkShadowPipeline_ : leafShadowPipeline_)
                              : step >= 2 ? depthPipeline_
                              : prepass   ? (bark ? barkAfterPipeline_ : leafAfterPipeline_)
                                          : (bark ? barkPipeline_ : leafPipeline_);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        // Erst die nahe Detailstufe aller Modelle, dann die ferne (ebenfalls: vorn zuerst)
        for (int lod = 0; lod < kTreeLodCount; ++lod)
        for (size_t model = 0; model < models_.size(); ++model)
        for (int p = 0; p < kPartCount; ++p) {
            const Part part = (Part)p;
            const size_t i = bucketOf((uint32_t)model, lod, part);
            const uint32_t count = (uint32_t)buckets_[i].size();
            const uint32_t first = firstInstance_[i];
            const TreeModelRanges& m = models_[model];
            const TreeMeshRange* range = nullptr;
            if (bark) {
                range = part == kWhole   ? &m.bark[lod]
                      : part == kUpper   ? &m.upper[lod]
                      : part == kTrunk   ? &m.trunk[lod]
                                         : &m.stump[lod];
            } else if (part != kStumpOnly && part != kTrunk) {
                range = &m.leaves[lod];
            }
            if (count && range && range->indexCount) {
                vkCmdDrawIndexed(cmd, range->indexCount, count, range->firstIndex, range->vertexOffset, first);
                if (pass == TreePass::Main && step < 2) triangles_ += (int)(range->indexCount / 3 * count);
            }
            if (bark && step < 2 && part != kStumpOnly && part != kTrunk && pass == TreePass::Main)
                drawn_[lod] += (int)count;
        }
    }
}
