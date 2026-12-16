#pragma once
#include "core/MathUtil.h"
#include "rhi/Resources.h"
#include <string_view>
#include <vector>

namespace hz {
class Device;

// UI/HUD inmediata en pixeles de pantalla (origen arriba-izquierda), dibujada en la ultima
// pasada sobre la imagen final (no le afecta el post-procesado ni la escala de render).
//  - rectangulos de color con alfa (barras de vida, paneles, mira)
//  - texto con una fuente bitmap 5x7 integrada: el patron del glifo viaja en el propio
//    vertice (35 bits) y el fragment shader lo decodifica -> sin texturas ni descriptores
// Se acepta UTF-8: vocales acentuadas, Ñ, ¿ y ¡ (el texto se muestra en mayusculas).
class UiRenderer : NonCopyable {
public:
    void init(Device& device, VkRenderPass outputPass, u32 framesInFlight, VkPipelineCache cache);
    void shutdown();

    void rect(const vec2& pos, const vec2& size, const vec4& color);
    void frame(const vec2& pos, const vec2& size, float thickness, const vec4& color);
    // Devuelve el ancho dibujado. pixelSize = tamano de un "pixel" de la fuente.
    float text(const vec2& pos, float pixelSize, const vec4& color, std::string_view utf8, bool shadow = true);
    float textWidth(std::string_view utf8, float pixelSize) const;
    float textCentered(const vec2& center, float pixelSize, const vec4& color, std::string_view utf8, bool shadow = true);
    vec2 screen() const { return vec2(float(m_width), float(m_height)); }
    // Triangulo solido (flechas, marcadores girados)
    void triangle(const vec2& a, const vec2& b, const vec2& c, const vec4& color);
    // Imagen de UI: hay un solo hueco de imagen (p. ej. el mapa del mundo). setImage sube la
    // imagen RGBA8 (valores de pantalla, sin sRGB) con su cadena de mips (nivel 0 primero, cada
    // nivel la mitad); image() dibuja la region uv0..uv1 de esa imagen multiplicada por tint.
    void setImage(u32 width, u32 height, const std::vector<std::vector<u32>>& mips);
    void image(const vec2& pos, const vec2& size, const vec2& uv0, const vec2& uv1, const vec4& tint = vec4(1.0f));
    bool hasImage() const { return m_imageSet; }

    // Uso interno del Renderer
    void prepare(u32 frameIndex, u32 width, u32 height);
    void record(VkCommandBuffer cmd, u32 frameIndex);
    void clear() { m_vertices.clear(); }

private:
    struct Vertex {
        vec2 pos;
        vec2 uv;
        u32 color;
        u32 maskLo, maskHi;
    };
    void quad(const vec2& p, const vec2& s, u32 color, u32 maskLo, u32 maskHi, const vec2& uv0 = vec2(0.0f),
              const vec2& uv1 = vec2(1.0f));
    void writeImageDescriptor();

    Device* m_device = nullptr;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    Image m_image;
    bool m_imageSet = false;
    std::vector<Buffer> m_buffers;
    std::vector<u32> m_counts;
    std::vector<Vertex> m_vertices;
    u32 m_maxVertices = 49152;
    u32 m_width = 1, m_height = 1;
};
} // namespace hz
