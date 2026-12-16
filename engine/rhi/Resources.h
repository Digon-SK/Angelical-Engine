#pragma once
#include "Vk.h"
#include "core/Types.h"

namespace hz {
class Device;

enum class MemoryUsage {
    GpuOnly,     // VRAM, sin acceso CPU
    CpuToGpu,    // memoria visible por CPU, mapeada persistentemente (uniforms, staging)
    GpuToCpu,    // lecturas de vuelta
};

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize size = 0;
    explicit operator bool() const { return buffer != VK_NULL_HANDLE; }
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;           // vista completa (todas las capas/mips)
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    u32 depth = 1;  // > 1 = imagen 3D
    u32 layers = 1;
    u32 mips = 1;
    explicit operator bool() const { return image != VK_NULL_HANDLE; }
};

struct ImageDesc {
    VkFormat format;
    u32 width, height;
    u32 layers = 1;
    u32 mips = 1;
    VkImageUsageFlags usage;
    bool arrayView = false;  // fuerza VK_IMAGE_VIEW_TYPE_2D_ARRAY
    u32 depth = 1;           // > 1: imagen 3D (una capa, sin array)
};

Buffer createBuffer(Device& device, VkDeviceSize size, VkBufferUsageFlags usage, MemoryUsage memory, const char* name = nullptr);
void destroyBuffer(Device& device, Buffer& buffer);
// Sube datos a un buffer GPU de forma sincrona (solo inicializacion)
void uploadBufferImmediate(Device& device, Buffer& dst, const void* data, VkDeviceSize size, VkDeviceSize offset = 0);

Image createImage(Device& device, const ImageDesc& desc, const char* name = nullptr);
void destroyImage(Device& device, Image& image);
VkImageView createImageView(Device& device, const Image& image, u32 baseLayer, u32 layerCount, u32 baseMip, u32 mipCount);

bool isDepthFormat(VkFormat format);

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout,
                  VkImageLayout newLayout, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                  VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage, u32 mipCount = VK_REMAINING_MIP_LEVELS,
                  u32 layerCount = VK_REMAINING_ARRAY_LAYERS);
} // namespace hz
