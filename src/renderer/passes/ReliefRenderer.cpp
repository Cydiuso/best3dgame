// A ground of pixels in depth on the GPU (see ReliefRenderer.h)
#include "renderer/passes/ReliefRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <iterator>
#include <span>
#include <string>
#include <utility>

#include "core/Log.h"
#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "relief.vert.inc"
};
const uint32_t kCasterSpv[] = {
#include "relief.vert.caster.inc"
};
const uint32_t kFragSpv[] = {
#include "relief.frag.inc"
};
const uint32_t kModelFragSpv[] = {
#include "relief.frag.model.inc"
};
const uint32_t kCascadeVertSpv[] = {
#include "reliefcascade.vert.inc"
};
const uint32_t kCascadeFragSpv[] = {
#include "reliefcascade.frag.inc"
};
const uint32_t kShadeFragSpv[] = {
#include "reliefshade.frag.inc"
};
const uint32_t kGlowFragSpv[] = {
#include "reliefglow.frag.inc"
};
const uint32_t kCopyVertSpv[] = {
#include "post.vert.inc"
};
const uint32_t kCopyFragSpv[] = {
#include "reliefcopy.frag.inc"
};

constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_SRGB; // (samples are averaged in linear light)
constexpr float    kFront = 4.0f;                            // m in front of the plane: nothing stands nearer to the eye
constexpr int      kMaxScorched = 48;
constexpr int      kLampCols = 24, kLampRows = 14;           // cells over all lamps of a picture
constexpr int      kScorchCols = 8, kScorchRows = 7;         // and over all its burnt places
static_assert(FlatLayer::kMaxLights <= 64);                  // (two words of bits)
constexpr VkFormat kShadeFormat = VK_FORMAT_R16G16_SFLOAT;
constexpr VkFormat kGlowFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr uint32_t kGlowLevels = 5;
constexpr float    kSoftOver = 4.0f;                         // m: from what stands so far off a shadow is as soft as it gets
constexpr uint64_t kKeep = DynamicBuffer::kMaxSlots + 2;     // pictures until a mesh nobody shows is freed

// must match the block Relief of relief.glsl (std140)
struct ReliefBlock {
    Mat4  shadow;
    float place[4], eye[4], sunDirection[4], sunColor[4], skyColor[4], groundColor[4];
    float rock[4], rockLow[4], groove[4], wet[4], cover[4], coverDry[4];
    float heights[4], extent[4], haze[4];
    float turn[3][4], eyePlace[4], shape[4];
    float scorched[kMaxScorched][4];
    float lampPlace[FlatLayer::kMaxLights][4];
    float lampColor[FlatLayer::kMaxLights][4];
    float shockPlace[ReliefPicture::kMaxShocks][4], shockTime[ReliefPicture::kMaxShocks][4];
    float indoors[4]; // rgb, w: how dark (0 without skins)
    struct Skin {
        float rock[4], rockLow[4], groove[4], wet[4], cover[4], coverDry[4], size[4];
    } skins[kReliefSkins];
    float    lampGrid[4];
    uint32_t lampCells[kLampRows][kLampCols][2]; // bits of the lamps that reach into a cell
    uint32_t lampReach[FlatLayer::kMaxLights][ReliefPicture::kLampWays / 2]; // two in each, 1/256 m (packReach)
    // Per lamp, four in a vector: from the middle of a tube of light to one end, x and y in 1/256 m (packLine), 0 no tube
    uint32_t lampLine[(FlatLayer::kMaxLights + 3) / 4][4];
    float    scorchGrid[4];
    uint32_t scorchCells[kScorchRows][kScorchCols][2]; // bits of the burnt places
};
static_assert(sizeof(ReliefBlock) == 64 + 20 * 16 + (kMaxScorched + 2 * FlatLayer::kMaxLights + 2 * ReliefPicture::kMaxShocks) * 16 + 16 + kReliefSkins * 7 * 16 +
                                     16 + kLampCols * kLampRows * 8 + FlatLayer::kMaxLights * ReliefPicture::kLampWays * 2 + 16 + kScorchCols * kScorchRows * 8 +
                                     (FlatLayer::kMaxLights + 3) / 4 * 16);
static_assert(sizeof(ReliefBlock) <= 16384); // (what every GPU takes)

// must match the push constants Piece of relief.glsl
struct PieceConstants {
    float rows[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    float tint[4] = {1, 1, 1, 1}, cell[4] = {0, 0, 1, 1}, more[4] = {0, 0, 0, 0};
};
static_assert(sizeof(PieceConstants) == 96);

// must match the push constants of reliefcopy.frag and reliefglow.frag
struct CopyConstants { float srgbTarget, scaled, target[2], faded; };
struct GlowConstants {
    float light[4], color[4];
    float bloom, threshold, aspect, waterline;
    float srgbTarget, pad[3];
};
constexpr VkShaderStageFlags kBothStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
// must match reliefcascade.vert: patches of a sheet of falling water, puffs of foam and of mist at its foot
constexpr uint32_t kCascadeAcross = 10, kCascadeDown = 36, kFoamPuffs = 16, kMistPuffs = 9;

void put(float (&to)[4], const Vec3& v, float w) { to[0] = v.x, to[1] = v.y, to[2] = v.z, to[3] = w; }

// Notes for each cell of a grid over these boxes (left, bottom, right, top; m) which of them reach into it: a pixel only asks
// those. grid: its lower left corner, cells per m
template <int kRows, int kCols>
void sortIntoCells(const float (*boxes)[4], int count, float (&grid)[4], uint32_t (&cells)[kRows][kCols][2]) {
    float left = 1e9f, bottom = 1e9f, right = -1e9f, top = -1e9f;
    for (int i = 0; i < count; ++i) {
        left = std::min(left, boxes[i][0]), right = std::max(right, boxes[i][2]);
        bottom = std::min(bottom, boxes[i][1]), top = std::max(top, boxes[i][3]);
    }
    const float perX = kCols / std::max(right - left, 0.01f), perY = kRows / std::max(top - bottom, 0.01f);
    put(grid, {left, bottom, perX}, perY);
    for (int i = 0; i < count; ++i) {
        const float (&b)[4] = boxes[i];
        // (a hair wider: what is rounded here and in the shader must not cut anything off)
        const auto cell = [](float at, int all) { return std::clamp((int)std::floor(at), 0, all - 1); };
        const int x0 = cell((b[0] - left) * perX - 0.01f, kCols), x1 = cell((b[2] - left) * perX + 0.01f, kCols);
        const int y0 = cell((b[1] - bottom) * perY - 0.01f, kRows), y1 = cell((b[3] - bottom) * perY + 0.01f, kRows);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) cells[y][x][i / 32] |= 1u << (i % 32);
    }
}

// A burnt place reaches a little past its radius (relief.frag)
void sortScorched(ReliefBlock& block, int count) {
    if (count <= 0) return;
    float box[kMaxScorched][4];
    for (int i = 0; i < count; ++i) {
        const float* p = block.scorched[i];
        const float reach = 1.1f * std::max(p[2], 0.01f) + 0.01f;
        box[i][0] = p[0] - reach, box[i][1] = p[1] - reach, box[i][2] = p[0] + reach, box[i][3] = p[1] + reach;
    }
    sortIntoCells(box, count, block.scorchGrid, block.scorchCells);
}

// Two lengths (m) of lampReach: unsigned 16 bit numbers in 1/256 m (relief.glsl lampWay)
uint32_t packReach(float low, float high) {
    const auto part = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 255.0f) * 256.0f); };
    return part(low) | part(high) << 16;
}

float unpackReach(const uint32_t* reach, int way) { return (float)((reach[way / 2] >> (way % 2 * 16)) & 0xFFFF) / 256.0f; }

// x, y (m) of lampLine: two signed 16 bit numbers in 1/256 m (relief.glsl lampLine)
uint32_t packLine(float x, float y) {
    const auto part = [](float v) { return (uint32_t)(uint16_t)(int16_t)std::lround(std::clamp(v, -127.0f, 127.0f) * 256.0f); };
    return part(x) | part(y) << 16;
}

// The same for the lamps. One in a room reaches as far as its walls (and the soft edge of relief.frag)
void sortLamps(ReliefBlock& block, int count) {
    if (count <= 0) return;
    float box[FlatLayer::kMaxLights][4]; // left, bottom, right, top
    for (int i = 0; i < count; ++i) {
        const float* p = block.lampPlace[i];
        float (&b)[4] = box[i];
        b[0] = b[1] = -p[2], b[2] = b[3] = p[2];
        const uint32_t line = block.lampLine[i / 4][i % 4];
        const float halfX = std::abs((int16_t)(line & 0xFFFF) / 256.0f), halfY = std::abs((int16_t)(line >> 16) / 256.0f);
        if (halfX > 0 || halfY > 0) { // a tube: its box grown by how far it gets (hemmed: the farthest of its places)
            float most = p[2];
            if (block.lampColor[i][3] > 0) {
                float farthest = 0;
                for (int way = 0; way < ReliefPicture::kLampWays; ++way) farthest = std::max(farthest, unpackReach(block.lampReach[i], way));
                most = std::min(most, farthest + 1.35f);
            }
            b[0] = -halfX - most, b[1] = -halfY - most, b[2] = halfX + most, b[3] = halfY + most;
        } else if (block.lampColor[i][3] > 0) {
            constexpr int kWays = ReliefPicture::kLampWays;
            constexpr float kSoftEdge = 1.25f + 0.1f;
            float to[4] = {0, 0, 0, 0};
            for (int way = 0; way < kWays; ++way) {
                // (between two ways the longer one counts)
                const uint32_t* reach = block.lampReach[i];
                const float away = std::max({unpackReach(reach, (way + kWays - 1) % kWays), unpackReach(reach, way),
                                             unpackReach(reach, (way + 1) % kWays)}) + kSoftEdge;
                const float angle = ((float)way / kWays - 0.5f) * 6.2831853f, x = std::cos(angle) * away, y = std::sin(angle) * away;
                to[0] = std::min(to[0], x), to[1] = std::min(to[1], y), to[2] = std::max(to[2], x), to[3] = std::max(to[3], y);
            }
            for (int k = 0; k < 2; ++k) b[k] = std::max(b[k], to[k]), b[k + 2] = std::min(b[k + 2], to[k + 2]);
        }
        b[0] += p[0], b[1] += p[1], b[2] += p[0], b[3] += p[1];
    }
    sortIntoCells(box, count, block.lampGrid, block.lampCells);
}

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(ReliefVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(ReliefVertex, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R8G8B8A8_SNORM, .offset = (uint32_t)offsetof(ReliefVertex, normal)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(ReliefVertex, color)},
    {.location = 3, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = (uint32_t)offsetof(ReliefVertex, extra)},
};

void barrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
             VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess,
             uint32_t level = 0) {
    const VkImageMemoryBarrier2 b{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage,
        .srcAccessMask = srcAccess,
        .dstStageMask = dstStage,
        .dstAccessMask = dstAccess,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {.aspectMask = aspect, .baseMipLevel = level, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cmd, &dep);
}
// A set of one picture (binding 0)
void showIn(VkDevice device, VkDescriptorSet set, VkSampler sampler, VkImageView view) {
    const VkDescriptorImageInfo image{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &image};
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}
constexpr VkPipelineStageFlags2 kDepthStages =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
constexpr VkAccessFlags2 kDepthAccess =
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

// Drawing into a small image that a fragment shader read in the frame before and reads again afterwards; what it held is of no use
void beginImage(VkCommandBuffer cmd, VkImage image, VkImageView view, VkExtent2D extent) {
    barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    const VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // (all of it is written)
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    const VkRenderingInfo info{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {.extent = extent}, .layerCount = 1,
                               .colorAttachmentCount = 1, .pColorAttachments = &color};
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{0, 0, (float)extent.width, (float)extent.height, 0, 1};
    const VkRect2D   scissor{{0, 0}, extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}
void endImage(VkCommandBuffer cmd, VkImage image) {
    vkCmdEndRendering(cmd);
    barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

// Sheets and spray of falling water (reliefcascade.vert makes their corners itself)
void drawCascades(VkCommandBuffer cmd, VkPipelineLayout layout, const std::vector<ReliefCascade>& cascades) {
    for (const ReliefCascade& c : cascades) {
        PieceConstants pc{.rows = {{c.x, c.top, c.bottom, std::min(c.begins, c.top)}, {c.width, c.z, c.lip, c.flow}, {c.gap[0], c.gap[1], c.gap[2], c.seed}},
                          .tint = {c.color[0], c.color[1], c.color[2], c.opacity},
                          .cell = {c.foam[0], c.foam[1], c.foam[2], c.time}};
        pc.more[0] = c.spray ? 1.0f : 0.0f;
        const auto draw = [&](uint32_t vertices, uint32_t instances) {
            vkCmdPushConstants(cmd, layout, kBothStages, 0, sizeof pc, &pc);
            vkCmdDraw(cmd, vertices, instances, 0, 0);
        };
        if (c.spray) {
            draw(6, kFoamPuffs);
            pc.more[1] = 1;
            draw(6, kMistPuffs);
        } else draw(6 * kCascadeAcross * kCascadeDown, 1);
    }
}

} // namespace

void ReliefRenderer::init(const VulkanContext& ctx) {
    ready_ = true;
    arena_.init(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    VkDevice device = ctx.device();
    VkPhysicalDeviceProperties gpu;
    vkGetPhysicalDeviceProperties(ctx.physicalDevice(), &gpu);
    const VkSampleCountFlags both = gpu.limits.framebufferColorSampleCounts & gpu.limits.framebufferDepthSampleCounts;
    mostSamples_ = both & VK_SAMPLE_COUNT_4_BIT ? VK_SAMPLE_COUNT_4_BIT : both & VK_SAMPLE_COUNT_2_BIT ? VK_SAMPLE_COUNT_2_BIT : VK_SAMPLE_COUNT_1_BIT;
    depthFormat_ = AttachmentImage::chooseDepthFormat(ctx.physicalDevice());
    createShadow(ctx);
    VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .compareEnable = VK_TRUE,
        .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
    };
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &shadowSampler_));
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_NEAREST;
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &copySampler_));
    samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &noiseSampler_));

    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.maxLod = 5; // (smaller ones would mix the cells of a sheet)
    VK_CHECK(vkCreateSampler(device, &samplerInfo, nullptr, &pictureSampler_));

    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 3, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 4, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)std::size(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));
    const VkDescriptorSetLayoutBinding picture{.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &picture;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &copySetLayout_));
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &pictureSetLayout_));
    constexpr uint32_t kSets = kMaxTargets * DynamicBuffer::kMaxSlots;
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kSets},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * kSets + 5 * kMaxTargets + kMaxPictures},
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
        .maxSets = kSets + 5 * kMaxTargets + kMaxPictures,
        .poolSizeCount = (uint32_t)std::size(sizes),
        .pPoolSizes = sizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    auto allocate = [&](VkDescriptorSetLayout of, VkDescriptorSet& set) {
        const VkDescriptorSetAllocateInfo info{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &of,
        };
        VK_CHECK(vkAllocateDescriptorSets(device, &info, &set));
    };
    for (auto& ofTarget : sets_)
        for (VkDescriptorSet& set : ofTarget) allocate(setLayout_, set);
    for (Target& t : targets_)
        for (VkDescriptorSet* set : {&t.copy, &t.oldCopy, &t.seenSet, &t.brightSet, &t.glowSet}) allocate(copySetLayout_, *set);
    const VkDescriptorSetLayout setLayouts[] = {setLayout_, pictureSetLayout_};
    layout_ = createPipelineLayout(device, sizeof(PieceConstants), setLayouts);
    copyLayout_ = createPipelineLayout(device, sizeof(CopyConstants), copySetLayout_);
    glowLayout_ = createPipelineLayout(device, sizeof(GlowConstants), copySetLayout_);
    blocks_.assign(kMaxTargets, DynamicBuffer{VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT});

    shadowPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kCasterSpv,
        .layout = layout_,
        .target = {.depth = depthFormat_},
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
        .depthClamp = ctx.depthClampSupported(),
    });
    Pipelines made = build(device, quality_);
    install(made);
    setTarget(device, screenTarget_, srgb_);
}

void ReliefRenderer::createShadow(const VulkanContext& ctx) {
    const uint32_t size = quality_.shadows <= 1 ? 1024 : quality_.shadows == 2 ? 2048 : 4096;
    if (size == shadowSize_) return;
    shadowSize_ = size;
    shadow_.destroy(ctx.device());
    shadow_.create(ctx, depthFormat_, {size, size}, VK_SAMPLE_COUNT_1_BIT,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
}

VkSampleCountFlagBits ReliefRenderer::samplesOf(const PictureQuality& quality) const {
    return std::min(mostSamples_, quality.samples >= 4 ? VK_SAMPLE_COUNT_4_BIT : quality.samples >= 2 ? VK_SAMPLE_COUNT_2_BIT : VK_SAMPLE_COUNT_1_BIT);
}

ReliefRenderer::Pipelines ReliefRenderer::build(VkDevice device, const PictureQuality& quality) const {
    Pipelines made;
    const VkSampleCountFlagBits samples = samplesOf(quality);
    const int levels = quality.shadows << 4 | (quality.occlusion ? 1 << 8 : 0) | (int)samples << 9; // (kLevels of relief.frag)
    const auto ground = [&, this](int skins) {
        return createGraphicsPipeline(device, {
            .vertexSpirv = kVertSpv,
            .fragmentSpirv = kFragSpv,
            .layout = layout_,
            .target = {.color = kPictureFormat, .depth = depthFormat_, .samples = samples},
            .vertexInput = {kBindings, kAttributes},
            .depthTest = true,
            .depthWrite = true,
            .shaderVariant = levels | quality.detail | skins << 12,
        });
    };
    // (all at once: each takes a tenth of a second and more)
    auto skinned = std::async(std::launch::async, ground, 1), crafted = std::async(std::launch::async, ground, 3);
    made.pipeline = ground(0);
    made.model = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kModelFragSpv,
        .layout = layout_,
        .target = {.color = kPictureFormat, .depth = depthFormat_, .samples = samples},
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = true,
        .alphaBlend = true,
        .premultipliedAlpha = true,
        .shaderVariant = levels | (quality.detail == 1 ? 0 : quality.detail), // (their shadows get by with fewer lookups)
    });
    made.cascade = createGraphicsPipeline(device, {
        .vertexSpirv = kCascadeVertSpv,
        .fragmentSpirv = kCascadeFragSpv,
        .layout = layout_,
        .target = {.color = kPictureFormat, .depth = depthFormat_, .samples = samples},
        .depthTest = true, // (behind rock and figures, but it hides nothing that is drawn after it)
        .alphaBlend = true,
        .premultipliedAlpha = true,
        .shaderVariant = levels | quality.detail,
    });
    if (quality.occlusion) {
        made.seen = createGraphicsPipeline(device, {
            .vertexSpirv = kVertSpv,
            .layout = layout_,
            .target = {.depth = depthFormat_},
            .vertexInput = {kBindings, kAttributes},
            .depthTest = true,
            .depthWrite = true,
            .cameraDepth = true,
        });
        made.shade = createGraphicsPipeline(device, {
            .vertexSpirv = kCopyVertSpv,
            .fragmentSpirv = kShadeFragSpv,
            .layout = layout_,
            .target = {.color = kShadeFormat},
            .shaderVariant = quality.shadows > 3 ? 18 : 11,
        });
    }
    if (quality.bloom || quality.shafts > 0) {
        GraphicsPipelineDesc step{.vertexSpirv = kCopyVertSpv, .fragmentSpirv = kGlowFragSpv, .layout = glowLayout_, .target = {.color = kGlowFormat}, .shaderVariant = 0};
        made.bright = createGraphicsPipeline(device, step);
        step.shaderVariant = quality.shafts > 1 ? 3 : 1;
        made.gather = createGraphicsPipeline(device, step);
    }
    made.skinned = skinned.get(), made.crafted = crafted.get();
    return made;
}

void ReliefRenderer::destroy(VkDevice device, Pipelines& p) {
    for (VkPipeline* one : {&p.pipeline, &p.model, &p.seen, &p.shade, &p.bright, &p.gather, &p.skinned, &p.crafted, &p.cascade}) vkDestroyPipeline(device, *one, nullptr);
    p = {};
}

void ReliefRenderer::install(Pipelines& made) {
    Pipelines old{pipeline_, modelPipeline_, seenPipeline_, shadePipeline_, brightPipeline_, gatherPipeline_, skinnedPipeline_, craftedPipeline_, cascadePipeline_};
    pipeline_ = made.pipeline, modelPipeline_ = made.model, seenPipeline_ = made.seen, shadePipeline_ = made.shade;
    brightPipeline_ = made.bright, gatherPipeline_ = made.gather, skinnedPipeline_ = made.skinned, craftedPipeline_ = made.crafted, cascadePipeline_ = made.cascade;
    made = old; // (for the caller to destroy)
    sampleCount_ = samplesOf(quality_);
    logInfo("Ground in depth: {} samples per pixel, shadows {}, surfaces {}{}{}{}", (int)sampleCount_,
            quality_.shadows > 0 ? std::to_string(shadowSize_) + " x " + std::to_string(shadowSize_) : "off", quality_.detail,
            quality_.occlusion ? ", occlusion" : "", quality_.bloom ? ", bloom" : "", quality_.shafts > 0 ? ", light shafts" : "");
}

PictureQuality PictureQuality::level(int level) {
    switch (std::clamp(level, 0, 3)) {
    case 0: return {.scale = 60, .samples = 2, .shadows = 1, .detail = 0, .water = 0, .clouds = 0, .plants = 0};
    case 1: return {};
    case 2: return {.shadows = 3, .detail = 2, .water = 2, .clouds = 1, .shafts = 1, .bloom = true, .occlusion = true, .plants = 2};
    default: return {.shadows = 4, .detail = 2, .water = 3, .clouds = 2, .shafts = 2, .bloom = true, .occlusion = true, .plants = 3};
    }
}

float PictureQuality::growth() const {
    constexpr float kShares[] = {0.55f, 1.0f, 1.5f, 2.1f};
    return kShares[std::clamp(plants, 0, 3)];
}

void ReliefRenderer::setQuality(const VulkanContext& ctx, const PictureQuality& quality, Pipelines& made) {
    const PictureQuality before = std::exchange(quality_, quality);
    if (!ready_ || before == quality) return;
    createShadow(ctx);
    install(made);
    for (Target& t : targets_) {
        if (before.samples != quality.samples) t.extent = {}; // (made anew by the next picture)
        dropExtras(ctx.device(), t);
        t.still = 0; // (a ground that stands still is drawn once more)
    }
}

void ReliefRenderer::uploadNoise(const VulkanContext& ctx, VkCommandBuffer cmd) {
    noiseReady_ = true;
    VkDevice device = ctx.device();
    const VkExtent3D extent{(uint32_t)kReliefNoise, (uint32_t)kReliefNoise, (uint32_t)kReliefNoise};
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = extent,
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &noise_));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, noise_, &req);
    const VkMemoryAllocateInfo mai{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &noiseMemory_));
    VK_CHECK(vkBindImageMemory(device, noise_, noiseMemory_, 0));
    const VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = noise_,
        .viewType = VK_IMAGE_VIEW_TYPE_3D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, &noiseView_));
    const auto bytes = std::as_bytes(std::span(reliefNoise()));
    noiseStaging_ = createBuffer(ctx, bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, noiseStaging_.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    std::memcpy(mapped, bytes.data(), bytes.size());
    vkUnmapMemory(device, noiseStaging_.memory);
    barrier(cmd, noise_, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy copy{.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1}, .imageExtent = extent};
    vkCmdCopyBufferToImage(cmd, noiseStaging_.buffer, noise_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    barrier(cmd, noise_, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void ReliefRenderer::setTarget(VkDevice device, const TargetFormat& target, bool srgb) {
    screenTarget_ = target;
    srgb_ = srgb;
    if (!ready_) return;
    for (VkPipeline p : {copyPipeline_, glowPipeline_}) vkDestroyPipeline(device, p, nullptr);
    glowPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kCopyVertSpv,
        .fragmentSpirv = kGlowFragSpv,
        .layout = glowLayout_,
        .target = target,
        .alphaBlend = true,
        .premultipliedAlpha = true, // (without coverage: it only adds light)
        .shaderVariant = 2,
    });
    copyPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kCopyVertSpv,
        .fragmentSpirv = kCopyFragSpv,
        .layout = copyLayout_,
        .target = target,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
}

void ReliefRenderer::destroy(VkDevice device) {
    if (!ready_) return;
    meshes_.clear();
    arena_.destroy(device);
    for (auto& [id, picture] : images_) ModelRenderer::destroyTexture(device, picture.texture);
    images_.clear();
    for (auto& [at, buffer] : staged_) destroyBuffer(device, buffer);
    staged_.clear();
    for (DynamicBuffer& b : blocks_) b.destroy(device);
    blocks_.clear();
    for (Target& t : targets_) {
        t.samples.destroy(device);
        t.depth.destroy(device);
        t.depthOne.destroy(device);
        t.picture.destroy(device);
        t.old.destroy(device);
        dropExtras(device, t);
        t = {};
    }
    shadowSize_ = 0;
    shadow_.destroy(device);
    vkDestroyImageView(device, noiseView_, nullptr);
    vkDestroyImage(device, noise_, nullptr);
    vkFreeMemory(device, noiseMemory_, nullptr);
    destroyBuffer(device, noiseStaging_);
    noise_ = VK_NULL_HANDLE, noiseView_ = VK_NULL_HANDLE, noiseMemory_ = VK_NULL_HANDLE;
    noiseReady_ = false;
    for (VkPipeline* p : {&pipeline_, &skinnedPipeline_, &craftedPipeline_, &shadowPipeline_, &copyPipeline_, &modelPipeline_, &seenPipeline_, &shadePipeline_, &brightPipeline_, &gatherPipeline_, &cascadePipeline_, &glowPipeline_}) {
        vkDestroyPipeline(device, *p, nullptr);
        *p = VK_NULL_HANDLE;
    }
    for (VkPipelineLayout l : {layout_, copyLayout_, glowLayout_}) vkDestroyPipelineLayout(device, l, nullptr);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    for (VkDescriptorSetLayout l : {setLayout_, copySetLayout_, pictureSetLayout_}) vkDestroyDescriptorSetLayout(device, l, nullptr);
    for (VkSampler s : {shadowSampler_, copySampler_, noiseSampler_, pictureSampler_}) vkDestroySampler(device, s, nullptr);
    ready_ = false;
}

void ReliefRenderer::resize(const VulkanContext& ctx, Target& t, VkExtent2D extent) {
    if (t.extent.width == extent.width && t.extent.height == extent.height && !t.anew) return;
    VkDevice device = ctx.device();
    t.anew = false;
    if (t.extent.width) VK_CHECK(vkDeviceWaitIdle(device)); // (another size of the window: frames in flight still read it)
    t.samples.destroy(device);
    t.depth.destroy(device);
    t.depthOne.destroy(device);
    t.picture.destroy(device);
    t.old.destroy(device);
    if (&t == targets_) motionPicture_.depth = VK_NULL_HANDLE;
    t.hasPicture = t.held = t.hasOld = false;
    if (sampleCount_ != VK_SAMPLE_COUNT_1_BIT)
        t.samples.create(ctx, kPictureFormat, extent, sampleCount_,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    const bool keeps = motion_ && &t == targets_, several = sampleCount_ != VK_SAMPLE_COUNT_1_BIT;
    t.depth.create(ctx, depthFormat_, extent, sampleCount_,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                       (VkImageUsageFlags)(keeps && !several ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT),
                   VK_IMAGE_ASPECT_DEPTH_BIT);
    if (keeps && several)
        t.depthOne.create(ctx, depthFormat_, extent, VK_SAMPLE_COUNT_1_BIT,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    t.extent = extent;
    t.still = 0;
    dropExtras(device, t);
    createPicture(ctx, t);
}

void ReliefRenderer::setMotion(bool on) {
    if (on == motion_) return;
    motion_ = on;
    targets_[0].anew = true; // (by the next picture)
}

void ReliefRenderer::createPicture(const VulkanContext& ctx, Target& t) {
    t.picture.create(ctx, kPictureFormat, t.extent, VK_SAMPLE_COUNT_1_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    showIn(ctx.device(), t.copy, pictureSampler_, t.picture.view());
}

// The picture of the ground that goes stays in `old` while the new one comes over it; its image is given back once no
// frame on its way reads it any more
void ReliefRenderer::takeOld(const VulkanContext& ctx, Target& t, const ReliefPicture& look) {
    if (t.held && !look.hold) {
        t.held = false;
        std::swap(t.picture, t.old);
        std::swap(t.copy, t.oldCopy);
        if (!t.picture.image()) createPicture(ctx, t);
        t.hasOld = true;
        t.still = 0;
    }
    if (t.hasOld && look.fade >= 1) t.hasOld = false, t.oldUsed = pictures_;
    else if (t.hasOld) t.oldUsed = pictures_;
    if (!t.hasOld && t.old.image() && pictures_ > t.oldUsed + DynamicBuffer::kMaxSlots) t.old.destroy(ctx.device());
    t.fade = t.hasOld ? look.fade : 1.0f;
}

void ReliefRenderer::dropExtras(VkDevice device, Target& t) {
    t.seen.destroy(device), t.shade.destroy(device), t.glow.destroy(device);
    for (VkImageView view : {t.brightLevel, t.brightWhole}) vkDestroyImageView(device, view, nullptr);
    vkDestroyImage(device, t.bright, nullptr);
    vkFreeMemory(device, t.brightMemory, nullptr);
    t.brightLevel = t.brightWhole = VK_NULL_HANDLE, t.bright = VK_NULL_HANDLE, t.brightMemory = VK_NULL_HANDLE;
    t.half = t.quarter = {};
    t.glowing = false;
}

void ReliefRenderer::resizeShade(const VulkanContext& ctx, Target& t) {
    if (t.half.width) return; // (another size drops it: resize)
    t.half = {(t.extent.width + 1) / 2, (t.extent.height + 1) / 2};
    t.seen.create(ctx, depthFormat_, t.half, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                  VK_IMAGE_ASPECT_DEPTH_BIT);
    t.shade.create(ctx, kShadeFormat, t.half, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT);
    showIn(ctx.device(), t.seenSet, copySampler_, t.seen.view());
}

void ReliefRenderer::resizeGlow(const VulkanContext& ctx, Target& t) {
    if (t.quarter.width) return;
    t.quarter = {std::max((t.extent.width + 3) / 4, 1u << (kGlowLevels - 1)), std::max((t.extent.height + 3) / 4, 1u << (kGlowLevels - 1))};
    VkDevice device = ctx.device();
    const VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kGlowFormat,
        .extent = {t.quarter.width, t.quarter.height, 1},
        .mipLevels = kGlowLevels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
    };
    VK_CHECK(vkCreateImage(device, &imageInfo, nullptr, &t.bright));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, t.bright, &req);
    const VkMemoryAllocateInfo mai{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &t.brightMemory));
    VK_CHECK(vkBindImageMemory(device, t.bright, t.brightMemory, 0));
    const std::pair<uint32_t, VkImageView*> views[] = {{1, &t.brightLevel}, {kGlowLevels, &t.brightWhole}};
    for (const auto& [levels, view] : views) {
        const VkImageViewCreateInfo viewInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = t.bright,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = kGlowFormat,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = levels, .layerCount = 1},
        };
        VK_CHECK(vkCreateImageView(device, &viewInfo, nullptr, view));
    }
    t.glow.create(ctx, kGlowFormat, t.quarter, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                  VK_IMAGE_ASPECT_COLOR_BIT);
    showIn(device, t.brightSet, pictureSampler_, t.brightWhole);
    showIn(device, t.glowSet, pictureSampler_, t.glow.view());
}

const ReliefRenderer::GpuMesh& ReliefRenderer::meshOf(const VulkanContext& ctx, const ReliefMesh& mesh) {
    GpuMesh& gpu = meshes_[mesh.number];
    gpu.used = pictures_;
    if (gpu.indexCount) return gpu;
    // Written straight into memory the processor sees: a crater brings a few of these (some 100 KB), without waiting for
    // the GPU
    const auto vertices = std::as_bytes(std::span(mesh.vertices)), indices = std::as_bytes(std::span(mesh.indices));
    gpu.piece = arena_.allocate(ctx, vertices.size() + indices.size());
    std::memcpy(arena_.data(gpu.piece), vertices.data(), vertices.size());
    std::memcpy(arena_.data(gpu.piece) + vertices.size(), indices.data(), indices.size());
    gpu.vertexBytes = (uint32_t)vertices.size();
    gpu.indexCount = (uint32_t)mesh.indices.size();
    return gpu;
}

// Nothing is freed here and nothing waits for the GPU: the pieces of the last ground age out like those a crater took
// (prepare), and the memory, the pictures of the models and the images drawn into stay for the next one - the title after
// a match finds them there, and nothing is allocated in its first picture
void ReliefRenderer::release() {
    for (Target& t : targets_) t.still = 0, t.drawn = t.hasPicture = t.held = t.hasOld = false;
}

void ReliefRenderer::trim(VkDevice device) {
    if (!ready_) return;
    release();
    meshes_.clear();
    arena_.destroy(device);
    std::erase_if(images_, [&](auto& entry) {
        if (!entry.first) return false; // (the white pixel)
        ModelRenderer::destroyTexture(device, entry.second.texture);
        vkFreeDescriptorSets(device, pool_, 1, &entry.second.set);
        return true;
    });
    for (auto& [at, buffer] : staged_) destroyBuffer(device, buffer);
    staged_.clear();
    for (Target& t : targets_) {
        for (AttachmentImage* image : {&t.samples, &t.depth, &t.depthOne, &t.picture, &t.old}) image->destroy(device);
        dropExtras(device, t);
        t.extent = {}; // (resize makes them anew)
    }
}

const ReliefRenderer::GpuPicture& ReliefRenderer::pictureOf(const VulkanContext& ctx, VkCommandBuffer cmd, const TextureRef& image) {
    const uint64_t id = image ? image->id : 0;
    if (const auto known = images_.find(id); known != images_.end()) {
        known->second.used = pictures_;
        return known->second;
    }
    if (images_.size() >= kMaxPictures) return pictureOf(ctx, cmd, nullptr); // (the white pixel is made first)
    constexpr uint8_t kWhite[] = {255, 255, 255, 255};
    GpuPicture& made = images_[id];
    made.used = pictures_;
    staged_.emplace_back(pictures_, GpuBuffer{});
    made.texture = image ? ModelRenderer::recordTexture(ctx, cmd, image->width, image->height, image->pixels, kPictureFormat, staged_.back().second)
                         : ModelRenderer::recordTexture(ctx, cmd, 1, 1, kWhite, kPictureFormat, staged_.back().second);
    if (image) made.halfTexel[0] = 0.5f / (float)image->width, made.halfTexel[1] = 0.5f / (float)image->height;
    const VkDescriptorSetAllocateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool_,
                                           .descriptorSetCount = 1, .pSetLayouts = &pictureSetLayout_};
    VK_CHECK(vkAllocateDescriptorSets(ctx.device(), &info, &made.set));
    const VkDescriptorImageInfo shown{pictureSampler_, made.texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = made.set, .dstBinding = 0, .descriptorCount = 1,
                                     .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &shown};
    vkUpdateDescriptorSets(ctx.device(), 1, &write, 0, nullptr);
    return made;
}

bool ReliefRenderer::prepare(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, int target, const FlatLayer& layer,
                             VkExtent2D screen, float scale) {
    Target& t = targets_[target];
    t.drawn = t.glowing = false;
    if (!layer.relief || layer.quads.empty() || layer.relief->groundWidth <= 0 || (layer.relief->meshes.empty() && layer.relief->instances.empty() && layer.relief->cascades.empty()) || screen.width == 0 || screen.height == 0) return false;
    SlowPart part("drawing: making the ground in depth ready");
    if (!ready_) init(ctx);
    if (!noiseReady_) uploadNoise(ctx, cmd);
    resize(ctx, t, screen);
    part.next("drawing: new pictures of models");
    ++pictures_;
    const bool motion = motion_ && target == 0; // motion vectors are made of this picture
    if (motion) motionPicture_.same = true;     // (until it is drawn)
    const ReliefPicture& look = *layer.relief;
    const FlatQuad&      quad = layer.quads.front();
    const ReliefView view(look, quad.x * scale, quad.y * scale, quad.w * scale);
    const float ppm = view.ppm, originX = view.originX, originY = view.originY;
    const bool  turned = look.yaw != 0 || look.pitch != 0;
    // New pictures of models are copied here, before the passes; the white pixel first: it stands in where there are too many
    const VkImageView white = pictureOf(ctx, cmd, nullptr).texture.view;
    // New ones of a picture that is already shown: a few per picture (a match begins with many at once, 40 ms in one
    // picture). What has to wait is drawn a few pictures later
    size_t copied = 0; // bytes
    for (const ReliefInstance& one : layer.relief->instances)
        if (one.mesh && !one.rock && one.image && !images_.contains(one.image->id) && (!t.hasPicture || copied < kNewPictureBytes)) {
            pictureOf(ctx, cmd, one.image);
            copied += one.image->pixels.size();
        }
    if (quality_.occlusion) resizeShade(ctx, t);
    t.waterline = (originY - look.waterline * ppm) / (float)screen.height;

    part.next("drawing: new pieces of the ground in depth");
    for (const auto& mesh : look.coming) meshOf(ctx, *mesh);
    if (look.hold && t.hasPicture) {
        t.held = t.drawn = true;
        return true;
    }
    takeOld(ctx, t, look);
    part.next("drawing: the ground in depth");

    ReliefBlock block{};
    const PixelOffset offset = motion ? jitter_ : PixelOffset{};
    put(block.place, {originX + offset.x, originY + offset.y, ppm}, look.distance);
    block.eye[0] = look.eyeX, block.eye[1] = look.eyeY, block.eye[2] = (float)screen.width, block.eye[3] = (float)screen.height;
    // The light of the hour: from left to right over the sky and a good part from the front, so the face of the rock
    // has light and its ledges throw shadows
    const float day = layer.sky.daylight < 0 ? 1.0f : std::clamp(layer.sky.daylight, 0.0f, 1.0f);
    const float low = 1.0f - std::abs(2.0f * day - 1.0f); // dawn and dusk
    const float up = layer.sky.daylight < 0 ? 0.8f : std::max(layer.sky.y, 0.0f);
    const float rises = smoothstep(0.0f, 0.09f, up);
    // (sun and moon change places at the horizon: there the light comes from the middle, so no shadow jumps)
    const Vec3  sun = normalize(Vec3{(layer.sky.daylight < 0 ? -0.5f : layer.sky.x * rises) * 0.80f - 0.38f, 0.22f + 0.75f * up, 0.60f});
    auto blend = [](const Vec3& a, const Vec3& b, float k) { return a * (1 - k) + b * k; };
    put(block.sunDirection, sun, day);
    Vec3 beam = blend({0.20f, 0.36f, 0.62f}, {2.55f, 2.22f, 1.68f}, day);
    beam = blend(beam, {2.75f, 1.12f, 0.40f}, low * 0.85f) * (rises + (1 - rises) * 0.45f * low); // (a low sun paints whole faces orange, its glow stays a while ...
    Vec3 above = blend({0.10f, 0.15f, 0.34f}, {0.50f, 0.66f, 0.86f}, day);
    above = blend(above, {0.40f, 0.36f, 0.62f}, low * 0.7f); // ... and leaves the others in violet shade)
    const Vec3 below = blend({0.05f, 0.07f, 0.16f}, {0.34f, 0.27f, 0.22f}, day);
    put(block.skyColor, above, look.time);
    put(block.groundColor, below, std::clamp(look.wind, -1.0f, 1.0f));
    put(block.rock, look.rock, look.brightness);
    put(block.rockLow, look.rockLow, look.strata);
    put(block.groove, look.groove, look.edges);
    put(block.wet, look.wet, look.open ? std::max(look.shallows, 0.01f) : 0);
    put(block.cover, look.cover, look.saturation);
    put(block.coverDry, look.coverDry, 0);
    block.heights[0] = look.lowHeight;
    block.heights[1] = std::max(look.highHeight, look.lowHeight + 0.1f);
    block.heights[2] = look.waterline;
    block.heights[3] = std::max(look.plates, 0.2f);
    const Vec3 blue = blend({0.08f, 0.11f, 0.25f}, {0.62f, 0.74f, 0.82f}, day);
    put(block.haze, look.air.x < 0 ? blue : look.air, 0.30f);

    // The part of the plane in the picture (m), and a little around it for what stands in front
    const float left = -originX / ppm, right = ((float)screen.width - originX) / ppm;
    const float top = originY / ppm, bottom = (originY - (float)screen.height) / ppm;
    int scorched = 0;
    for (const ReliefPicture::Scorch& s : look.scorched)
        if (scorched < kMaxScorched && s.x + 2 * s.radius > left && s.x - 2 * s.radius < right && s.y + 2 * s.radius > bottom && s.y - 2 * s.radius < top)
            block.scorched[scorched][0] = s.x, block.scorched[scorched][1] = s.y, block.scorched[scorched][2] = s.radius, block.scorched[scorched++][3] = s.strength;
    sortScorched(block, scorched);
    size_t shocks = 0;
    for (const ReliefPicture::Shock& s : look.shocks)
        if (shocks < ReliefPicture::kMaxShocks && s.x + s.reach > left - 2 && s.x - s.reach < right + 2 && s.y + s.reach > bottom - 2 && s.y - s.reach < top + 2) {
            put(block.shockPlace[shocks], {s.x, s.y, s.reach}, s.strength);
            put(block.shockTime[shocks++], {s.elapsed, s.speed, 0}, 0);
        }
    const int lamps = (int)std::min(layer.lights.size(), (size_t)FlatLayer::kMaxLights);
    for (int i = 0; i < lamps; ++i) {
        const FlatLight& lamp = layer.lights[(size_t)i];
        put(block.lampPlace[i], {(lamp.x * scale - originX) / ppm, (originY - lamp.y * scale) / ppm, lamp.radius * scale / ppm}, lamp.strength);
        const bool hemmed = (size_t)i < look.lampReach.size();
        put(block.lampColor[i], {lamp.color[0], lamp.color[1], lamp.color[2]}, hemmed ? 1.0f : 0.0f);
        block.lampLine[i / 4][i % 4] = packLine(lamp.halfX * scale / ppm, -lamp.halfY * scale / ppm);
        if (hemmed)
            for (int way = 0; way < ReliefPicture::kLampWays; way += 2)
                block.lampReach[i][way / 2] = packReach(look.lampReach[(size_t)i][(size_t)way], look.lampReach[(size_t)i][(size_t)way + 1]);
    }
    sortLamps(block, lamps);
    if (look.skinned) {
        put(block.indoors, look.insideLight, look.backShade);
        block.shape[2] = look.backDim;
        for (size_t i = 0; i < look.skins.size(); ++i) {
            const ReliefSkin& s = look.skins[i];
            ReliefBlock::Skin& to = block.skins[i];
            put(to.rock, s.rock, s.brightness), put(to.rockLow, s.rockLow, s.saturation), put(to.groove, s.groove, s.edges), put(to.wet, s.wet, s.roughness);
            put(to.cover, s.coverColor, s.cover), put(to.coverDry, s.coverDry, (float)s.pattern), put(to.size, {s.blockWidth, s.blockHeight, s.variety}, (float)(std::max(s.rim, -1) + 1)); // (24 bits fit exactly)
        }
    }
    // (turned, a side of the scene comes towards the eye)
    put(block.extent, {look.depth, (float)scorched, (float)lamps}, look.open ? std::clamp(look.front, 0.5f, look.distance * 0.9f) : turned ? std::max(kFront, look.distance * 0.8f) : kFront);
    put(block.turn[0], view.rows[0], look.pivotX);
    put(block.turn[1], view.rows[1], look.pivotY);
    put(block.turn[2], view.rows[2], turned ? 1.0f : 0.0f);
    put(block.eyePlace, view.eye(), 0);

    // The depth image of the sun covers what can be seen; its size goes in steps and its place in whole pixels, so
    // shadows do not crawl while the view moves
    const float back = look.depth + 1.5f;
    const Vec3  sideways = normalize(cross({0, 1, 0}, sun)), upwards = cross(sun, sideways);
    Vec3  middle{(left + right) / 2, (top + bottom) / 2, (kFront - back) / 2};
    // (turned, one looks past the edges at what lies deeper)
    const float aside = back * std::tan(std::min(std::abs(look.yaw), 1.2f)) + (right - left) * 0.5f * (1 / std::max(std::cos(look.yaw), 0.3f) - 1);
    const float above2 = back * std::tan(std::min(std::abs(look.pitch), 1.2f)) + (top - bottom) * 0.5f * (1 / std::max(std::cos(look.pitch), 0.3f) - 1);
    Vec3  half{(right - left) / 2 * (1 + back / look.distance) + 1 + aside, (top - bottom) / 2 * (1 + back / look.distance) + 1 + above2, (kFront + back) / 2};
    if (look.open) { // the box around what the window shows from the front of the scene to its back, down to the last of the shallows
        const float frontal = (look.distance - std::min(look.front, look.distance * 0.9f)) / look.distance, rear = (look.distance + back) / look.distance;
        const auto  from = [&](float at, float eye) { return std::min(eye + (at - eye) * frontal, eye + (at - eye) * rear); };
        const auto  to = [&](float at, float eye) { return std::max(eye + (at - eye) * frontal, eye + (at - eye) * rear); };
        const float low1 = from(left, look.eyeX), high1 = to(right, look.eyeX), high2 = to(top, look.eyeY);
        const float low2 = std::min(std::max(from(bottom, look.eyeY), look.waterline - look.shallows - 1), high2 - 1);
        middle = {(low1 + high1) / 2, (low2 + high2) / 2, (look.front - back) / 2};
        half = {(high1 - low1) / 2 + 1 + aside, (high2 - low2) / 2 + 1 + above2, (look.front + back) / 2};
    }
    auto reach = [&](const Vec3& axis) { return std::abs(axis.x) * half.x + std::abs(axis.y) * half.y + std::abs(axis.z) * half.z; };
    auto stepped = [](float r) { return std::exp2(std::ceil(std::log2(std::max(r, 1.0f)) * 8) / 8); };
    const float wide = stepped(reach(sideways)), high = stepped(reach(upwards)), deep = reach(sun) + 40.0f;
    const float texelX = 2 * wide / (float)shadowSize_, texelY = 2 * high / (float)shadowSize_;
    const float cx = std::floor(dot(middle, sideways) / texelX) * texelX, cy = std::floor(dot(middle, upwards) / texelY) * texelY;
    const float cz = dot(middle, sun);
    Mat4 toSun;
    std::fill(std::begin(toSun.m), std::end(toSun.m), 0.0f);
    auto row = [&](int r, const Vec3& axis, float scale, float shift) { // (column by column)
        toSun.m[r] = axis.x * scale, toSun.m[4 + r] = axis.y * scale, toSun.m[8 + r] = axis.z * scale, toSun.m[12 + r] = shift;
    };
    row(0, sideways, 1 / wide, -cx / wide);
    row(1, upwards, 1 / high, -cy / high);
    row(2, sun, -0.5f / deep, 0.5f + 0.5f * cz / deep); // 0 = towards the sun
    toSun.m[15] = 1;
    block.shadow = toSun;
    block.shape[0] = kSoftOver * 0.5f / deep, block.shape[1] = 1.15f;
    put(block.sunColor, beam, std::max(texelX, texelY));

    // A ground that stands still (nothing in it moves: a small picture of a map) keeps the picture drawn last
    uint64_t still = 0;
    if (look.instances.empty() && look.cascades.empty()) {
        still = 1469598103934665603ull;
        const auto mix = [&](uint64_t value) { still = (still ^ value) * 1099511628211ull, still ^= still >> 29; };
        for (const std::byte b : std::as_bytes(std::span(&block, 1))) mix((uint64_t)b);
        for (const auto& mesh : look.meshes) mix(mesh->number);
        still |= 1;
        if (still == t.still) {
            for (const auto& mesh : look.meshes) // (they stay: the next change draws them again)
                if (const auto held = meshes_.find(mesh->number); held != meshes_.end()) held->second.used = pictures_;
            t.drawn = true;
            return true;
        }
    }
    t.still = still;
    t.hasPicture = true;

    const VkBuffer blockBuffer = blocks_[(size_t)target].upload(ctx, frameSlot, std::as_bytes(std::span(&block, 1)));
    const VkDescriptorSet set = sets_[target][frameSlot];
    const VkDescriptorBufferInfo bufferInfo{blockBuffer, 0, sizeof block};
    const VkDescriptorImageInfo  shadowInfo{shadowSampler_, shadow_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo  noiseInfo{noiseSampler_, noiseView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo  shadeInfo{pictureSampler_, quality_.occlusion ? t.shade.view() : white, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo  depthsInfo{copySampler_, shadow_.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bufferInfo},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &shadowInfo},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &noiseInfo},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 3, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &shadeInfo},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 4, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &depthsInfo},
    };
    vkUpdateDescriptorSets(ctx.device(), (uint32_t)std::size(writes), writes, 0, nullptr);

    // Whether a box of the scene can be in the picture - or, for shadows, lies on the way to the sun
    auto counts = [&](const Vec3& center, const Vec3& size, bool shadows) {
        if (!shadows) { // (the farther out, the more is in the picture)
            const float wider = look.open ? 1 : 1 + std::max(size.z - center.z - back, 0.0f) / look.distance;
            return std::abs(center.x - middle.x) < half.x * wider + size.x && std::abs(center.y - middle.y) < half.y * wider + size.y;
        }
        const float x = std::abs(dot(center, sideways) - cx) - (std::abs(sideways.x) * size.x + std::abs(sideways.y) * size.y + std::abs(sideways.z) * size.z);
        const float y = std::abs(dot(center, upwards) - cy) - (std::abs(upwards.x) * size.x + std::abs(upwards.y) * size.y + std::abs(upwards.z) * size.z);
        return x <= wide && y <= high;
    };
    // shadows: seen from the sun; casters: without blades and small leaves
    auto drawMeshes = [&](bool shadows, bool casters) {
        const PieceConstants unmoved;
        vkCmdPushConstants(cmd, layout_, kBothStages, 0, sizeof unmoved, &unmoved);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
        for (const std::shared_ptr<const ReliefMesh>& mesh : look.meshes) {
            const Vec3 center = (mesh->lo + mesh->hi) * 0.5f, size = (mesh->hi - mesh->lo) * 0.5f;
            if (!counts(center, size, shadows)) continue;
            const GpuMesh& gpu = meshOf(ctx, *mesh);
            vkCmdBindVertexBuffers(cmd, 0, 1, &gpu.piece.buffer, &gpu.piece.offset);
            vkCmdBindIndexBuffer(cmd, gpu.piece.buffer, gpu.piece.offset + gpu.vertexBytes, VK_INDEX_TYPE_UINT32);
            const uint32_t first = shadows ? 0 : mesh->unseen; // (the front of a house only throws its shadow)
            if (const uint32_t count = casters ? mesh->casters : gpu.indexCount; count > first) vkCmdDrawIndexed(cmd, count - first, 1, first, 0, 0);
        }
    };
    // Models and pieces, one draw each. rock: only the pieces of the rock (they are drawn like the ground), else the others;
    // casters: all of them, without what throws no shadow
    auto drawInstances = [&](bool shadows, bool casters, bool rock) {
        const ReliefMesh* bound = nullptr;
        const GpuPicture* shown = nullptr;
        for (const ReliefInstance& one : look.instances) {
            if (!one.mesh || (!casters && one.rock != rock) || one.tint[3] <= (casters ? 0.5f : 0.0f)) continue;
            const ReliefMesh& mesh = *one.mesh;
            const uint32_t all = casters ? mesh.casters : (uint32_t)mesh.indices.size();
            if (one.first >= all) continue;
            const uint32_t count = one.count ? std::min(one.count, all - one.first) : all - one.first;
            const Vec3 at = (mesh.lo + mesh.hi) * 0.5f, size = (mesh.hi - mesh.lo) * 0.5f;
            Vec3 center, reach;
            float* const c[3] = {&center.x, &center.y, &center.z};
            float* const r[3] = {&reach.x, &reach.y, &reach.z};
            for (int k = 0; k < 3; ++k) {
                *c[k] = one.place[k][0] * at.x + one.place[k][1] * at.y + one.place[k][2] * at.z + one.place[k][3];
                *r[k] = std::abs(one.place[k][0]) * size.x + std::abs(one.place[k][1]) * size.y + std::abs(one.place[k][2]) * size.z;
            }
            if (!counts(center, reach, shadows)) continue;
            PieceConstants pc;
            std::memcpy(pc.rows, one.place, sizeof pc.rows);
            std::copy(std::begin(one.tint), std::end(one.tint), pc.tint);
            std::copy(std::begin(one.cell), std::end(one.cell), pc.cell);
            pc.more[0] = one.glow, pc.more[1] = 1;
            if (one.image && !images_.contains(one.image->id) && images_.size() < kMaxPictures) continue; // (still waiting)
            if (!casters && !rock) {
                const GpuPicture& picture = pictureOf(ctx, cmd, one.image); // (made above)
                pc.more[2] = picture.halfTexel[0], pc.more[3] = picture.halfTexel[1];
                if (&picture != shown) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1, 1, &picture.set, 0, nullptr);
                shown = &picture;
            }
            vkCmdPushConstants(cmd, layout_, kBothStages, 0, sizeof pc, &pc);
            if (&mesh != bound) {
                const GpuMesh& gpu = meshOf(ctx, mesh);
                vkCmdBindVertexBuffers(cmd, 0, 1, &gpu.piece.buffer, &gpu.piece.offset);
                vkCmdBindIndexBuffer(cmd, gpu.piece.buffer, gpu.piece.offset + gpu.vertexBytes, VK_INDEX_TYPE_UINT32);
                bound = &mesh;
            }
            vkCmdDrawIndexed(cmd, count, 1, one.first, 0, 0);
            if (!motion || shadows || casters) continue;
            MotionObject moved{.kind = mesh.number << 32 | one.first, .stride = sizeof(ReliefVertex), .first = one.first, .count = count};
            for (int k = 0; k < 3; ++k)
                for (int c = 0; c < 4; ++c) moved.place.m[c * 4 + k] = one.place[k][c];
            moved.place.m[15] = 1;
            const GpuMesh& gpu = meshOf(ctx, mesh);
            moved.vertices = moved.indices = gpu.piece.buffer;
            moved.vertexOffset = gpu.piece.offset, moved.indexOffset = gpu.piece.offset + gpu.vertexBytes;
            motionPicture_.objects.push_back(moved);
        }
    };
    auto area = [&](VkExtent2D extent) {
        const VkViewport viewport{0, 0, (float)extent.width, (float)extent.height, 0, 1};
        const VkRect2D   scissor{{0, 0}, extent};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    };

    barrier(cmd, shadow_.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, kDepthStages, kDepthAccess);
    const VkRenderingAttachmentInfo shadowDepth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = shadow_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 1.0f}},
    };
    const VkRenderingInfo shadowPass{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = {shadowSize_, shadowSize_}},
        .layerCount = 1,
        .pDepthAttachment = &shadowDepth,
    };
    vkCmdBeginRendering(cmd, &shadowPass);
    if (quality_.shadows > 0) {
        area({shadowSize_, shadowSize_});
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
        drawMeshes(true, true), drawInstances(true, true, false);
    }
    vkCmdEndRendering(cmd);
    barrier(cmd, shadow_.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    const auto mark = [&](const char* name) { if (timed && target == 0) timed(cmd, name); };
    mark("sun shadows");

    if (quality_.occlusion) { // what the eye sees, small, and from it how open each place is
        barrier(cmd, t.seen.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, kDepthStages, kDepthAccess);
        VkRenderingAttachmentInfo seen = shadowDepth;
        seen.imageView = t.seen.view();
        seen.clearValue = {.depthStencil = {.depth = 0.0f}}; // (reversed: 0 = far away)
        const VkRenderingInfo seenPass{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {.extent = t.half}, .layerCount = 1, .pDepthAttachment = &seen};
        vkCmdBeginRendering(cmd, &seenPass);
        area(t.half);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, seenPipeline_);
        drawMeshes(false, true), drawInstances(false, true, false);
        vkCmdEndRendering(cmd);
        barrier(cmd, t.seen.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        beginImage(cmd, t.shade.image(), t.shade.view(), t.half);
        area(t.half);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadePipeline_);
        const VkDescriptorSet both[] = {set, t.seenSet};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 2, both, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        endImage(cmd, t.shade.image());
        mark("joints");
    }

    const bool several = sampleCount_ != VK_SAMPLE_COUNT_1_BIT;
    const VkPipelineStageFlags2 color = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    for (VkImage image : {t.picture.image(), t.samples.image()})
        if (image)
            barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | color, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, color, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier(cmd, t.depth.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            kDepthStages | (motion ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE), VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, kDepthStages, kDepthAccess);
    const VkRenderingAttachmentInfo picture{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = several ? t.samples.view() : t.picture.view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .resolveMode = several ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
        .resolveImageView = several ? t.picture.view() : VK_NULL_HANDLE,
        .resolveImageLayout = several ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = several ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE,
    };
    const AttachmentImage& kept = several ? t.depthOne : t.depth; // (with motion vectors)
    if (motion) {
        motionPicture_.depth = kept.view();
        motionPicture_.extent = screen;
        motionPicture_.viewProj = view.viewProj((float)screen.width, (float)screen.height, block.extent[3]);
        motionPicture_.farStands = true;
        motionPicture_.same = false;
        motionPicture_.objects.clear();
        if (several)
            barrier(cmd, kept.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    kDepthStages | color, kDepthAccess | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT); // (resolves run in the stage of the colors)
    }
    const bool resolves = motion && several;
    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = t.depth.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .resolveMode = resolves ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT : VK_RESOLVE_MODE_NONE,
        .resolveImageView = resolves ? kept.view() : VK_NULL_HANDLE,
        .resolveImageLayout = resolves ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = motion && !several ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // (reversed: 0 = far away)
    };
    const VkRenderingInfo pass{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.extent = screen},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &picture,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &pass);
    area(screen);
    const bool crafted = look.skinned && std::ranges::any_of(look.skins, [](const ReliefSkin& s) { return s.pattern >= ReliefSkin::Cardboard; });
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, crafted ? craftedPipeline_ : look.skinned ? skinnedPipeline_ : pipeline_);
    drawMeshes(false, false);
    if (!look.instances.empty()) {
        drawInstances(false, false, true);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, modelPipeline_);
        drawInstances(false, false, false);
    }
    if (!look.cascades.empty()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cascadePipeline_);
        drawCascades(cmd, layout_, look.cascades);
    }
    vkCmdEndRendering(cmd);
    barrier(cmd, t.picture.image(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            color, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    if (motion)
        barrier(cmd, kept.image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, MotionVectors::kDepthLayout,
                kDepthStages | color, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | kDepthStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
    mark("ground in depth");
    t.drawn = true;

    // What no picture has shown for a while (a crater took its place, another map): no frame in flight reads it any more
    std::erase_if(meshes_, [&](auto& entry) {
        if (entry.second.used + kKeep * kMaxTargets >= pictures_) return false;
        const bool shown = std::ranges::any_of(look.meshes, [&](const auto& m) { return m->number == entry.first; }) ||
                           std::ranges::any_of(look.instances, [&](const ReliefInstance& i) { return i.ground && i.mesh->number == entry.first; });
        if (shown) return false; // (only out of the view: it stays)
        arena_.free(entry.second.piece);
        return true;
    });
    std::erase_if(staged_, [&](auto& entry) {
        if (entry.first + kKeep * kMaxTargets >= pictures_) return false;
        destroyBuffer(ctx.device(), entry.second);
        return true;
    });
    std::erase_if(images_, [&](auto& entry) { // (a picture stays longer: the same one often comes back)
        if (!entry.first || entry.second.used + 3000 >= pictures_) return false;
        ModelRenderer::destroyTexture(ctx.device(), entry.second.texture);
        vkFreeDescriptorSets(ctx.device(), pool_, 1, &entry.second.set);
        return true;
    });
    return true;
}

void ReliefRenderer::draw(VkCommandBuffer cmd, VkExtent2D screen, int target) {
    const Target& t = targets_[target];
    if (!t.drawn) return;
    const bool scaled = t.extent.width != screen.width || t.extent.height != screen.height;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copyPipeline_);
    const auto lay = [&](VkDescriptorSet picture, float share) {
        const CopyConstants pc{srgb_ ? 1.0f : 0.0f, scaled ? 1.0f : 0.0f, {(float)screen.width, (float)screen.height}, 1 - share};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copyLayout_, 0, 1, &picture, 0, nullptr);
        vkCmdPushConstants(cmd, copyLayout_, kBothStages, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    };
    // First the new one appears over the old one, which is still all there, then the old one goes behind it: where both
    // have rock, sky and sea never shine through
    if (t.fade < 1) lay(t.oldCopy, std::min(1.0f, 2 - 2 * t.fade));
    lay(t.copy, std::min(1.0f, 2 * t.fade));
}

void ReliefRenderer::prepareGlow(const VulkanContext& ctx, VkCommandBuffer cmd, int target, const Shine& shine) {
    Target& t = targets_[target];
    t.glowing = false;
    if (!t.drawn || !brightPipeline_) return;
    resizeGlow(ctx, t);
    GlowConstants pc{};
    pc.light[0] = shine.x, pc.light[1] = shine.y, pc.light[2] = shine.size, pc.light[3] = quality_.shafts > 0 ? shine.strength : 0.0f;
    std::copy(std::begin(shine.color), std::end(shine.color), pc.color);
    pc.color[3] = shine.time;
    // By night every lamp glows, by day only what is brighter than sunlit stone
    pc.bloom = quality_.bloom ? 0.42f - 0.14f * shine.daylight : 0.0f;
    pc.threshold = 0.34f + 0.42f * shine.daylight;
    pc.aspect = (float)t.extent.width / (float)t.extent.height;
    pc.waterline = t.waterline;
    const auto step = [&](VkPipeline pipeline, VkDescriptorSet from) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glowLayout_, 0, 1, &from, 0, nullptr);
        vkCmdPushConstants(cmd, glowLayout_, kBothStages, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    };
    beginImage(cmd, t.bright, t.brightLevel, t.quarter);
    step(brightPipeline_, t.copy);
    // Each level from the one before
    const auto turn = [&](uint32_t level, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                          VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
        barrier(cmd, t.bright, VK_IMAGE_ASPECT_COLOR_BIT, from, to, srcStage, srcAccess, dstStage, dstAccess, level);
    };
    constexpr VkPipelineStageFlags2 kBlit = VK_PIPELINE_STAGE_2_BLIT_BIT, kColor = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    turn(0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kColor, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, kBlit,
         VK_ACCESS_2_TRANSFER_READ_BIT);
    VkOffset3D size{(int32_t)t.quarter.width, (int32_t)t.quarter.height, 1};
    for (uint32_t level = 1; level < kGlowLevels; ++level) {
        // (the frame before may still read this level)
        turn(level, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kColor | kBlit | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, kBlit,
             VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkOffset3D half{std::max(size.x / 2, 1), std::max(size.y / 2, 1), 1};
        const VkImageBlit region{
            .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level - 1, .layerCount = 1},
            .srcOffsets = {{0, 0, 0}, size},
            .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level, .layerCount = 1},
            .dstOffsets = {{0, 0, 0}, half},
        };
        vkCmdBlitImage(cmd, t.bright, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.bright, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        turn(level, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kBlit, VK_ACCESS_2_TRANSFER_WRITE_BIT, kBlit,
             VK_ACCESS_2_TRANSFER_READ_BIT);
        size = half;
    }
    for (uint32_t level = 0; level < kGlowLevels; ++level)
        turn(level, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kBlit, VK_ACCESS_2_TRANSFER_READ_BIT,
             VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    beginImage(cmd, t.glow.image(), t.glow.view(), t.quarter);
    step(gatherPipeline_, t.brightSet);
    barrier(cmd, t.glow.image(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            kColor, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    t.glowing = true;
    if (timed && target == 0) timed(cmd, "glow");
}

void ReliefRenderer::drawGlow(VkCommandBuffer cmd, VkExtent2D screen, int target) {
    const Target& t = targets_[target];
    if (!t.glowing) return;
    GlowConstants pc{};
    pc.light[0] = 1 / (float)screen.width, pc.light[1] = 1 / (float)screen.height;
    pc.srgbTarget = srgb_ ? 1.0f : 0.0f;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glowPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glowLayout_, 0, 1, &t.glowSet, 0, nullptr);
    vkCmdPushConstants(cmd, glowLayout_, kBothStages, 0, sizeof pc, &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}
