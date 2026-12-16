#include "Pipeline.h"
#include "Device.h"
#include <algorithm>
#include <fstream>

namespace hz {

VkShaderModule loadShaderModule(Device& device, const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) HZ_FATAL("No se pudo abrir el shader '%s'", path.c_str());
    size_t size = size_t(f.tellg());
    std::vector<u32> code((size + 3) / 4);
    f.seekg(0);
    f.read(reinterpret_cast<char*>(code.data()), std::streamsize(size));
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = size;
    ci.pCode = code.data();
    VkShaderModule m;
    VK_CHECK(vkCreateShaderModule(device.handle(), &ci, nullptr, &m));
    return m;
}

VkRenderPass RenderPassCache::get(const RenderPassKey& key) {
    auto it = m_cache.find(key);
    if (it != m_cache.end()) return it->second;

    VkAttachmentDescription atts[2]{};
    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    u32 count = 0;
    if (key.color != VK_FORMAT_UNDEFINED) {
        auto& a = atts[count];
        a.format = key.color;
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = key.colorLoad;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = key.colorLoad == VK_ATTACHMENT_LOAD_OP_LOAD ? key.colorFinal : VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = key.colorFinal;
        colorRef.attachment = count++;
    }
    if (key.depth != VK_FORMAT_UNDEFINED) {
        auto& a = atts[count];
        a.format = key.depth;
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = key.depthLoad;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = key.depthLoad == VK_ATTACHMENT_LOAD_OP_LOAD ? key.depthFinal : VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = key.depthFinal;
        depthRef.attachment = count++;
    }
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = key.color != VK_FORMAT_UNDEFINED ? 1 : 0;
    sub.pColorAttachments = sub.colorAttachmentCount ? &colorRef : nullptr;
    sub.pDepthStencilAttachment = key.depth != VK_FORMAT_UNDEFINED ? &depthRef : nullptr;

    // Dependencias externas: escribir tras lecturas previas y leer en shaders despues.
    const VkPipelineStageFlags attachStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                              VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                              VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = attachStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = attachStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_SHADER_READ_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = attachStages;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | attachStages;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;

    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = count;
    ci.pAttachments = atts;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    ci.dependencyCount = 2;
    ci.pDependencies = deps;
    VkRenderPass rp;
    VK_CHECK(vkCreateRenderPass(m_device->handle(), &ci, nullptr, &rp));
    m_cache[key] = rp;
    return rp;
}

void RenderPassCache::destroy() {
    for (auto& [k, rp] : m_cache) vkDestroyRenderPass(m_device->handle(), rp, nullptr);
    m_cache.clear();
}

VkPipeline createGraphicsPipeline(Device& device, const GraphicsPipelineDesc& d, VkPipelineCache cache) {
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<VkSpecializationMapEntry> specEntries;
    std::vector<u32> specData;
    for (u32 i = 0; i < d.specialization.size(); ++i) {
        specEntries.push_back({d.specialization[i].first, i * 4u, 4});
        specData.push_back(d.specialization[i].second);
    }
    VkSpecializationInfo spec{u32(specEntries.size()), specEntries.data(), specData.size() * 4, specData.data()};
    auto addStage = [&](VkShaderStageFlagBits stage, VkShaderModule m) {
        if (!m) return;
        VkPipelineShaderStageCreateInfo s{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        s.stage = stage;
        s.module = m;
        s.pName = "main";
        s.pSpecializationInfo = specEntries.empty() ? nullptr : &spec;
        stages.push_back(s);
    };
    addStage(VK_SHADER_STAGE_VERTEX_BIT, d.vertex);
    addStage(VK_SHADER_STAGE_FRAGMENT_BIT, d.fragment);

    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = u32(d.bindings.size());
    vi.pVertexBindingDescriptions = d.bindings.data();
    vi.vertexAttributeDescriptionCount = u32(d.attributes.size());
    vi.pVertexAttributeDescriptions = d.attributes.data();

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = d.topology;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = d.polygon;
    rs.cullMode = d.cull;
    rs.frontFace = d.frontFace;
    rs.lineWidth = 1.0f;
    rs.depthClampEnable = d.depthClamp ? VK_TRUE : VK_FALSE;
    rs.depthBiasEnable = d.depthBias ? VK_TRUE : VK_FALSE;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = d.depthTest;
    ds.depthWriteEnable = d.depthWrite;
    ds.depthCompareOp = d.depthCompare;

    VkPipelineColorBlendAttachmentState att{};
    att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (d.blend == BlendMode::Alpha) {
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.colorBlendOp = VK_BLEND_OP_ADD;
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (d.blend == BlendMode::Premultiplied) {
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.colorBlendOp = VK_BLEND_OP_ADD;
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (d.blend == BlendMode::Additive) {
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.colorBlendOp = VK_BLEND_OP_ADD;
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = d.hasColor ? 1 : 0;
    cb.pAttachments = &att;

    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = d.depthBias ? 3 : 2;
    dy.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.stageCount = u32(stages.size());
    ci.pStages = stages.data();
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = d.layout;
    ci.renderPass = d.renderPass;
    VkPipeline p;
    VK_CHECK(vkCreateGraphicsPipelines(device.handle(), cache, 1, &ci, nullptr, &p));
    return p;
}

VkPipelineLayout createPipelineLayout(Device& device, const std::vector<VkDescriptorSetLayout>& sets, u32 pushBytes,
                                      VkShaderStageFlags pushStages) {
    VkPushConstantRange range{pushStages, 0, pushBytes};
    VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    ci.setLayoutCount = u32(sets.size());
    ci.pSetLayouts = sets.data();
    ci.pushConstantRangeCount = pushBytes ? 1 : 0;
    ci.pPushConstantRanges = pushBytes ? &range : nullptr;
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(device.handle(), &ci, nullptr, &layout));
    return layout;
}

VkSampler createSampler(Device& device, VkFilter filter, VkSamplerAddressMode address, float anisotropy, bool compare,
                        VkCompareOp compareOp) {
    VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    ci.magFilter = filter;
    ci.minFilter = filter;
    ci.mipmapMode = filter == VK_FILTER_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = ci.addressModeV = ci.addressModeW = address;
    ci.maxLod = VK_LOD_CLAMP_NONE;
    ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    if (anisotropy > 1.0f) {  // samplerAnisotropy es obligatoria
        ci.anisotropyEnable = VK_TRUE;
        ci.maxAnisotropy = std::min(anisotropy, device.caps().maxAnisotropy);
    }
    ci.compareEnable = compare ? VK_TRUE : VK_FALSE;
    ci.compareOp = compareOp;
    VkSampler s;
    VK_CHECK(vkCreateSampler(device.handle(), &ci, nullptr, &s));
    return s;
}

VkDescriptorSetLayout DescriptorLayoutBuilder::build(Device& device) {
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.bindingCount = u32(bindings.size());
    ci.pBindings = bindings.data();
    VkDescriptorSetLayout l;
    VK_CHECK(vkCreateDescriptorSetLayout(device.handle(), &ci, nullptr, &l));
    return l;
}

void DescriptorPool::init(Device& device, u32 maxSets) {
    m_device = &device;
    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, maxSets * 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, maxSets},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, maxSets * 4},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSets * 16},  // el conjunto de la escena lleva 13
    };
    VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    ci.maxSets = maxSets;
    ci.poolSizeCount = 4;
    ci.pPoolSizes = sizes;
    VK_CHECK(vkCreateDescriptorPool(device.handle(), &ci, nullptr, &m_pool));
}
void DescriptorPool::destroy() {
    if (m_pool) vkDestroyDescriptorPool(m_device->handle(), m_pool, nullptr);
    m_pool = VK_NULL_HANDLE;
}
void DescriptorPool::reset() { vkResetDescriptorPool(m_device->handle(), m_pool, 0); }
VkDescriptorSet DescriptorPool::allocate(VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = m_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set;
    VK_CHECK(vkAllocateDescriptorSets(m_device->handle(), &ai, &set));
    return set;
}

DescriptorWriter& DescriptorWriter::image(u32 binding, VkImageView view, VkSampler sampler, VkImageLayout layout,
                                          VkDescriptorType type) {
    images.push_back({sampler, view, layout});
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = type;
    writes.push_back({w, i32(images.size() - 1), -1});
    return *this;
}
DescriptorWriter& DescriptorWriter::buffer(u32 binding, VkBuffer buf, VkDeviceSize offset, VkDeviceSize range,
                                           VkDescriptorType type) {
    buffers.push_back({buf, offset, range});
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = type;
    writes.push_back({w, -1, i32(buffers.size() - 1)});
    return *this;
}
void DescriptorWriter::update(Device& device, VkDescriptorSet set) {
    std::vector<VkWriteDescriptorSet> out;
    out.reserve(writes.size());
    for (auto& p : writes) {
        VkWriteDescriptorSet w = p.write;
        w.dstSet = set;
        if (p.imageIndex >= 0) w.pImageInfo = &images[p.imageIndex];
        if (p.bufferIndex >= 0) w.pBufferInfo = &buffers[p.bufferIndex];
        out.push_back(w);
    }
    vkUpdateDescriptorSets(device.handle(), u32(out.size()), out.data(), 0, nullptr);
}
} // namespace hz
