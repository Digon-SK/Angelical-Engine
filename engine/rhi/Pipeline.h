#pragma once
#include "Vk.h"
#include "core/Types.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace hz {
class Device;

VkShaderModule loadShaderModule(Device& device, const std::string& path);

// ---------------------------------------------------------------------------
// Cache de render passes: una sola pasada, 0-1 color + 0-1 profundidad.
// Las transiciones de layout se hacen con initial/finalLayout del render pass.
// ---------------------------------------------------------------------------
struct RenderPassKey {
    VkFormat color = VK_FORMAT_UNDEFINED;
    VkFormat depth = VK_FORMAT_UNDEFINED;
    VkAttachmentLoadOp colorLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    VkAttachmentLoadOp depthLoad = VK_ATTACHMENT_LOAD_OP_CLEAR;
    VkImageLayout colorFinal = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkImageLayout depthFinal = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    bool operator==(const RenderPassKey&) const = default;
};
struct RenderPassKeyHash {
    size_t operator()(const RenderPassKey& k) const {
        return (size_t(k.color) * 73856093) ^ (size_t(k.depth) * 19349663) ^ (size_t(k.colorLoad) << 1) ^
               (size_t(k.depthLoad) << 3) ^ (size_t(k.colorFinal) << 7) ^ (size_t(k.depthFinal) << 13);
    }
};

class RenderPassCache {
public:
    void init(Device& device) { m_device = &device; }
    void destroy();
    VkRenderPass get(const RenderPassKey& key);

private:
    Device* m_device = nullptr;
    std::unordered_map<RenderPassKey, VkRenderPass, RenderPassKeyHash> m_cache;
};

// Premultiplied: rgb ya multiplicado por alfa (src*1 + dst*(1-a)); deja sumar luz encima de una base translucida
enum class BlendMode { None, Alpha, Additive, Premultiplied };

struct GraphicsPipelineDesc {
    VkShaderModule vertex = VK_NULL_HANDLE;
    VkShaderModule fragment = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkCullModeFlags cull = VK_CULL_MODE_BACK_BIT;
    VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPolygonMode polygon = VK_POLYGON_MODE_FILL;
    bool depthTest = true;
    bool depthWrite = true;
    VkCompareOp depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;  // Z invertida
    bool depthClamp = false;
    bool depthBias = false;
    BlendMode blend = BlendMode::None;
    bool hasColor = true;
    // Constantes de especializacion (id -> valor u32)
    std::vector<std::pair<u32, u32>> specialization;
};

VkPipeline createGraphicsPipeline(Device& device, const GraphicsPipelineDesc& desc, VkPipelineCache cache = VK_NULL_HANDLE);

VkPipelineLayout createPipelineLayout(Device& device, const std::vector<VkDescriptorSetLayout>& sets, u32 pushConstantBytes,
                                      VkShaderStageFlags pushStages = VK_SHADER_STAGE_ALL_GRAPHICS);

VkSampler createSampler(Device& device, VkFilter filter, VkSamplerAddressMode address, float anisotropy = 1.0f,
                        bool compare = false, VkCompareOp compareOp = VK_COMPARE_OP_LESS_OR_EQUAL);

// ---------------------------------------------------------------------------
// Descriptores: builder de layouts y pool simple
// ---------------------------------------------------------------------------
struct DescriptorLayoutBuilder {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    DescriptorLayoutBuilder& add(u32 binding, VkDescriptorType type, VkShaderStageFlags stages, u32 count = 1) {
        bindings.push_back({binding, type, count, stages, nullptr});
        return *this;
    }
    VkDescriptorSetLayout build(Device& device);
};

class DescriptorPool {
public:
    void init(Device& device, u32 maxSets);
    void destroy();
    void reset();
    VkDescriptorSet allocate(VkDescriptorSetLayout layout);

private:
    Device* m_device = nullptr;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
};

struct DescriptorWriter {
    std::vector<VkDescriptorImageInfo> images;
    std::vector<VkDescriptorBufferInfo> buffers;
    struct Pending {
        VkWriteDescriptorSet write;
        i32 imageIndex = -1, bufferIndex = -1;
    };
    std::vector<Pending> writes;

    DescriptorWriter& image(u32 binding, VkImageView view, VkSampler sampler,
                            VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VkDescriptorType type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    DescriptorWriter& buffer(u32 binding, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize range, VkDescriptorType type);
    void update(Device& device, VkDescriptorSet set);
};
} // namespace hz
