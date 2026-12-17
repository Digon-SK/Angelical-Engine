#pragma once
#include "RenderSettings.h"
#include "core/MathUtil.h"
#include "rhi/Pipeline.h"
#include "rhi/Resources.h"
#include <functional>
#include <vector>

namespace hz {
class Device;

// Cadena de post-procesado completa:
//   bloom moderno (cadena de mips 13-tap/tienda) o clasico (umbral + gauss separable)
//   blur global gaussiano o Kawase / profundidad de campo
//   composicion: exposicion, tonemapping, contraste/saturacion, gamma, graduacion YCbCr,
//   rango limitado, submuestreo de croma, contornos, vineta, grano, posterizado, dithering
//   FXAA + enfoque
class PostProcess : NonCopyable {
public:
    void init(Device& device, RenderPassCache& passes, VkFormat hdrFormat, VkFormat outputFormat, u32 framesInFlight,
              VkPipelineCache cache);
    void shutdown();
    void resize(u32 internalW, u32 internalH, u32 outW, u32 outH, VkImageView hdrView, VkImageView depthView);

    struct FrameParams {
        float exposure;
        float time;
        float nearPlane;
        vec3 filterTint{1.0f};      // timecyc: multiplica post.vc_tint
        float filterAmount = 1.0f;  // timecyc: multiplica post.vc_glow
        float trailsAmount = 1.0f;  // timecyc: multiplica post.trail_persistence
        // trails: lleva un punto de la pantalla actual (NDC + profundidad) a la del frame anterior
        mat4 reproject{1.0f};
        bool reprojectValid = false;  // false = primer frame o salto de camara: se reinicia la estela
        bool underwater = false;      // camara bajo el agua: la imagen se mece y flotan motas (composite.slang)
        mat4 invViewProj{1.0f};       // de la camara, relativa a ella (sin traslacion): rayo de cada pixel
        vec3 cameraPos{0.0f};         // posicion de la camara modulo 512 m (las motas se anclan al mundo)
        vec3 forward{0.0f, 0.0f, -1.0f};
        float waterDensity = 0.0f;    // 1/m (frame.underwater.z)
        float waterAbove = 0.0f;      // m de agua sobre la camara (frame.underwater.y): las motas no salen de ahi
    };
    // 'overlay' se graba dentro de la ultima pasada (swapchain), tras la composicion: UI/HUD
    using OverlayFn = std::function<void(VkCommandBuffer)>;
    void record(VkCommandBuffer cmd, u32 frameIndex, const PostSettings& s, const FrameParams& fp, VkFramebuffer outputFramebuffer,
                const OverlayFn& overlay = {});

    VkRenderPass outputRenderPass() const { return m_outputPass; }

private:
    struct Target {
        Image image;
        VkFramebuffer fb = VK_NULL_HANDLE;
        VkFramebuffer fbLoad = VK_NULL_HANDLE;  // para blend aditivo (LOAD)
    };
    void createTarget(Target& t, VkFormat format, u32 w, u32 h, bool withLoad, const char* name);
    void destroyTarget(Target& t);
    void destroyTargets();
    VkDescriptorSet makeSet(VkImageView t0, VkImageView t1 = VK_NULL_HANDLE, VkImageView t2 = VK_NULL_HANDLE,
                            VkImageView t3 = VK_NULL_HANDLE, VkSampler s0 = VK_NULL_HANDLE);
    void pass(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb, VkExtent2D extent, VkPipeline pipe, VkDescriptorSet set,
              const vec4& a, const vec4& b = vec4(0), VkDescriptorSet set1 = VK_NULL_HANDLE, const OverlayFn* overlay = nullptr);

    Device* m_device = nullptr;
    RenderPassCache* m_passes = nullptr;
    VkFormat m_hdrFormat = VK_FORMAT_UNDEFINED, m_outFormat = VK_FORMAT_UNDEFINED;
    u32 m_framesInFlight = 2;

    VkDescriptorSetLayout m_texLayout = VK_NULL_HANDLE, m_uboLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkRenderPass m_hdrPass = VK_NULL_HANDLE, m_hdrLoadPass = VK_NULL_HANDLE, m_ldrPass = VK_NULL_HANDLE, m_outputPass = VK_NULL_HANDLE;
    VkPipeline m_prefilter = VK_NULL_HANDLE, m_down = VK_NULL_HANDLE, m_up = VK_NULL_HANDLE, m_bright = VK_NULL_HANDLE, m_glare = VK_NULL_HANDLE,
               m_blur = VK_NULL_HANDLE, m_kawase = VK_NULL_HANDLE, m_composite = VK_NULL_HANDLE, m_compositeOut = VK_NULL_HANDLE,
               m_fxaa = VK_NULL_HANDLE, m_trails = VK_NULL_HANDLE, m_trailsComp = VK_NULL_HANDLE;
    VkRenderPass m_historyPass = VK_NULL_HANDLE;  // historia de los trails en RGBA16F
    VkSampler m_linear = VK_NULL_HANDLE, m_point = VK_NULL_HANDLE;
    Image m_black;

    DescriptorPool m_pool;
    std::vector<Buffer> m_ubos;
    std::vector<VkDescriptorSet> m_uboSets;

    static constexpr u32 kBloomMips = 6;
    Target m_bloom[kBloomMips];
    Target m_legacyA, m_legacyB;
    Target m_blurA, m_blurB;
    Target m_ldr;
    Target m_graded;      // escena ya gradada (tonemap + mood) a resolucion interna: el filtro de color la reutiliza
    VkDescriptorSet m_setGraded = VK_NULL_HANDLE;
    // trails: media temporal de la imagen (RGBA16F, ping-pong) y la imagen con la estela aplicada
    Target m_history[2];
    Target m_trailOut;
    u32 m_historyCur = 0;
    bool m_historyValid = false;
    float m_lastTime = -1.0f;
    VkDescriptorSet m_setTrails[2]{}, m_setTrailsComp[2]{}, m_setFxaaTrail{};
    VkDescriptorSet m_setBloomDown[kBloomMips]{}, m_setBloomUp[kBloomMips]{};
    VkDescriptorSet m_setBright{}, m_setLegacyA{}, m_setLegacyB{}, m_setBlurHdr{}, m_setBlurA{}, m_setBlurB{};
    VkDescriptorSet m_setComposite[4]{};  // por modo de bloom
    VkDescriptorSet m_setFxaa{};
    VkImageView m_hdrView = VK_NULL_HANDLE, m_depthView = VK_NULL_HANDLE;
    u32 m_inW = 0, m_inH = 0, m_outW = 0, m_outH = 0;
};
} // namespace hz
