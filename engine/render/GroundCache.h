#pragma once
#include "core/MathUtil.h"
#include "core/Types.h"
#include "rhi/Pipeline.h"
#include "rhi/Resources.h"
#include <vector>

namespace hz {
class Device;

// Cache del suelo de biomas alrededor de la camara (clipmap).
//
// El suelo del terreno (mezcla de hasta 4 biomas del mapa, variantes por manchas, mosaico
// estocastico: shaders/terrain.slang, biomeGround) solo depende de la posicion (x, z) en el mapa,
// asi que no hace falta calcularlo en cada pixel de cada frame: se hornea en un array de texturas
// centrado en la camara y el shader del terreno lo lee con 1-2 muestras en vez de ~20 lecturas.
//
// Nivel L: RES x RES texeles de s0 * 2^L metros (s0 = medio texel de las texturas de superficie:
// el nivel 0 guarda su detalle sin emborronar al ampliarlas). Cada nivel cubre el doble que el
// anterior hasta la distancia de vision. Direccionamiento toroidal: el texel absoluto i se guarda en i mod RES, asi que al
// moverse la camara solo se hornean las franjas que entran (render pass con LOAD y tijera).
class GroundCache : NonCopyable {
public:
    static constexpr u32 kMaxLevels = 16;

    // res: texeles por lado de cada nivel; texel0: metros del texel del nivel 0; reach: distancia
    // horizontal (m) que deben cubrir los niveles
    void init(Device& device, RenderPassCache& passes, VkDescriptorSetLayout sceneSet, u32 res, float texel0, float reach,
              float anisotropy);
    void shutdown();
    void createPipeline(VkPipelineCache cache);
    void destroyPipeline();
    void invalidate();

    // Hilo principal, cada frame: centra los niveles en la camara, apunta las franjas que hay que
    // hornear y rellena los uniformes (FrameUniforms::groundCache / groundCacheOff)
    void prepare(const dvec3& camera, vec4& params, vec4 offsets[kMaxLevels / 2]);
    // Hornea lo apuntado (en el command buffer del frame, antes de dibujar el terreno)
    void record(VkCommandBuffer cmd, VkDescriptorSet sceneSet);

    const Image& texture() const { return m_tex; }
    VkSampler sampler() const { return m_sampler; }
    u32 levels() const { return m_levelCount; }
    u32 resolution() const { return m_res; }
    float reach() const { return m_reach; }
    u64 texelsPending() const { return m_pendingTexels; }

private:
    struct Level {
        i64 lo[2] = {0, 0};  // texel absoluto de la esquina minima de lo que guarda el nivel
        bool valid = false;
    };
    struct Rect {
        u32 level;
        i32 x, y, w, h;  // en la textura (ya partido por la vuelta toroidal)
        vec2 relBase;    // esquina del primer texel relativa a la camara (m)
    };
    void addAbsRect(u32 level, i64 ax, i64 az, i64 w, i64 h, const dvec3& camera);

    Device* m_device = nullptr;
    Image m_tex;
    std::vector<VkImageView> m_layerViews;
    std::vector<VkFramebuffer> m_fbs;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkRenderPass m_pass = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipe = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_sceneSet = VK_NULL_HANDLE;
    u32 m_res = 0;
    u32 m_levelCount = 0;
    double m_texel0 = 0.0;
    float m_reach = 0.0f;
    Level m_levels[kMaxLevels];
    std::vector<Rect> m_rects;
    u64 m_pendingTexels = 0;
};
} // namespace hz
