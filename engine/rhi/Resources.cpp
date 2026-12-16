#include "Resources.h"
#include "Device.h"
#include <algorithm>
#include <cstring>

namespace hz {

Buffer createBuffer(Device& device, VkDeviceSize size, VkBufferUsageFlags usage, MemoryUsage memory, const char* name) {
    Buffer b;
    b.size = size;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (memory == MemoryUsage::GpuOnly) {
        ai.flags = 0;
        ai.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    } else if (memory == MemoryUsage::CpuToGpu) {
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    } else {
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }
    VmaAllocationInfo info{};
    VK_CHECK(vmaCreateBuffer(device.allocator(), &bi, &ai, &b.buffer, &b.allocation, &info));
    b.mapped = info.pMappedData;
    if (name) device.setDebugName(u64(b.buffer), VK_OBJECT_TYPE_BUFFER, name);
    return b;
}

void destroyBuffer(Device& device, Buffer& buffer) {
    if (buffer.buffer) vmaDestroyBuffer(device.allocator(), buffer.buffer, buffer.allocation);
    buffer = {};
}

void uploadBufferImmediate(Device& device, Buffer& dst, const void* data, VkDeviceSize size, VkDeviceSize offset) {
    if (dst.mapped) {
        std::memcpy(static_cast<u8*>(dst.mapped) + offset, data, size);
        vmaFlushAllocation(device.allocator(), dst.allocation, offset, size);
        return;
    }
    Buffer staging = createBuffer(device, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu);
    std::memcpy(staging.mapped, data, size);
    vmaFlushAllocation(device.allocator(), staging.allocation, 0, size);
    device.immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy copy{0, offset, size};
        vkCmdCopyBuffer(cmd, staging.buffer, dst.buffer, 1, &copy);
    });
    destroyBuffer(device, staging);
}

bool isDepthFormat(VkFormat f) {
    return f == VK_FORMAT_D16_UNORM || f == VK_FORMAT_D32_SFLOAT || f == VK_FORMAT_X8_D24_UNORM_PACK32 ||
           f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT;
}

Image createImage(Device& device, const ImageDesc& desc, const char* name) {
    Image img;
    img.format = desc.format;
    img.extent = {desc.width, desc.height};
    img.depth = std::max(desc.depth, 1u);
    img.layers = desc.layers;
    img.mips = desc.mips;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = img.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ii.format = desc.format;
    ii.extent = {desc.width, desc.height, img.depth};
    ii.mipLevels = desc.mips;
    ii.arrayLayers = desc.layers;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = desc.usage;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (desc.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))
        ai.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    VK_CHECK(vmaCreateImage(device.allocator(), &ii, &ai, &img.image, &img.allocation, nullptr));

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img.image;
    vi.viewType = img.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D
                  : (desc.layers > 1 || desc.arrayView) ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                                        : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = desc.format;
    vi.subresourceRange = {VkImageAspectFlags(isDepthFormat(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
                           0, desc.mips, 0, desc.layers};
    VK_CHECK(vkCreateImageView(device.handle(), &vi, nullptr, &img.view));
    if (name) device.setDebugName(u64(img.image), VK_OBJECT_TYPE_IMAGE, name);
    return img;
}

VkImageView createImageView(Device& device, const Image& image, u32 baseLayer, u32 layerCount, u32 baseMip, u32 mipCount) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image.image;
    vi.viewType = layerCount > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = image.format;
    vi.subresourceRange = {VkImageAspectFlags(isDepthFormat(image.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
                           baseMip, mipCount, baseLayer, layerCount};
    VkImageView view;
    VK_CHECK(vkCreateImageView(device.handle(), &vi, nullptr, &view));
    return view;
}

void destroyImage(Device& device, Image& image) {
    if (image.view) vkDestroyImageView(device.handle(), image.view, nullptr);
    if (image.image) vmaDestroyImage(device.allocator(), image.image, image.allocation);
    image = {};
}

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout,
                  VkImageLayout newLayout, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                  VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage, u32 mipCount, u32 layerCount) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, mipCount, 0, layerCount};
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}
} // namespace hz
