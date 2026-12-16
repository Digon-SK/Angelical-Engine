#include "UiRenderer.h"
#include "MeshBuilder.h"
#include "rhi/Device.h"
#include "rhi/Pipeline.h"
#include <algorithm>
#include <cstring>

namespace hz {

namespace {
// Fuente 5x7: 7 filas de 5 bits (bit 4 = columna izquierda)
struct Glyph {
    char32_t cp;
    u8 rows[7];
};
#define G(c, a, b, d, e, f, g, h) {c, {0b##a, 0b##b, 0b##d, 0b##e, 0b##f, 0b##g, 0b##h}}
const Glyph kFont[] = {
    G(U' ', 00000, 00000, 00000, 00000, 00000, 00000, 00000),
    G(U'0', 01110, 10001, 10011, 10101, 11001, 10001, 01110),
    G(U'1', 00100, 01100, 00100, 00100, 00100, 00100, 01110),
    G(U'2', 01110, 10001, 00001, 00010, 00100, 01000, 11111),
    G(U'3', 11111, 00010, 00100, 00010, 00001, 10001, 01110),
    G(U'4', 00010, 00110, 01010, 10010, 11111, 00010, 00010),
    G(U'5', 11111, 10000, 11110, 00001, 00001, 10001, 01110),
    G(U'6', 00110, 01000, 10000, 11110, 10001, 10001, 01110),
    G(U'7', 11111, 00001, 00010, 00100, 01000, 01000, 01000),
    G(U'8', 01110, 10001, 10001, 01110, 10001, 10001, 01110),
    G(U'9', 01110, 10001, 10001, 01111, 00001, 00010, 01100),
    G(U'A', 01110, 10001, 10001, 11111, 10001, 10001, 10001),
    G(U'B', 11110, 10001, 10001, 11110, 10001, 10001, 11110),
    G(U'C', 01110, 10001, 10000, 10000, 10000, 10001, 01110),
    G(U'D', 11100, 10010, 10001, 10001, 10001, 10010, 11100),
    G(U'E', 11111, 10000, 10000, 11110, 10000, 10000, 11111),
    G(U'F', 11111, 10000, 10000, 11110, 10000, 10000, 10000),
    G(U'G', 01110, 10001, 10000, 10111, 10001, 10001, 01111),
    G(U'H', 10001, 10001, 10001, 11111, 10001, 10001, 10001),
    G(U'I', 01110, 00100, 00100, 00100, 00100, 00100, 01110),
    G(U'J', 00111, 00010, 00010, 00010, 00010, 10010, 01100),
    G(U'K', 10001, 10010, 10100, 11000, 10100, 10010, 10001),
    G(U'L', 10000, 10000, 10000, 10000, 10000, 10000, 11111),
    G(U'M', 10001, 11011, 10101, 10101, 10001, 10001, 10001),
    G(U'N', 10001, 10001, 11001, 10101, 10011, 10001, 10001),
    G(U'O', 01110, 10001, 10001, 10001, 10001, 10001, 01110),
    G(U'P', 11110, 10001, 10001, 11110, 10000, 10000, 10000),
    G(U'Q', 01110, 10001, 10001, 10001, 10101, 10010, 01101),
    G(U'R', 11110, 10001, 10001, 11110, 10100, 10010, 10001),
    G(U'S', 01111, 10000, 10000, 01110, 00001, 00001, 11110),
    G(U'T', 11111, 00100, 00100, 00100, 00100, 00100, 00100),
    G(U'U', 10001, 10001, 10001, 10001, 10001, 10001, 01110),
    G(U'V', 10001, 10001, 10001, 10001, 10001, 01010, 00100),
    G(U'W', 10001, 10001, 10001, 10101, 10101, 10101, 01010),
    G(U'X', 10001, 10001, 01010, 00100, 01010, 10001, 10001),
    G(U'Y', 10001, 10001, 10001, 01010, 00100, 00100, 00100),
    G(U'Z', 11111, 00001, 00010, 00100, 01000, 10000, 11111),
    G(U'Ñ', 01110, 00000, 10001, 11001, 10101, 10011, 10001),
    G(U'!', 00100, 00100, 00100, 00100, 00100, 00000, 00100),
    G(U'¡', 00100, 00000, 00100, 00100, 00100, 00100, 00100),
    G(U'?', 01110, 10001, 00001, 00010, 00100, 00000, 00100),
    G(U'¿', 00100, 00000, 00100, 01000, 10000, 10001, 01110),
    G(U'"', 01010, 01010, 01010, 00000, 00000, 00000, 00000),
    G(U'#', 01010, 01010, 11111, 01010, 11111, 01010, 01010),
    G(U'%', 11000, 11001, 00010, 00100, 01000, 10011, 00011),
    G(U'\'', 00100, 00100, 01000, 00000, 00000, 00000, 00000),
    G(U'(', 00010, 00100, 01000, 01000, 01000, 00100, 00010),
    G(U')', 01000, 00100, 00010, 00010, 00010, 00100, 01000),
    G(U'*', 00000, 00100, 10101, 01110, 10101, 00100, 00000),
    G(U'+', 00000, 00100, 00100, 11111, 00100, 00100, 00000),
    G(U',', 00000, 00000, 00000, 00000, 01100, 00100, 01000),
    G(U'-', 00000, 00000, 00000, 11111, 00000, 00000, 00000),
    G(U'.', 00000, 00000, 00000, 00000, 00000, 01100, 01100),
    G(U'/', 00000, 00001, 00010, 00100, 01000, 10000, 00000),
    G(U':', 00000, 01100, 01100, 00000, 01100, 01100, 00000),
    G(U';', 00000, 01100, 01100, 00000, 01100, 00100, 01000),
    G(U'<', 00010, 00100, 01000, 10000, 01000, 00100, 00010),
    G(U'=', 00000, 00000, 11111, 00000, 11111, 00000, 00000),
    G(U'>', 01000, 00100, 00010, 00001, 00010, 00100, 01000),
    G(U'[', 01110, 01000, 01000, 01000, 01000, 01000, 01110),
    G(U']', 01110, 00010, 00010, 00010, 00010, 00010, 01110),
    G(U'_', 00000, 00000, 00000, 00000, 00000, 00000, 11111),
    G(U'|', 00100, 00100, 00100, 00100, 00100, 00100, 00100),
};
#undef G

char32_t normalize(char32_t c) {
    if (c >= U'a' && c <= U'z') return c - U'a' + U'A';
    switch (c) {
    case U'á': case U'Á': case U'à': case U'À': return U'A';
    case U'é': case U'É': case U'è': case U'È': return U'E';
    case U'í': case U'Í': return U'I';
    case U'ó': case U'Ó': return U'O';
    case U'ú': case U'Ú': case U'ü': case U'Ü': return U'U';
    case U'ñ': return U'Ñ';
    default: return c;
    }
}

bool glyphMask(char32_t c, u32& lo, u32& hi) {
    c = normalize(c);
    for (const Glyph& g : kFont) {
        if (g.cp != c) continue;
        u64 bits = 0;
        for (int r = 0; r < 7; ++r)
            for (int col = 0; col < 5; ++col)
                if (g.rows[r] & (1u << (4 - col))) bits |= u64(1) << (r * 5 + col);
        lo = u32(bits & 0xFFFFFFFFu);
        hi = u32(bits >> 32);
        return true;
    }
    return false;
}

// Decodificador UTF-8 minimo
template <typename F>
void forEachCodepoint(std::string_view s, F&& fn) {
    for (size_t i = 0; i < s.size();) {
        u8 c = u8(s[i]);
        char32_t cp = c;
        int extra = 0;
        if (c >= 0xF0) { cp = c & 0x07; extra = 3; }
        else if (c >= 0xE0) { cp = c & 0x0F; extra = 2; }
        else if (c >= 0xC0) { cp = c & 0x1F; extra = 1; }
        ++i;
        for (int k = 0; k < extra && i < s.size(); ++k, ++i) cp = (cp << 6) | (u8(s[i]) & 0x3F);
        fn(cp);
    }
}
constexpr u32 kSolid = 0x80000000u;
constexpr u32 kImage = 0x40000000u;
} // namespace

void UiRenderer::init(Device& device, VkRenderPass outputPass, u32 framesInFlight, VkPipelineCache cache) {
    m_device = &device;
    // hueco de imagen (mapa): set 0, binding 0
    m_setLayout = DescriptorLayoutBuilder().add(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT).build(device);
    {
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.maxSets = 1;
        pci.poolSizeCount = 1;
        pci.pPoolSizes = &ps;
        VK_CHECK(vkCreateDescriptorPool(device.handle(), &pci, nullptr, &m_pool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = m_pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &m_setLayout;
        VK_CHECK(vkAllocateDescriptorSets(device.handle(), &ai, &m_set));
    }
    m_sampler = createSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    setImage(1, 1, {{0xFFFFFFFFu}});
    m_imageSet = false;
    m_layout = createPipelineLayout(device, {m_setLayout}, sizeof(vec4), VK_SHADER_STAGE_VERTEX_BIT);
    VkShaderModule vs = loadShaderModule(device, "shaders/ui.vert.spv");
    VkShaderModule fs = loadShaderModule(device, "shaders/ui.frag.spv");
    GraphicsPipelineDesc d;
    d.vertex = vs;
    d.fragment = fs;
    d.layout = m_layout;
    d.renderPass = outputPass;
    d.bindings = {{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX}};
    d.attributes = {{0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
                    {1, 0, VK_FORMAT_R32G32_SFLOAT, 8},
                    {2, 0, VK_FORMAT_R8G8B8A8_UNORM, 16},
                    {3, 0, VK_FORMAT_R32G32_UINT, 20}};
    d.cull = VK_CULL_MODE_NONE;
    d.depthTest = false;
    d.depthWrite = false;
    d.blend = BlendMode::Alpha;
    m_pipeline = createGraphicsPipeline(device, d, cache);
    vkDestroyShaderModule(device.handle(), vs, nullptr);
    vkDestroyShaderModule(device.handle(), fs, nullptr);
    for (u32 i = 0; i < framesInFlight; ++i)
        m_buffers.push_back(createBuffer(device, sizeof(Vertex) * m_maxVertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, MemoryUsage::CpuToGpu,
                                         "UiVertices"));
    m_counts.assign(framesInFlight, 0);
    m_vertices.reserve(8192);
}

void UiRenderer::shutdown() {
    if (!m_device) return;
    for (auto& b : m_buffers) destroyBuffer(*m_device, b);
    m_buffers.clear();
    vkDestroyPipeline(m_device->handle(), m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_device->handle(), m_layout, nullptr);
    destroyImage(*m_device, m_image);
    vkDestroySampler(m_device->handle(), m_sampler, nullptr);
    vkDestroyDescriptorPool(m_device->handle(), m_pool, nullptr);
    vkDestroyDescriptorSetLayout(m_device->handle(), m_setLayout, nullptr);
    m_device = nullptr;
}

void UiRenderer::quad(const vec2& p, const vec2& s, u32 color, u32 lo, u32 hi, const vec2& t0, const vec2& t1) {
    if (m_vertices.size() + 6 > m_maxVertices) return;
    Vertex a{p, t0, color, lo, hi}, b{p + vec2(s.x, 0), {t1.x, t0.y}, color, lo, hi};
    Vertex c{p + s, t1, color, lo, hi}, d{p + vec2(0, s.y), {t0.x, t1.y}, color, lo, hi};
    m_vertices.insert(m_vertices.end(), {a, b, c, a, c, d});
}

void UiRenderer::triangle(const vec2& a, const vec2& b, const vec2& c, const vec4& color) {
    if (m_vertices.size() + 3 > m_maxVertices) return;
    const u32 col = packColorRGBA8(color);
    m_vertices.insert(m_vertices.end(), {Vertex{a, {0, 0}, col, 0, kSolid}, Vertex{b, {0, 0}, col, 0, kSolid},
                                         Vertex{c, {0, 0}, col, 0, kSolid}});
}

void UiRenderer::image(const vec2& pos, const vec2& size, const vec2& uv0, const vec2& uv1, const vec4& tint) {
    quad(pos, size, packColorRGBA8(tint), 0, kImage, uv0, uv1);
}

void UiRenderer::setImage(u32 width, u32 height, const std::vector<std::vector<u32>>& mips) {
    if (!m_device || mips.empty()) return;
    vkDeviceWaitIdle(m_device->handle());  // el descriptor puede estar en uso por frames en vuelo
    destroyImage(*m_device, m_image);
    const u32 levels = u32(mips.size());
    m_image = createImage(*m_device, {VK_FORMAT_R8G8B8A8_UNORM, width, height, 1, levels,
                                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT}, "UiImage");
    size_t bytes = 0;
    for (const auto& m : mips) bytes += m.size() * 4;
    Buffer staging = createBuffer(*m_device, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu, "UiImageStaging");
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize off = 0;
    for (u32 m = 0; m < levels; ++m) {
        std::memcpy(static_cast<u8*>(staging.mapped) + off, mips[m].data(), mips[m].size() * 4);
        VkBufferImageCopy r{};
        r.bufferOffset = off;
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1};
        r.imageExtent = {std::max(1u, width >> m), std::max(1u, height >> m), 1};
        regions.push_back(r);
        off += mips[m].size() * 4;
    }
    vmaFlushAllocation(m_device->allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
    m_device->immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, levels, 1);
        vkCmdCopyBufferToImage(cmd, staging.buffer, m_image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, u32(regions.size()), regions.data());
        imageBarrier(cmd, m_image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, levels, 1);
    });
    destroyBuffer(*m_device, staging);
    writeImageDescriptor();
    m_imageSet = true;
}

void UiRenderer::writeImageDescriptor() {
    DescriptorWriter w;
    w.image(0, m_image.view, m_sampler);
    w.update(*m_device, m_set);
}

void UiRenderer::rect(const vec2& pos, const vec2& size, const vec4& color) {
    quad(pos, size, packColorRGBA8(color), 0, kSolid);
}

void UiRenderer::frame(const vec2& p, const vec2& s, float t, const vec4& color) {
    rect(p, vec2(s.x, t), color);
    rect(vec2(p.x, p.y + s.y - t), vec2(s.x, t), color);
    rect(vec2(p.x, p.y + t), vec2(t, s.y - 2 * t), color);
    rect(vec2(p.x + s.x - t, p.y + t), vec2(t, s.y - 2 * t), color);
}

float UiRenderer::textWidth(std::string_view utf8, float px) const {
    float w = 0.0f;
    forEachCodepoint(utf8, [&](char32_t) { w += 6.0f * px; });
    return std::max(0.0f, w - px);
}

float UiRenderer::text(const vec2& pos, float px, const vec4& color, std::string_view utf8, bool shadow) {
    u32 col = packColorRGBA8(color);
    u32 shadowCol = packColorRGBA8(vec4(0.0f, 0.0f, 0.0f, color.a * 0.7f));
    vec2 p = pos;
    forEachCodepoint(utf8, [&](char32_t cp) {
        u32 lo = 0, hi = 0;
        if (cp != U' ' && glyphMask(cp, lo, hi)) {
            if (shadow) quad(p + vec2(px * 0.6f), vec2(5.0f * px, 7.0f * px), shadowCol, lo, hi);
            quad(p, vec2(5.0f * px, 7.0f * px), col, lo, hi);
        }
        p.x += 6.0f * px;
    });
    return p.x - pos.x;
}

float UiRenderer::textCentered(const vec2& c, float px, const vec4& color, std::string_view utf8, bool shadow) {
    float w = textWidth(utf8, px);
    return text(vec2(c.x - w * 0.5f, c.y - 3.5f * px), px, color, utf8, shadow);
}

void UiRenderer::prepare(u32 frameIndex, u32 width, u32 height) {
    m_width = std::max(1u, width);
    m_height = std::max(1u, height);
    Buffer& b = m_buffers[frameIndex];
    u32 n = std::min<u32>(u32(m_vertices.size()), m_maxVertices);
    if (n) {
        std::memcpy(b.mapped, m_vertices.data(), n * sizeof(Vertex));
        vmaFlushAllocation(m_device->allocator(), b.allocation, 0, VK_WHOLE_SIZE);
    }
    m_counts[frameIndex] = n;
}

void UiRenderer::record(VkCommandBuffer cmd, u32 frameIndex) {
    u32 n = m_counts[frameIndex];
    if (n == 0) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &m_set, 0, nullptr);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_buffers[frameIndex].buffer, &off);
    vec4 screen(float(m_width), float(m_height), 1.0f / float(m_width), 1.0f / float(m_height));
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(vec4), &screen);
    vkCmdDraw(cmd, n, 1, 0, 0);
}
} // namespace hz
