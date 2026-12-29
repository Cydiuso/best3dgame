#include "renderer/lighting/ShadowScene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <span>

#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {

constexpr VkBufferUsageFlags kBuildInput = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                           VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
constexpr VkMemoryPropertyFlags kHostVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

VkDeviceAddress bufferAddress(VkDevice device, const GpuBuffer& b) {
    const VkBufferDeviceAddressInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b.buffer};
    return vkGetBufferDeviceAddress(device, &info);
}

// stride: distance of the vertices in bytes (the position always comes first: Vertex or ModelVertex)
VkAccelerationStructureGeometryKHR triangles(VkDeviceAddress vertices, uint32_t vertexCount, VkDeviceAddress indices,
                                             bool opaque, VkDeviceSize stride = sizeof(Vertex)) {
    return {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
        .geometry = {.triangles = {
                         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                         .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                         .vertexData = {.deviceAddress = vertices},
                         .vertexStride = stride,
                         .maxVertex = vertexCount > 0 ? vertexCount - 1 : 0,
                         .indexType = VK_INDEX_TYPE_UINT32,
                         .indexData = {.deviceAddress = indices},
                     }},
        // Leaves are not opaque: the shader decides per hit (leaf or gap)
        .flags = (VkGeometryFlagsKHR)(opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR),
    };
}

// Dependency: building the acceleration structure -> reading (in the next build or in the fragment shader)
void accelBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 dstStage) {
    const VkMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        .srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
        .dstStageMask = dstStage,
        .dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR,
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dep);
}

// Buffer visible to the CPU that grows (doubling) when needed
void ensureHostBuffer(const VulkanContext& ctx, GpuBuffer& b, void*& mapped, VkDeviceSize size, VkBufferUsageFlags usage) {
    if (b.size >= size) return;
    VkDevice device = ctx.device();
    if (b.buffer) {
        vkUnmapMemory(device, b.memory);
        destroyBuffer(device, b);
    }
    VkDeviceSize capacity = 64 * 1024;
    while (capacity < size) capacity *= 2;
    b = createBuffer(ctx, capacity, usage, kHostVisible);
    VK_CHECK(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
}

void ensureDeviceBuffer(const VulkanContext& ctx, GpuBuffer& b, VkDeviceSize size, VkBufferUsageFlags usage) {
    if (b.size >= size) return;
    destroyBuffer(ctx.device(), b);
    VkDeviceSize capacity = 64 * 1024;
    while (capacity < size) capacity *= 2;
    b = createBuffer(ctx, capacity, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
}

constexpr VkBufferUsageFlags kScratchUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

} // namespace

void ShadowScene::init(const VulkanContext& ctx) {
    VkDevice device = ctx.device();
    createAs_ = (PFN_vkCreateAccelerationStructureKHR)vkGetDeviceProcAddr(device, "vkCreateAccelerationStructureKHR");
    destroyAs_ = (PFN_vkDestroyAccelerationStructureKHR)vkGetDeviceProcAddr(device, "vkDestroyAccelerationStructureKHR");
    buildSizes_ = (PFN_vkGetAccelerationStructureBuildSizesKHR)vkGetDeviceProcAddr(device, "vkGetAccelerationStructureBuildSizesKHR");
    cmdBuild_ = (PFN_vkCmdBuildAccelerationStructuresKHR)vkGetDeviceProcAddr(device, "vkCmdBuildAccelerationStructuresKHR");
    asAddress_ = (PFN_vkGetAccelerationStructureDeviceAddressKHR)vkGetDeviceProcAddr(device, "vkGetAccelerationStructureDeviceAddressKHR");
    if (!createAs_ || !destroyAs_ || !buildSizes_ || !cmdBuild_ || !asAddress_)
        fatal("Could not load the ray-tracing functions.");

    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 props{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &asProps};
    vkGetPhysicalDeviceProperties2(ctx.physicalDevice(), &props);
    scratchAlignment_ = std::max<VkDeviceSize>(asProps.minAccelerationStructureScratchOffsetAlignment, 1);

    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)std::size(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_));

    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, kSlots},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * kSlots},
    };
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSlots,
        .poolSizeCount = (uint32_t)std::size(sizes),
        .pPoolSizes = sizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_));
    for (Slot& s : slots_) {
        const VkDescriptorSetAllocateInfo alloc{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &setLayout_,
        };
        VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &s.set));
    }
    dummy_ = createBuffer(ctx, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
}

void ShadowScene::destroy(VkDevice device) {
    if (!setLayout_) return;
    for (Slot& s : slots_) {
        destroyAccelStruct(device, s.tlas);
        destroyAccelStruct(device, s.dynamicBlas);
        for (GpuBuffer* b : {&s.instances, &s.dynamicVertices, &s.dynamicIndices, &s.surfaceVertices, &s.surfaceIndices})
            if (b->buffer) vkUnmapMemory(device, b->memory);
        destroyBuffer(device, s.instances);
        destroyBuffer(device, s.dynamicVertices);
        destroyBuffer(device, s.dynamicIndices);
        destroyBuffer(device, s.surfaceVertices);
        destroyBuffer(device, s.surfaceIndices);
        destroyBuffer(device, s.tlasScratch);
        destroyBuffer(device, s.dynamicScratch);
        s = Slot{};
    }
    destroyAccelStruct(device, terrainBlas_);
    destroyBuffer(device, terrainVertices_);
    destroyBuffer(device, terrainIndices_);
    for (AccelStruct& as : treeBlas_) destroyAccelStruct(device, as);
    for (AccelStruct& as : stumpBlas_) destroyAccelStruct(device, as);
    for (AccelStruct& as : trunkBlas_) destroyAccelStruct(device, as);
    treeBlas_.clear();
    stumpBlas_.clear();
    trunkBlas_.clear();
    destroyBuffer(device, treeVertices_);
    destroyBuffer(device, treeIndices_);
    destroyModels(device);
    destroyBuffer(device, dummy_);
    vkDestroyDescriptorPool(device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
}

ShadowScene::AccelStruct ShadowScene::createAccelStruct(const VulkanContext& ctx, VkAccelerationStructureTypeKHR type,
                                                        VkDeviceSize size) {
    AccelStruct as;
    as.capacity = size;
    as.buffer = createBuffer(ctx, size,
                             VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    const VkAccelerationStructureCreateInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
        .buffer = as.buffer.buffer,
        .size = size,
        .type = type,
    };
    VK_CHECK(createAs_(ctx.device(), &info, nullptr, &as.handle));
    const VkAccelerationStructureDeviceAddressInfoKHR addressInfo{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
        .accelerationStructure = as.handle,
    };
    as.address = asAddress_(ctx.device(), &addressInfo);
    return as;
}

void ShadowScene::destroyAccelStruct(VkDevice device, AccelStruct& as) {
    if (as.handle) destroyAs_(device, as.handle, nullptr);
    destroyBuffer(device, as.buffer);
    as = AccelStruct{};
}

VkDeviceAddress ShadowScene::scratchAddress(VkDevice device, const GpuBuffer& b) const {
    VkDeviceAddress a = bufferAddress(device, b);
    return (a + scratchAlignment_ - 1) / scratchAlignment_ * scratchAlignment_;
}

ShadowScene::AccelStruct ShadowScene::buildStaticBlas(const VulkanContext& ctx,
                                                      const std::vector<VkAccelerationStructureGeometryKHR>& geometries,
                                                      const std::vector<uint32_t>& primitiveCounts) {
    VkDevice device = ctx.device();
    VkAccelerationStructureBuildGeometryInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
        .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
        .geometryCount = (uint32_t)geometries.size(),
        .pGeometries = geometries.data(),
    };
    VkAccelerationStructureBuildSizesInfoKHR sizes{.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    buildSizes_(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, primitiveCounts.data(), &sizes);

    AccelStruct as = createAccelStruct(ctx, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sizes.accelerationStructureSize);
    GpuBuffer scratch = createBuffer(ctx, alignScratch(sizes.buildScratchSize), kScratchUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    info.dstAccelerationStructure = as.handle;
    info.scratchData.deviceAddress = scratchAddress(device, scratch);

    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
    for (uint32_t count : primitiveCounts) ranges.push_back({.primitiveCount = count});
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = ranges.data();
    ctx.immediateSubmit([&](VkCommandBuffer cmd) { cmdBuild_(cmd, 1, &info, &rangePtr); });
    destroyBuffer(device, scratch);
    return as;
}

void ShadowScene::setTerrain(const VulkanContext& ctx, const MeshData& terrain) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    destroyAccelStruct(device, terrainBlas_);
    destroyBuffer(device, terrainVertices_);
    destroyBuffer(device, terrainIndices_);
    if (terrain.indices.empty()) return;

    terrainVertices_ = createDeviceLocalBuffer(ctx, kBuildInput, std::as_bytes(std::span(terrain.vertices)));
    terrainIndices_ = createDeviceLocalBuffer(ctx, kBuildInput, std::as_bytes(std::span(terrain.indices)));
    terrainBlas_ = buildStaticBlas(ctx,
                                   {triangles(bufferAddress(device, terrainVertices_), (uint32_t)terrain.vertices.size(),
                                              bufferAddress(device, terrainIndices_), true)},
                                   {(uint32_t)terrain.triangleCount()});
}

void ShadowScene::setTrees(const VulkanContext& ctx, const TreeData& trees) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    for (AccelStruct& as : treeBlas_) destroyAccelStruct(device, as);
    for (AccelStruct& as : stumpBlas_) destroyAccelStruct(device, as);
    for (AccelStruct& as : trunkBlas_) destroyAccelStruct(device, as);
    treeBlas_.clear();
    stumpBlas_.clear();
    trunkBlas_.clear();
    cutHeights_.clear();
    leafFirstTriangle_.clear();
    destroyBuffer(device, treeVertices_);
    destroyBuffer(device, treeIndices_);
    trees_.clear();
    for (Slot& s : slots_) s.descriptorsDirty = true;
    if (trees.mesh.indices.empty()) return;

    // Also as a storage buffer: at leaf hits the shadow ray reads the card coordinates
    treeVertices_ = createDeviceLocalBuffer(ctx, kBuildInput | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                            std::as_bytes(std::span(trees.mesh.vertices)));
    treeIndices_ = createDeviceLocalBuffer(ctx, kBuildInput | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                           std::as_bytes(std::span(trees.mesh.indices)));
    const VkDeviceAddress vertices = bufferAddress(device, treeVertices_);
    const VkDeviceAddress indices = bufferAddress(device, treeIndices_);
    const uint32_t vertexCount = (uint32_t)trees.mesh.vertices.size();

    for (const TreeModelRanges& m : trees.models) {
        std::vector<VkAccelerationStructureGeometryKHR> geometries;
        std::vector<uint32_t> counts;
        const TreeMeshRange& bark = m.bark[0];
        const TreeMeshRange& leaves = m.leaves[0];
        if (bark.indexCount) {
            geometries.push_back(triangles(vertices, vertexCount, indices + bark.firstIndex * 4ull, true));
            counts.push_back(bark.indexCount / 3);
        }
        if (leaves.indexCount) {
            geometries.push_back(triangles(vertices, vertexCount, indices + leaves.firstIndex * 4ull, false));
            counts.push_back(leaves.indexCount / 3);
        }
        treeBlas_.push_back(buildStaticBlas(ctx, geometries, counts));
        leafFirstTriangle_.push_back(leaves.firstIndex / 3);

        const TreeMeshRange& stump = m.stump[0];
        stumpBlas_.push_back(stump.indexCount ? buildStaticBlas(ctx, {triangles(vertices, vertexCount, indices + stump.firstIndex * 4ull, true)},
                                                                {stump.indexCount / 3})
                                              : AccelStruct{});
        // Felled, crown broken apart: only the trunk (lying free where the physics has it)
        const TreeMeshRange& trunk = m.trunk[0];
        trunkBlas_.push_back(trunk.indexCount ? buildStaticBlas(ctx, {triangles(vertices, vertexCount, indices + trunk.firstIndex * 4ull, true)},
                                                                {trunk.indexCount / 3})
                                              : AccelStruct{});
        cutHeights_.push_back(m.cutHeight);
    }
    trees_ = trees.trees;
}

void ShadowScene::destroyModels(VkDevice device) {
    for (ModelBlas& m : models_) {
        destroyAccelStruct(device, m.blas);
        destroyBuffer(device, m.vertices);
        destroyBuffer(device, m.indices);
    }
    models_.clear();
    destroyAccelStruct(device, surfaces_.blas);
    destroyBuffer(device, surfaces_.vertices);
    destroyBuffer(device, surfaces_.indices);
}

void ShadowScene::setSurfaces(const VulkanContext& ctx, const SurfaceMesh& surfaces) {
    VkDevice device = ctx.device();
    if (surfaces.empty() && !surfaces_.blas.handle) return;
    vkDeviceWaitIdle(device);
    destroyAccelStruct(device, surfaces_.blas);
    destroyBuffer(device, surfaces_.vertices);
    destroyBuffer(device, surfaces_.indices);
    if (surfaces.empty()) return;
    surfaces_.vertices = createDeviceLocalBuffer(ctx, kBuildInput, std::as_bytes(std::span(surfaces.vertices)));
    surfaces_.indices = createDeviceLocalBuffer(ctx, kBuildInput, std::as_bytes(std::span(surfaces.indices)));
    surfaces_.blas = buildStaticBlas(ctx,
                                     {triangles(bufferAddress(device, surfaces_.vertices), (uint32_t)surfaces.vertices.size(),
                                                bufferAddress(device, surfaces_.indices), true, sizeof(ModelVertex))},
                                     {(uint32_t)(surfaces.indices.size() / 3)});
}

void ShadowScene::setModels(const VulkanContext& ctx, std::span<const ModelDraw> models, size_t first) {
    VkDevice device = ctx.device();
    vkDeviceWaitIdle(device);
    first = std::min(first, models_.size());
    for (size_t i = first; i < models_.size(); ++i) {
        destroyAccelStruct(device, models_[i].blas);
        destroyBuffer(device, models_[i].vertices);
        destroyBuffer(device, models_[i].indices);
    }
    models_.resize(first);
    models_.resize(first + models.size());
    for (size_t i = 0; i < models.size(); ++i) {
        const ModelData& data = *models[i].mesh;
        const uint32_t count = data.shadowIndexCount();
        if (count == 0) continue;
        ModelBlas& m = models_[first + i];
        // Upload the vertices including color etc.: the BLAS only reads the position at the front (stride =
        // sizeof(ModelVertex))
        m.vertices = createDeviceLocalBuffer(ctx, kBuildInput, std::as_bytes(std::span(data.vertices)));
        m.indices = createDeviceLocalBuffer(ctx, kBuildInput, std::as_bytes(std::span(data.indices).first(count)));
        m.blas = buildStaticBlas(ctx,
                                 {triangles(bufferAddress(device, m.vertices), (uint32_t)data.vertices.size(),
                                            bufferAddress(device, m.indices), true, sizeof(ModelVertex))},
                                 {count / 3});
    }
}

void ShadowScene::buildDynamicBlas(const VulkanContext& ctx, VkCommandBuffer cmd, Slot& s, const MeshData* mesh,
                                   size_t indexCount, const SurfaceMesh* surfaces) {
    VkDevice device = ctx.device();
    // Up to two geometries: the figures (Vertex) and the surfaces of the frame (ModelVertex) - their vertices differ
    // in size, the position comes first in both
    VkAccelerationStructureGeometryKHR geometries[2];
    uint32_t counts[2];
    VkAccelerationStructureBuildRangeInfoKHR ranges[2];
    uint32_t geometryCount = 0;
    if (mesh) {
        const VkDeviceSize vertexBytes = mesh->vertices.size() * sizeof(Vertex);
        const VkDeviceSize indexBytes = mesh->indices.size() * sizeof(uint32_t);
        ensureHostBuffer(ctx, s.dynamicVertices, s.verticesMapped, vertexBytes, kBuildInput);
        ensureHostBuffer(ctx, s.dynamicIndices, s.indicesMapped, indexBytes, kBuildInput);
        memcpy(s.verticesMapped, mesh->vertices.data(), (size_t)vertexBytes);
        memcpy(s.indicesMapped, mesh->indices.data(), (size_t)indexBytes);
        geometries[geometryCount] = triangles(bufferAddress(device, s.dynamicVertices), (uint32_t)mesh->vertices.size(),
                                              bufferAddress(device, s.dynamicIndices), true);
        counts[geometryCount++] = (uint32_t)(std::min(indexCount, mesh->indices.size()) / 3);
    }
    if (surfaces) {
        const VkDeviceSize vertexBytes = surfaces->vertices.size() * sizeof(ModelVertex);
        const VkDeviceSize indexBytes = surfaces->indices.size() * sizeof(uint32_t);
        ensureHostBuffer(ctx, s.surfaceVertices, s.surfaceVerticesMapped, vertexBytes, kBuildInput);
        ensureHostBuffer(ctx, s.surfaceIndices, s.surfaceIndicesMapped, indexBytes, kBuildInput);
        memcpy(s.surfaceVerticesMapped, surfaces->vertices.data(), (size_t)vertexBytes);
        memcpy(s.surfaceIndicesMapped, surfaces->indices.data(), (size_t)indexBytes);
        geometries[geometryCount] = triangles(bufferAddress(device, s.surfaceVertices), (uint32_t)surfaces->vertices.size(),
                                              bufferAddress(device, s.surfaceIndices), true, sizeof(ModelVertex));
        counts[geometryCount++] = (uint32_t)(surfaces->indices.size() / 3);
    }
    VkAccelerationStructureBuildGeometryInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
        .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR,
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
        .geometryCount = geometryCount,
        .pGeometries = geometries,
    };
    VkAccelerationStructureBuildSizesInfoKHR sizes{.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    buildSizes_(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, counts, &sizes);

    if (s.dynamicBlas.capacity < sizes.accelerationStructureSize) { // grows doubling (the slot is free)
        destroyAccelStruct(device, s.dynamicBlas);
        VkDeviceSize capacity = 256 * 1024;
        while (capacity < sizes.accelerationStructureSize) capacity *= 2;
        s.dynamicBlas = createAccelStruct(ctx, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, capacity);
    }
    ensureDeviceBuffer(ctx, s.dynamicScratch, alignScratch(sizes.buildScratchSize), kScratchUsage);

    info.dstAccelerationStructure = s.dynamicBlas.handle;
    info.scratchData.deviceAddress = scratchAddress(device, s.dynamicScratch);
    for (uint32_t g = 0; g < geometryCount; ++g) ranges[g] = {.primitiveCount = counts[g]};
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = ranges;
    cmdBuild_(cmd, 1, &info, &rangePtr);
    accelBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
}

void ShadowScene::buildTlas(const VulkanContext& ctx, VkCommandBuffer cmd, Slot& s, const Vec3& camera, bool withDynamic,
                            const TreeMotionTable& motions, std::span<const ModelInstance> models,
                            std::span<const uint32_t> onlyTrees) {
    VkDevice device = ctx.device();

    // Instances: terrain, trees (falling ones additionally with the stump), figures, placed models. The TLAS is only
    // recreated when it becomes too small – room for models in steps of 16, so not every new model does that
    const uint32_t modelRoom = ((uint32_t)models.size() + 15) / 16 * 16;
    const uint32_t capacity = 2 * (uint32_t)trees_.size() + 3 + modelRoom; // at most two per tree (stump and rest)
    ensureHostBuffer(ctx, s.instances, s.instancesMapped, capacity * sizeof(VkAccelerationStructureInstanceKHR),
                     kBuildInput);
    auto* out = static_cast<VkAccelerationStructureInstanceKHR*>(s.instancesMapped);
    uint32_t count = 0;
    const VkTransformMatrixKHR identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    auto add = [&](const VkTransformMatrixKHR& transform, uint32_t customIndex, VkDeviceAddress blas) {
        out[count++] = {
            .transform = transform,
            .instanceCustomIndex = customIndex,
            .mask = 0xFF,
            .instanceShaderBindingTableRecordOffset = 0,
            .flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR,
            .accelerationStructureReference = blas,
        };
    };
    if (terrainBlas_.handle) add(identity, 0, terrainBlas_.address);
    for (size_t i = 0; i < trees_.size(); ++i) {
        if (!onlyTrees.empty() && std::ranges::find(onlyTrees, (uint32_t)i) == onlyTrees.end()) continue;
        const TreeMotion* motion = motions.find(i);
        const TreePlacement t = placedTree(trees_[i], motion);
        const float dx = t.x - camera.x, dz = t.z - camera.z;
        if (dx * dx + dz * dz > kTreeRange * kTreeRange) continue;
        // like tree.vert: first scale, then rotate about the vertical axis, then translate
        auto placement = [&](float scale) {
            const float c = std::cos(t.rotation) * scale, sn = std::sin(t.rotation) * scale;
            return VkTransformMatrixKHR{{{c, 0, -sn, t.x}, {0, scale, 0, t.y}, {sn, 0, c, t.z}}};
        };
        if (!motion) {
            add(placement(t.scale), leafFirstTriangle_[t.model], treeBlas_[t.model].address);
            continue;
        }
        if (motion->stump && stumpBlas_[t.model].handle) add(placement(t.scale), 0, stumpBlas_[t.model].address);
        if (!motion->crown || motion->fade < 0.5f) continue;

        const float scale = t.scale * motion->grow;
        const float pivot = cutHeights_[t.model] * scale;
        // Rotate about the center of the cut face and translate (like tree.vert): R * (p - pivot) + pivot + shift
        auto turned = [&](const Quat& q, const Vec3& shift) {
            const VkTransformMatrixKHR m = placement(scale);
            const Vec3 ex = rotate(q, {1, 0, 0}), ey = rotate(q, {0, 1, 0}), ez = rotate(q, {0, 0, 1});
            const float R[3][3] = {{ex.x, ey.x, ez.x}, {ex.y, ey.y, ez.y}, {ex.z, ey.z, ez.z}};
            const float s[3] = {shift.x, shift.y, shift.z};
            VkTransformMatrixKHR out{};
            for (int r = 0; r < 3; ++r) {
                for (int col = 0; col < 3; ++col)
                    for (int j = 0; j < 3; ++j) out.matrix[r][col] += R[r][j] * m.matrix[j][col];
                out.matrix[r][3] = m.matrix[r][3] + (r == 1 ? pivot : 0.0f) - R[r][1] * pivot + s[r];
            }
            return out;
        };
        Quat crown{};
        if (motion->tilt != 0.0f) {
            const Vec3 dir{std::sin(motion->tiltYaw), 0, -std::cos(motion->tiltYaw)};
            crown = quatFromAxisAngle(Vec3{dir.z, 0, -dir.x}, motion->tilt);
        }
        if (motion->crownGone && trunkBlas_[t.model].handle) { // crown broken apart: only the trunk
            const Vec3 base{t.x, t.y + pivot, t.z};
            if (motion->freeTrunk) add(turned(motion->trunkTurn, motion->trunkBase - base), 0, trunkBlas_[t.model].address);
            else add(turned(crown, {}), 0, trunkBlas_[t.model].address);
            continue;
        }
        add(turned(crown, {}), leafFirstTriangle_[t.model], treeBlas_[t.model].address);
    }
    if (withDynamic) add(identity, 0, s.dynamicBlas.address);
    if (surfaces_.blas.handle) add(identity, 0, surfaces_.blas.address);
    for (const ModelInstance& inst : models) {
        if (inst.sky) continue;
        const size_t id = (size_t)inst.model;
        if (id >= models_.size() || !models_[id].blas.handle) continue;
        const float dx = inst.position.x - camera.x, dz = inst.position.z - camera.z;
        if (dx * dx + dz * dz > kTreeRange * kTreeRange) continue;
        // like model.vert: scale, rotate (modelRotation), then translate – the columns are the turned axes
        const Quat  q = modelRotation(inst);
        const Vec3  x = rotate(q, {inst.scale, 0, 0}), y = rotate(q, {0, inst.scale, 0}), z = rotate(q, {0, 0, inst.scale});
        add(VkTransformMatrixKHR{{{x.x, y.x, z.x, inst.position.x}, {x.y, y.y, z.y, inst.position.y}, {x.z, y.z, z.z, inst.position.z}}},
            0, models_[id].blas.address);
    }

    VkAccelerationStructureGeometryKHR geometry{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
        .geometry = {.instances = {
                         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
                         .data = {.deviceAddress = bufferAddress(device, s.instances)},
                     }},
    };
    VkAccelerationStructureBuildGeometryInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
        .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
        .geometryCount = 1,
        .pGeometries = &geometry,
    };

    // The TLAS is created for the largest possible number of instances and only recreated when needed
    if (!s.tlas.handle || s.tlasInstances < capacity) {
        VkAccelerationStructureBuildSizesInfoKHR sizes{.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        buildSizes_(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &capacity, &sizes);
        destroyAccelStruct(device, s.tlas);
        s.tlas = createAccelStruct(ctx, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, sizes.accelerationStructureSize);
        s.tlasInstances = capacity;
        destroyBuffer(device, s.tlasScratch);
        s.tlasScratch = createBuffer(ctx, alignScratch(sizes.buildScratchSize), kScratchUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        s.descriptorsDirty = true;
    }

    info.dstAccelerationStructure = s.tlas.handle;
    info.scratchData.deviceAddress = scratchAddress(device, s.tlasScratch);
    const VkAccelerationStructureBuildRangeInfoKHR range{.primitiveCount = count};
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;
    cmdBuild_(cmd, 1, &info, &rangePtr);
    accelBarrier(cmd, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
}

void ShadowScene::updateDescriptors(VkDevice device, Slot& s) {
    const VkWriteDescriptorSetAccelerationStructureKHR asWrite{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
        .accelerationStructureCount = 1,
        .pAccelerationStructures = &s.tlas.handle,
    };
    const bool haveTrees = treeVertices_.buffer != VK_NULL_HANDLE;
    const VkDescriptorBufferInfo vertices{.buffer = haveTrees ? treeVertices_.buffer : dummy_.buffer, .range = VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo indices{.buffer = haveTrees ? treeIndices_.buffer : dummy_.buffer, .range = VK_WHOLE_SIZE};
    const VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &asWrite, .dstSet = s.set, .dstBinding = 0,
         .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s.set, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &vertices},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s.set, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &indices},
    };
    vkUpdateDescriptorSets(device, (uint32_t)std::size(writes), writes, 0, nullptr);
    s.descriptorsDirty = false;
}

void ShadowScene::build(const VulkanContext& ctx, VkCommandBuffer cmd, int slot, const MeshData* dynamicObjects,
                        size_t shadowIndexCount, const TreeMotionTable& motions, std::span<const ModelInstance> models,
                        const Vec3& camera, const SurfaceMesh* movingSurfaces, std::span<const uint32_t> onlyTrees) {
    Slot& s = slots_[slot];
    if (dynamicObjects && std::min(shadowIndexCount, dynamicObjects->indices.size()) < 3) dynamicObjects = nullptr;
    if (movingSurfaces && movingSurfaces->indices.size() < 3) movingSurfaces = nullptr;
    const bool withDynamic = dynamicObjects || movingSurfaces;
    if (withDynamic) buildDynamicBlas(ctx, cmd, s, dynamicObjects, shadowIndexCount, movingSurfaces);
    buildTlas(ctx, cmd, s, camera, withDynamic, motions, models, onlyTrees);
    if (s.descriptorsDirty) updateDescriptors(ctx.device(), s);
}
