#include "PostProcess.h"
#include "rhi/Device.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace hz {

struct PostUBO {
    vec4 p0, p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, screen;
    mat4 reproject;  // trailsMain (shaders/post.slang)
    vec4 p12, p13;   // ICO: ganancia rgb + difusion, tinte de la difusion (composite.slang)
    vec4 p14;        // bajo el agua (x), tiempo (y)
    mat4 invViewProj;  // motas bajo el agua
    vec4 p15, p16;     // camara (mod 512 m) + densidad del agua, hacia donde mira
};
constexpr VkFormat kHistoryFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

void PostProcess::init(Device& device, RenderPassCache& passes, VkFormat hdrFormat, VkFormat outputFormat, u32 framesInFlight,
                       VkPipelineCache cache) {
    m_device = &device;
    m_passes = &passes;
    m_hdrFormat = hdrFormat;
    m_outFormat = outputFormat;
    m_framesInFlight = framesInFlight;

    m_texLayout = DescriptorLayoutBuilder()
                      .add(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                      .add(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                      .add(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                      .add(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                      .build(device);
    m_uboLayout = DescriptorLayoutBuilder().add(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_SHADER_STAGE_FRAGMENT_BIT).build(device);
    m_layout = createPipelineLayout(device, {m_texLayout, m_uboLayout}, 32, VK_SHADER_STAGE_FRAGMENT_BIT);

    RenderPassKey k;
    k.color = hdrFormat;
    k.colorLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    m_hdrPass = passes.get(k);
    k.colorLoad = VK_ATTACHMENT_LOAD_OP_LOAD;
    m_hdrLoadPass = passes.get(k);
    k.color = outputFormat;
    k.colorLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    m_ldrPass = passes.get(k);
    k.colorFinal = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    m_outputPass = passes.get(k);
    {
        RenderPassKey h;
        h.color = kHistoryFormat;
        h.colorLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        m_historyPass = passes.get(h);
    }

    m_linear = createSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    m_point = createSampler(device, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);

    VkShaderModule vs = loadShaderModule(device, "shaders/fullscreen.vert.spv");
    auto make = [&](const char* frag, VkRenderPass rp, BlendMode blend) {
        VkShaderModule fs = loadShaderModule(device, std::string("shaders/") + frag);
        GraphicsPipelineDesc d;
        d.vertex = vs;
        d.fragment = fs;
        d.layout = m_layout;
        d.renderPass = rp;
        d.cull = VK_CULL_MODE_NONE;
        d.depthTest = false;
        d.depthWrite = false;
        d.blend = blend;
        VkPipeline p = createGraphicsPipeline(device, d, cache);
        vkDestroyShaderModule(device.handle(), fs, nullptr);
        return p;
    };
    m_prefilter = make("bloom_prefilter.frag.spv", m_hdrPass, BlendMode::None);
    m_down = make("bloom_down.frag.spv", m_hdrPass, BlendMode::None);
    m_up = make("bloom_up.frag.spv", m_hdrLoadPass, BlendMode::Additive);
    m_bright = make("bright.frag.spv", m_hdrPass, BlendMode::None);
    m_glare = make("glare.frag.spv", m_hdrPass, BlendMode::None);
    m_blur = make("blur.frag.spv", m_hdrPass, BlendMode::None);
    m_kawase = make("kawase.frag.spv", m_hdrPass, BlendMode::None);
    m_composite = make("composite.frag.spv", m_ldrPass, BlendMode::None);  // compatible con la pasada de salida
    m_fxaa = make("fxaa.frag.spv", m_outputPass, BlendMode::None);
    m_trails = make("trails.frag.spv", m_historyPass, BlendMode::None);
    m_trailsComp = make("trails_comp.frag.spv", m_ldrPass, BlendMode::None);
    vkDestroyShaderModule(device.handle(), vs, nullptr);

    // Textura negra 1x1 para entradas no usadas
    m_black = createImage(device, {VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT}, "Black");
    device.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_black.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearColorValue c{};
        VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, m_black.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c, 1, &r);
        imageBarrier(cmd, m_black.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });

    m_pool.init(device, 64);
    m_ubos.resize(framesInFlight);
    for (auto& b : m_ubos) b = createBuffer(device, sizeof(PostUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, MemoryUsage::CpuToGpu, "PostUBO");
}

void PostProcess::createTarget(Target& t, VkFormat format, u32 w, u32 h, bool, const char* name) {
    w = std::max(1u, w);
    h = std::max(1u, h);
    t.image = createImage(*m_device, {format, w, h, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT}, name);
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = format == m_hdrFormat ? m_hdrPass : format == kHistoryFormat ? m_historyPass : m_ldrPass;
    fi.attachmentCount = 1;
    fi.pAttachments = &t.image.view;
    fi.width = w;
    fi.height = h;
    fi.layers = 1;
    VK_CHECK(vkCreateFramebuffer(m_device->handle(), &fi, nullptr, &t.fb));
}

void PostProcess::destroyTarget(Target& t) {
    if (t.fb) vkDestroyFramebuffer(m_device->handle(), t.fb, nullptr);
    destroyImage(*m_device, t.image);
    t.fb = VK_NULL_HANDLE;
}

void PostProcess::destroyTargets() {
    for (auto& t : m_bloom) destroyTarget(t);
    destroyTarget(m_legacyA);
    destroyTarget(m_legacyB);
    destroyTarget(m_blurA);
    destroyTarget(m_blurB);
    destroyTarget(m_ldr);
    destroyTarget(m_graded);
    for (auto& t : m_history) destroyTarget(t);
    destroyTarget(m_trailOut);
    m_historyValid = false;
}

VkDescriptorSet PostProcess::makeSet(VkImageView t0, VkImageView t1, VkImageView t2, VkImageView t3, VkSampler s0) {
    VkDescriptorSet set = m_pool.allocate(m_texLayout);
    DescriptorWriter w;
    w.image(0, t0, s0 ? s0 : m_linear);
    w.image(1, t1 ? t1 : m_black.view, m_linear);
    w.image(2, t2 ? t2 : m_black.view, m_linear);
    if (t3) w.image(3, t3, m_point, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    else w.image(3, m_black.view, m_point);
    w.update(*m_device, set);
    return set;
}

void PostProcess::resize(u32 inW, u32 inH, u32 outW, u32 outH, VkImageView hdrView, VkImageView depthView) {
    destroyTargets();
    m_pool.reset();
    m_inW = inW;
    m_inH = inH;
    m_outW = outW;
    m_outH = outH;
    m_hdrView = hdrView;
    m_depthView = depthView;

    for (u32 i = 0; i < kBloomMips; ++i) createTarget(m_bloom[i], m_hdrFormat, inW >> (i + 1), inH >> (i + 1), true, "BloomMip");
    createTarget(m_legacyA, m_hdrFormat, inW / 4, inH / 4, false, "LegacyBloomA");
    createTarget(m_legacyB, m_hdrFormat, inW / 4, inH / 4, false, "LegacyBloomB");
    createTarget(m_blurA, m_hdrFormat, inW / 2, inH / 2, false, "BlurA");
    createTarget(m_blurB, m_hdrFormat, inW / 2, inH / 2, false, "BlurB");
    // Toda la composicion (gradacion, filtro de color, croma, grano, estelas) va a la resolucion
    // interna: la pasada de salida solo escala a la ventana y dibuja la interfaz
    createTarget(m_graded, m_outFormat, inW, inH, false, "Graded");
    createTarget(m_ldr, m_outFormat, inW, inH, false, "LDR");
    // 16 bits: con muchos FPS cada frame corrige la historia menos de un nivel de 8 bits y la estela
    // se quedaba "pegada" (fantasma que no se borraba)
    for (auto& t : m_history) createTarget(t, kHistoryFormat, inW, inH, false, "TrailsHistory");
    createTarget(m_trailOut, m_outFormat, inW, inH, false, "TrailsOut");

    // Todas las imagenes arrancan en SHADER_READ_ONLY para que sean muestreables aunque
    // su efecto este desactivado
    m_device->immediateSubmit([&](VkCommandBuffer cmd) {
        auto toRead = [&](Image& img) {
            imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                         VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        };
        for (auto& t : m_bloom) toRead(t.image);
        toRead(m_legacyA.image);
        toRead(m_legacyB.image);
        toRead(m_blurA.image);
        toRead(m_blurB.image);
        toRead(m_ldr.image);
        toRead(m_graded.image);
        for (auto& t : m_history) toRead(t.image);
        toRead(m_trailOut.image);
    });

    m_setBloomDown[0] = makeSet(hdrView);
    for (u32 i = 1; i < kBloomMips; ++i) m_setBloomDown[i] = makeSet(m_bloom[i - 1].image.view);
    for (u32 i = 0; i < kBloomMips; ++i) m_setBloomUp[i] = makeSet(m_bloom[i].image.view);
    m_setBright = makeSet(hdrView);
    m_setLegacyA = makeSet(m_legacyA.image.view);
    m_setLegacyB = makeSet(m_legacyB.image.view);
    m_setBlurHdr = makeSet(hdrView);
    m_setBlurA = makeSet(m_blurA.image.view);
    m_setBlurB = makeSet(m_blurB.image.view);
    m_setComposite[0] = makeSet(hdrView, m_black.view, m_blurB.image.view, depthView);
    m_setComposite[1] = makeSet(hdrView, m_legacyA.image.view, m_blurB.image.view, depthView);
    m_setComposite[2] = makeSet(hdrView, m_bloom[0].image.view, m_blurB.image.view, depthView);
    m_setComposite[3] = m_setComposite[0];  // filtro de color PS2: sin textura de bloom
    for (u32 i = 0; i < 2; ++i) {
        m_setTrails[i] = makeSet(m_ldr.image.view, m_history[1 - i].image.view, VK_NULL_HANDLE, depthView);  // escribe history[i]
        m_setTrailsComp[i] = makeSet(m_ldr.image.view, m_history[i].image.view);
    }
    m_setFxaaTrail = makeSet(m_trailOut.image.view);
    m_setFxaa = makeSet(m_ldr.image.view);
    m_setGraded = makeSet(m_graded.image.view, m_black.view, m_black.view, depthView);

    m_uboSets.resize(m_framesInFlight);
    for (u32 i = 0; i < m_framesInFlight; ++i) {
        m_uboSets[i] = m_pool.allocate(m_uboLayout);
        DescriptorWriter().buffer(0, m_ubos[i].buffer, 0, sizeof(PostUBO), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER).update(*m_device, m_uboSets[i]);
    }
}

void PostProcess::pass(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb, VkExtent2D extent, VkPipeline pipe,
                       VkDescriptorSet set, const vec4& a, const vec4& b, VkDescriptorSet set1, const OverlayFn* overlay) {
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = rp;
    bi.framebuffer = fb;
    bi.renderArea = {{0, 0}, extent};
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0, 0, float(extent.width), float(extent.height), 0, 1};
    VkRect2D sc{{0, 0}, extent};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkDescriptorSet sets[2] = {set, set1};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, set1 ? 2 : 1, sets, 0, nullptr);
    vec4 push[2] = {a, b};
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    if (overlay && *overlay) (*overlay)(cmd);
    vkCmdEndRenderPass(cmd);
}

void PostProcess::record(VkCommandBuffer cmd, u32 frameIndex, const PostSettings& s, const FrameParams& fp, VkFramebuffer outputFb,
                         const OverlayFn& overlay) {
    auto ext = [](const Target& t) { return t.image.extent; };
    auto texel = [](const Target& t) { return vec2(1.0f / float(t.image.extent.width), 1.0f / float(t.image.extent.height)); };
    const vec2 inTexel(1.0f / float(m_inW), 1.0f / float(m_inH));
    // sin HDR: la escena ya llega expuesta y recortada (common.slang: toSceneTarget)
    const float exposure = 1.0f;

    // --- Bloom
    if (s.bloom == BloomMode::Modern) {
        for (u32 i = 0; i < kBloomMips; ++i) {
            vec2 t = i == 0 ? inTexel : texel(m_bloom[i - 1]);
            pass(cmd, m_hdrPass, m_bloom[i].fb, ext(m_bloom[i]), i == 0 ? m_prefilter : m_down, m_setBloomDown[i], vec4(t, 0, 0),
                 vec4(0.0f, 0.5f, 0, 0));
        }
        for (u32 i = kBloomMips - 1; i > 0; --i)
            pass(cmd, m_hdrLoadPass, m_bloom[i - 1].fb, ext(m_bloom[i - 1]), m_up, m_setBloomUp[i], vec4(texel(m_bloom[i]), s.bloomRadius, 0));
    } else if (s.bloom == BloomMode::Legacy) {
        pass(cmd, m_hdrPass, m_legacyA.fb, ext(m_legacyA), m_bright, m_setBright, vec4(inTexel, 0, 0), vec4(s.bloomThreshold, exposure, 0, 0));
        vec2 t = texel(m_legacyA);
        for (int i = 0; i < std::max(1, s.bloomLegacyPasses); ++i) {
            float radius = 1.0f + float(i);
            pass(cmd, m_hdrPass, m_legacyB.fb, ext(m_legacyB), m_blur, m_setLegacyA, vec4(t.x, 0, radius, 0));
            pass(cmd, m_hdrPass, m_legacyA.fb, ext(m_legacyA), m_blur, m_setLegacyB, vec4(0, t.y, radius, 0));
        }
    }

    // --- Destello para el filtro PS2 y la imagen de ICO: lo blanco, a 1/4, con el mismo desenfoque del bloom clasico
    const bool glare = s.glare && s.glareIntensity > 0.0f && (s.bloom == BloomMode::ColourFilter || s.bloom == BloomMode::Ico);
    if (glare) {
        pass(cmd, m_hdrPass, m_legacyA.fb, ext(m_legacyA), m_glare, m_setBright, vec4(inTexel, 0, 0), vec4(s.glareThreshold, 0, 0, 0));
        vec2 t = texel(m_legacyA);
        // un solo desenfoque corto: un halo pegado al brillo, sin fundirlo con lo de alrededor
        for (int i = 0; i < 1; ++i) {
            float radius = 1.0f + float(i);
            pass(cmd, m_hdrPass, m_legacyB.fb, ext(m_legacyB), m_blur, m_setLegacyA, vec4(t.x, 0, radius, 0));
            pass(cmd, m_hdrPass, m_legacyA.fb, ext(m_legacyA), m_blur, m_setLegacyB, vec4(0, t.y, radius, 0));
        }
    }

    // --- Desenfoque global / profundidad de campo
    if (s.blurAmount > 0.0f || s.depthOfField || (s.bloom == BloomMode::Ico && s.icoDiffusion > 0.0f)) {
        vec2 t = texel(m_blurA);
        if (s.kawaseBlur) {
            pass(cmd, m_hdrPass, m_blurA.fb, ext(m_blurA), m_kawase, m_setBlurHdr, vec4(inTexel, 0, 0));
            pass(cmd, m_hdrPass, m_blurB.fb, ext(m_blurB), m_kawase, m_setBlurA, vec4(t, 1, 0));
            pass(cmd, m_hdrPass, m_blurA.fb, ext(m_blurA), m_kawase, m_setBlurB, vec4(t, 2, 0));
            pass(cmd, m_hdrPass, m_blurB.fb, ext(m_blurB), m_kawase, m_setBlurA, vec4(t, 3, 0));
        } else {
            pass(cmd, m_hdrPass, m_blurA.fb, ext(m_blurA), m_blur, m_setBlurHdr, vec4(inTexel.x, 0, 1.5f, 0));
            pass(cmd, m_hdrPass, m_blurB.fb, ext(m_blurB), m_blur, m_setBlurA, vec4(0, t.y, 1.5f, 0));
            pass(cmd, m_hdrPass, m_blurA.fb, ext(m_blurA), m_blur, m_setBlurB, vec4(t.x, 0, 3.0f, 0));
            pass(cmd, m_hdrPass, m_blurB.fb, ext(m_blurB), m_blur, m_setBlurA, vec4(0, t.y, 3.0f, 0));
        }
    }

    // --- Composicion
    PostUBO u{};
    u.p0 = vec4(exposure, std::max(s.gamma, 0.1f), s.contrast, s.saturation);
    u.p1 = vec4(s.brightness, s.bloomIntensity, float(int(s.bloom)), s.blurAmount);
    u.p2 = vec4(s.depthOfField ? 1.0f : 0.0f, s.dofFocusDistance, std::max(s.dofRange, 0.1f), fp.nearPlane);
    u.p3 = vec4(s.vignette, s.chromaticAberration, s.filmGrain, std::fmod(fp.time, 1000.0f));
    u.p4 = vec4(0.0f, float(s.posterizeLevels), s.dithering ? 1.0f : 0.0f, 0.0f);
    u.p5 = vec4(s.ycbcrGrading ? 1.0f : 0.0f, float(int(s.ycbcrMatrix)), s.lumaGain, s.lumaOffset);
    u.p6 = vec4(s.chromaGain, s.cbOffset, s.crOffset, s.limitedRange ? 1.0f : 0.0f);
    u.p7 = vec4(s.chromaSubsampling ? 1.0f : 0.0f, 0.0f, 0.0f, s.bloomLegacyIntensity);
    u.p8 = vec4(s.mood, s.moodCool, s.moodFade, s.moodDesat);
    u.p9 = vec4(std::max(s.moodGamma, 0.1f), 0.0f, 0.0f, 0.0f);
    u.p10 = vec4(vec3(s.vcTint[0], s.vcTint[1], s.vcTint[2]) * fp.filterTint, s.vcGlow * fp.filterAmount);
    {  // desplazamiento medido en una imagen de 448 lineas (la resolucion de la epoca)
        const float px = s.vcOffset * float(m_inH) / 448.0f;
        u.p11 = vec4(px * inTexel.x, px * inTexel.y, 0.0f, 0.0f);
    }
    u.p12 = vec4(s.icoGain[0], s.icoGain[1], s.icoGain[2], s.icoDiffusion);
    u.p13 = vec4(s.icoTint[0], s.icoTint[1], s.icoTint[2], glare ? s.glareIntensity : 0.0f);
    u.p14 = vec4(fp.underwater ? 1.0f : 0.0f, std::fmod(fp.time, 1000.0f), 0.0f, 0.0f);
    u.invViewProj = fp.invViewProj;
    u.p15 = vec4(fp.cameraPos, fp.waterDensity);
    u.p16 = vec4(fp.forward, fp.waterAbove);
    u.screen = vec4(float(m_inW), float(m_inH), inTexel.x, inTexel.y);
    u.reproject = fp.reproject;
    std::memcpy(m_ubos[frameIndex].mapped, &u, sizeof(u));
    vmaFlushAllocation(m_device->allocator(), m_ubos[frameIndex].allocation, 0, sizeof(u));

    VkDescriptorSet compSet = glare ? m_setComposite[1]  // con la textura del destello
                                    : m_setComposite[s.bloom == BloomMode::Ico ? 0 : std::clamp(int(s.bloom), 0, 3)];
    VkExtent2D outExt{m_outW, m_outH}, inExt{m_inW, m_inH};
    const vec2 outTexel(1.0f / float(m_inW), 1.0f / float(m_inH));  // la pasada final lee imagenes internas
    // 1) gradacion una vez por pixel (pc.a.w = 1: solo gradar)
    pass(cmd, m_ldrPass, m_graded.fb, inExt, m_composite, compSet, vec4(inTexel, 0, 1), vec4(0), m_uboSets[frameIndex]);
    // 2) composicion sobre la imagen gradada (pc.a.z = 1: tex0 ya esta gradada)
    pass(cmd, m_ldrPass, m_ldr.fb, inExt, m_composite, m_setGraded, vec4(inTexel, 1, 0), vec4(0), m_uboSets[frameIndex]);
    const float dt = m_lastTime < 0.0f ? 1.0f / 60.0f : std::clamp(fp.time - m_lastTime, 0.0f, 0.25f);
    m_lastTime = fp.time;
    if (s.trails) {
        // 1) historia = media exponencial de la imagen en el tiempo (trailsMain, shaders/post.slang), reproyectada con
        //    la camara; 2) la estela (diferencia entre historia e imagen) se tinta y se suma
        //    (trailsCompositeMain). El tinte va fuera de la realimentacion: una imagen quieta queda igual
        //    a cualquier FPS.
        const u32 cur = m_historyCur;
        const bool valid = m_historyValid && fp.reprojectValid;
        // persistencia dada por frame de 30 Hz (como en la epoca): por segundo decae igual a cualquier FPS
        const float p30 = std::clamp(s.trailPersistence * fp.trailsAmount, 0.0f, 0.95f);
        const float keep = valid ? std::pow(p30, dt * 30.0f) : 0.0f;
        // la copia desplazada en diagonal, medida en una imagen de 448 lineas y por frame de 30 Hz
        const float px = s.vcOffset * float(m_inH) / 448.0f * std::min(1.0f, dt * 30.0f);
        pass(cmd, m_historyPass, m_history[cur].fb, inExt, m_trails, m_setTrails[cur],
             vec4(px / float(m_inW), px / float(m_inH), keep, s.trailsReproject), vec4(0), m_uboSets[frameIndex]);
        pass(cmd, m_ldrPass, m_trailOut.fb, inExt, m_trailsComp, m_setTrailsComp[cur], vec4(p30 > 0.0f ? 1.0f : 0.0f),
             vec4(s.trailTint[0], s.trailTint[1], s.trailTint[2], 0));
        pass(cmd, m_outputPass, outputFb, outExt, m_fxaa, m_setFxaaTrail, vec4(outTexel, s.fxaa ? 1.0f : 0.0f, s.sharpen), vec4(0),
             VK_NULL_HANDLE, &overlay);
        m_historyCur = 1 - cur;
        m_historyValid = true;
    } else {
        m_historyValid = false;
        pass(cmd, m_outputPass, outputFb, outExt, m_fxaa, m_setFxaa, vec4(outTexel, s.fxaa ? 1.0f : 0.0f, s.sharpen), vec4(0), VK_NULL_HANDLE,
             &overlay);
    }
}

void PostProcess::shutdown() {
    if (!m_device) return;
    VkDevice d = m_device->handle();
    destroyTargets();
    destroyImage(*m_device, m_black);
    for (auto& b : m_ubos) destroyBuffer(*m_device, b);
    m_pool.destroy();
    for (VkPipeline p : {m_prefilter, m_down, m_up, m_bright, m_glare, m_blur, m_kawase, m_composite, m_fxaa, m_trails, m_trailsComp})
        vkDestroyPipeline(d, p, nullptr);
    vkDestroyPipelineLayout(d, m_layout, nullptr);
    vkDestroyDescriptorSetLayout(d, m_texLayout, nullptr);
    vkDestroyDescriptorSetLayout(d, m_uboLayout, nullptr);
    vkDestroySampler(d, m_linear, nullptr);
    vkDestroySampler(d, m_point, nullptr);
}
} // namespace hz
