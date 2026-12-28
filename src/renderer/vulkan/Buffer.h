#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <map>
#include <span>
#include <vector>

class VulkanContext;

struct GpuBuffer {
    VkBuffer       buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize   size = 0;
};

GpuBuffer createBuffer(const VulkanContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags memoryProperties,
                       VkMemoryPropertyFlags preferredProperties = 0);

// Create a buffer in fast GPU memory and upload the data via a staging buffer
GpuBuffer createDeviceLocalBuffer(const VulkanContext& ctx, VkBufferUsageFlags usage, std::span<const std::byte> data);

// New data for a part of a buffer made by createDeviceLocalBuffer (TerrainRenderer::update collects these and copies
// them at the start of a frame)
struct BufferUpdate {
    const GpuBuffer*           target = nullptr;
    VkDeviceSize               offset = 0; // bytes into the target
    std::span<const std::byte> data;
};

void destroyBuffer(VkDevice device, GpuBuffer& buffer);

// Many small pieces of data that come and go while the game runs (the pieces of a ground in depth), in a few large buffers
// the processor writes straight into. A buffer of its own for each would mean an allocation of device memory per piece,
// and allocating or freeing that can take tens of milliseconds - long enough to hold up a picture. The buffers are kept
// once made; only destroy() gives them back.
class BufferArena {
public:
    struct Piece {
        VkBuffer     buffer = VK_NULL_HANDLE; // shared with other pieces: this one begins at `offset`
        VkDeviceSize offset = 0, size = 0;    // bytes
        uint32_t     block = 0;               // (which of the large buffers, for free())
    };
    void  init(VkBufferUsageFlags usage) { usage_ = usage; }
    Piece allocate(const VulkanContext& ctx, VkDeviceSize size);
    std::byte* data(const Piece& piece) const { return blocks_[piece.block].mapped + piece.offset; }
    // Only when the GPU reads the piece no more
    void free(const Piece& piece);
    void destroy(VkDevice device);

private:
    struct Block {
        GpuBuffer  buffer;
        std::byte* mapped = nullptr;
        std::map<VkDeviceSize, VkDeviceSize> holes; // offset -> size, never two side by side
    };
    static constexpr VkDeviceSize kBlock = 32 * 1024 * 1024, kAlign = 16;
    std::vector<Block> blocks_;
    VkBufferUsageFlags usage_ = 0;
};
