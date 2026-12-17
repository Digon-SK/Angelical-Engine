#include "render/VolumetricClouds.h"
#include "rhi/Device.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace hz {

namespace {
// mismo viento que la capa alta de nubes (shaders/clouds.slang)
const dvec2 kWindDir = glm::normalize(dvec2(0.94, 0.34));
constexpr VkFormat kLowFormat = VK_FORMAT_R16G16B16A16_SFLOAT;  // rgb luz (premultiplicada), a = opacidad
// red de luz (shaders/vol_clouds.slang: kGridX/Y/Z)
constexpr u32 kGridX = 160, kGridY = 9, kGridZ = 160;
constexpr double kWindWrap = 1.0e7;                             // m: la deriva vuelve a 0 (unos 20 dias de juego a 6 m/s)

// --- Ruido del ejemplo de CGL (CLOUDS_COMPUTE_SHADER_SOURCE), en CPU ------------------------------
// Copyright (c) 2023 Jaysmito Mukherjee, licencia MIT. Worley de shadertoy.com/view/3d3fWN.
float fractf(float x) { return x - std::floor(x); }
float glslMod(float x, float y) { return x - y * std::floor(x / y); }

vec3 hash33(vec3 p3) {
    p3 = vec3(fractf(p3.x * 0.1031f), fractf(p3.y * 0.11369f), fractf(p3.z * 0.13787f));
    p3 += glm::dot(p3, vec3(p3.y, p3.x, p3.z) + 19.19f);
    return -1.0f + 2.0f * vec3(fractf((p3.x + p3.y) * p3.z), fractf((p3.x + p3.z) * p3.y), fractf((p3.y + p3.z) * p3.x));
}

float worley(vec3 p, float scale) {
    const vec3 q = p * scale;
    const vec3 cellId = glm::floor(q), fd = q - cellId;
    float minimal = 1.0f;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            for (int z = -1; z <= 1; ++z) {
                const vec3 nb{float(x), float(y), float(z)};
                const vec3 c = cellId + nb;
                const vec3 rId = hash33(vec3(glslMod(c.x, scale), glslMod(c.y, scale), glslMod(c.z, scale))) * 0.5f + 0.5f;
                const vec3 r = nb + rId - fd;
                minimal = std::min(minimal, glm::dot(r, r));
            }
    return std::sqrt(minimal);
}

// Perlin del ejemplo. Unico cambio: la red se repite cada 'period' celdas, para que la textura
// no tenga costura al repetirse (en el ejemplo no repite y se nota en el borde del cubo de ruido)
float perlin(vec3 p, float period) {
    const vec3 pi = glm::floor(p), pf = p - pi;
    const vec3 w = pf * pf * (3.0f - 2.0f * pf);
    auto g = [&](float x, float y, float z) {
        const vec3 c = pi + vec3(x, y, z);
        const vec3 h = hash33(vec3(glslMod(c.x, period), glslMod(c.y, period), glslMod(c.z, period)));
        return glm::dot(pf - vec3(x, y, z), h);
    };
    return glm::mix(glm::mix(glm::mix(g(0, 0, 0), g(1, 0, 0), w.x), glm::mix(g(0, 0, 1), g(1, 0, 1), w.x), w.z),
                    glm::mix(glm::mix(g(0, 1, 0), g(1, 1, 0), w.x), glm::mix(g(0, 1, 1), g(1, 1, 1), w.x), w.z), w.y);
}

constexpr float kStartingScale = 2.0f;  // noiseStartingScale del ejemplo

vec4 worley3CH(vec3 uv) {
    const vec3 p = uv * kStartingScale;
    const float w0 = 1.0f - worley(p, 4.0f), w1 = 1.0f - worley(p, 8.0f), w2 = 1.0f - worley(p, 16.0f), w3 = 1.0f - worley(p, 32.0f);
    return vec4(w0 * 0.625f + w1 * 0.25f + w2 * 0.125f, w1 * 0.625f + w2 * 0.25f + w3 * 0.125f, w2 * 0.75f + w3 * 0.25f, w0);
}

u8 toUnorm(float v) { return u8(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// gen3d128 (forma): r = Perlin + fbm0 (se guarda /2: llega a ~2), g b a = fbm0 fbm1 fbm2
// gen3d32  (detalle, 64^3 como en el ejemplo): fbm0 fbm1 fbm2 w0
std::vector<u8> makeNoise(u32 n, bool shape) {
    std::vector<u8> out(size_t(n) * n * n * 4);
    auto rows = [&](u32 z0, u32 z1) {
        for (u32 z = z0; z < z1; ++z)
            for (u32 y = 0; y < n; ++y)
                for (u32 x = 0; x < n; ++x) {
                    const vec3 uv = vec3(float(x), float(y), float(z)) / float(n);
                    vec4 c = worley3CH(uv);
                    if (shape) {
                        c = vec4(perlin(uv * kStartingScale, kStartingScale) * 0.5f + 0.5f + c.x, c.x, c.y, c.z);
                        c.x *= 0.5f;
                    }
                    u8* o = &out[((size_t(z) * n + y) * n + x) * 4];
                    o[0] = toUnorm(c.x), o[1] = toUnorm(c.y), o[2] = toUnorm(c.z), o[3] = toUnorm(c.w);
                }
    };
    const u32 threads = std::clamp(std::thread::hardware_concurrency(), 1u, 32u);
    std::vector<std::thread> pool;
    for (u32 t = 0; t < threads; ++t) pool.emplace_back(rows, n * t / threads, n * (t + 1) / threads);
    for (auto& th : pool) th.join();
    return out;
}
}  // namespace

void VolumetricClouds::createNoiseTextures() {
    auto make = [&](u32 n, bool shape, const char* name) {
        const std::vector<u8> data = makeNoise(n, shape);
        ImageDesc d{VK_FORMAT_R8G8B8A8_UNORM, n, n, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
        d.depth = n;
        Image img = createImage(*m_device, d, name);
        Buffer staging = createBuffer(*m_device, data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu, "CloudNoiseStaging");
        std::memcpy(staging.mapped, data.data(), data.size());
        m_device->immediateSubmit([&](VkCommandBuffer cmd) {
            imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy r{};
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.imageExtent = {n, n, n};
            vkCmdCopyBufferToImage(cmd, staging.buffer, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
            imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        });
        destroyBuffer(*m_device, staging);
        return img;
    };
    m_shapeNoise = make(128, true, "CloudShapeNoise");
    m_detailNoise = make(64, false, "CloudDetailNoise");
}

void VolumetricClouds::init(Device& device, RenderPassCache& passes, VkFormat hdrFormat, VkDescriptorSetLayout sceneSetLayout,
                            VkPipelineCache cache) {
    m_device = &device;
    m_hdrFormat = hdrFormat;
    m_setLayout = DescriptorLayoutBuilder()
                      .add(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)  // profundidad de la escena
                      .add(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)  // nubes a baja resolucion
                      .add(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)  // ruido de forma (3D)
                      .add(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)  // ruido de detalle (3D)
                      .add(4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)  // red de luz
                      .build(device);
    m_layout = createPipelineLayout(device, {sceneSetLayout, m_setLayout}, sizeof(vec4) * 8, VK_SHADER_STAGE_FRAGMENT_BIT);

    RenderPassKey k;
    k.color = kLowFormat;
    k.colorLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    m_lowPass = passes.get(k);
    k.color = hdrFormat;
    k.colorLoad = VK_ATTACHMENT_LOAD_OP_LOAD;
    m_hdrLoadPass = passes.get(k);

    m_point = createSampler(device, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    m_linear = createSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    m_repeat = createSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT);
    createNoiseTextures();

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
    createLightGrid(passes);
    m_gridPipe = make("vol_clouds_grid.frag.spv", m_gridPass, BlendMode::None);
    m_march = make("vol_clouds.frag.spv", m_lowPass, BlendMode::None);
    m_composite = make("vol_clouds_comp.frag.spv", m_hdrLoadPass, BlendMode::Alpha);
    vkDestroyShaderModule(device.handle(), vs, nullptr);
    m_main.pool.init(device, 2);
    m_refl.pool.init(device, 2);
    m_refl.flipped = true;
}

void VolumetricClouds::createLightGrid(RenderPassCache& passes) {
    RenderPassKey k;
    k.color = VK_FORMAT_R16_SFLOAT;
    k.colorLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    m_gridPass = passes.get(k);
    m_grid = createImage(*m_device, {VK_FORMAT_R16_SFLOAT, kGridX * kGridY, kGridZ, 1, 1,
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT},
                         "CloudLightGrid");
    m_device->immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_grid.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = m_gridPass;
    fi.attachmentCount = 1;
    fi.pAttachments = &m_grid.view;
    fi.width = kGridX * kGridY;
    fi.height = kGridZ;
    fi.layers = 1;
    VK_CHECK(vkCreateFramebuffer(m_device->handle(), &fi, nullptr, &m_gridFb));
}

void VolumetricClouds::destroyTarget(Target& t) {
    if (!m_device) return;
    VkDevice d = m_device->handle();
    if (t.lowFb) vkDestroyFramebuffer(d, t.lowFb, nullptr);
    if (t.hdrFb) vkDestroyFramebuffer(d, t.hdrFb, nullptr);
    t.lowFb = t.hdrFb = VK_NULL_HANDLE;
    destroyImage(*m_device, t.low);
    t.pool.reset();
    t.set = VK_NULL_HANDLE;
}

void VolumetricClouds::destroyTargets() {
    destroyTarget(m_main);
    destroyTarget(m_refl);
}

void VolumetricClouds::buildTarget(Target& t, u32 w, u32 h, int divisor, VkImageView colorView, VkImageView depthView) {
    destroyTarget(t);
    t.w = w;
    t.h = h;
    t.lowW = std::max(1u, (w + u32(divisor) - 1) / u32(divisor));
    t.lowH = std::max(1u, (h + u32(divisor) - 1) / u32(divisor));
    t.low = createImage(*m_device, {kLowFormat, t.lowW, t.lowH, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT},
                        t.flipped ? "VolCloudsRefl" : "VolClouds");
    m_device->immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, t.low.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = m_lowPass;
    fi.attachmentCount = 1;
    fi.pAttachments = &t.low.view;
    fi.width = t.lowW;
    fi.height = t.lowH;
    fi.layers = 1;
    VK_CHECK(vkCreateFramebuffer(m_device->handle(), &fi, nullptr, &t.lowFb));
    fi.renderPass = m_hdrLoadPass;
    fi.pAttachments = &colorView;
    fi.width = w;
    fi.height = h;
    VK_CHECK(vkCreateFramebuffer(m_device->handle(), &fi, nullptr, &t.hdrFb));

    t.set = t.pool.allocate(m_setLayout);
    DescriptorWriter()
        .image(0, depthView, m_point, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL)
        .image(1, t.low.view, m_linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        .image(2, m_shapeNoise.view, m_repeat, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        .image(3, m_detailNoise.view, m_repeat, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        .image(4, m_grid.view, m_point, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        .update(*m_device, t.set);
}

void VolumetricClouds::resize(u32 w, u32 h, int divisor, VkImageView hdrView, VkImageView depthView) {
    m_divisor = divisor <= 2 ? 2 : 4;
    buildTarget(m_main, w, h, m_divisor, hdrView, depthView);
}

void VolumetricClouds::resizeReflection(u32 w, u32 h, VkImageView colorView, VkImageView depthView) {
    // el reflejo ya va a menos resolucion y el agua lo deforma: basta un cuarto de la suya
    buildTarget(m_refl, w, h, 4, colorView, depthView);
}

void VolumetricClouds::prepare(VkCommandBuffer cmd, VkDescriptorSet sceneSet, const VolumetricCloudSettings& s, float time, dvec3 cameraPos,
                               vec3 lightDir) {
    const float dt = m_prevTime < 0.0f ? 0.0f : std::clamp(time - m_prevTime, 0.0f, 0.25f);
    m_prevTime = time;
    m_windOffset = glm::mod(m_windOffset + kWindDir * double(s.wind * dt), dvec2(kWindWrap));
    m_enabled = s.enabled && m_main.lowFb;
    if (!m_enabled) return;

    const float base = s.base, top = std::max(s.top, s.base + 50.0f);
    const float unit = (top - base) / 6.0f;  // m por unidad del ejemplo (su caja mide 6 de alto)
    // Red de luz fija en la nube (posicion + deriva): sus vertices viajan con la nube y su luz no
    // "nada" al moverse. Se centra en la camara a saltos de una celda.
    const double gridStep = double(std::max(s.lightGrid, 20.0f)) / double(unit);
    const dvec2 camCloud = dvec2(cameraPos.x, cameraPos.z) / double(unit) + m_windOffset / double(unit);
    const dvec2 gridOrigin = (glm::floor(camCloud / gridStep) - dvec2(double(kGridX - 1) * 0.5, double(kGridZ - 1) * 0.5)) * gridStep;
    const vec4 push[8] = {
        vec4(base, top, unit, std::max(s.maxDistance, 500.0f)),
        vec4(std::max(s.scale, 0.01f), s.threshold, std::max(s.density, 0.0f), std::max(s.heightFactor, 0.01f)),
        vec4(std::max(s.detailScale, 0.01f), std::max(s.absorbCloud, 0.0f), std::max(s.absorbSun, 0.0f), std::max(s.ambient, 0.0f)),
        vec4(float(m_windOffset.x / unit), float(m_windOffset.y / unit), std::clamp(std::round(s.steps), 4.0f, 256.0f),
             std::clamp(std::round(s.lightSteps), 1.0f, 64.0f)),
        vec4(0.0f),  // tamano del destino (draw)
        // u_phaseParams: el ejemplo trae (1,1,1,1), que con g = 1 anula la Henyey-Greenstein (fase
        // = 1); se usan los valores del metodo original de Lague: g delante, g detras, base, peso
        vec4(0.83f, 0.3f, 0.8f, 0.15f),
        vec4(float(gridOrigin.x - m_windOffset.x / double(unit)), float(gridOrigin.y - m_windOffset.y / double(unit)), float(gridStep),
             s.vertexLight ? 1.0f : 0.0f),
        vec4(std::max(s.brightness, 0.0f), 0.0f, 0.0f, 0.0f),  // y = imagen boca abajo (draw)
    };
    std::copy(std::begin(push), std::end(push), m_push);
    if (s.vertexLight) {
        const std::array<float, 11> params = {base, top, s.scale, s.threshold, s.density, s.heightFactor, s.detailScale,
                                               s.absorbSun, std::round(s.lightSteps), s.lightGrid, 0.0f};
        const bool dirty = gridOrigin != m_gridOrigin || params != m_gridParams || glm::dot(lightDir, m_gridLightDir) < 0.99999f;
        if (dirty) {
            // la red no lee nada del destino: vale el set del principal
            pass(cmd, m_gridPass, m_gridFb, u32(kGridX * kGridY), u32(kGridZ), m_gridPipe, sceneSet, m_main.set);
            m_gridOrigin = gridOrigin;
            m_gridParams = params;
            m_gridLightDir = lightDir;
        }
    } else {
        m_gridOrigin = dvec2(1e30);  // al volver a activarla se rehace
    }
}

void VolumetricClouds::pass(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb, u32 w, u32 h, VkPipeline pipe, VkDescriptorSet sceneSet,
                            VkDescriptorSet set) {
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = rp;
    bi.framebuffer = fb;
    bi.renderArea = {{0, 0}, {w, h}};
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0, 0, float(w), float(h), 0, 1};
    VkRect2D sc{{0, 0}, {w, h}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkDescriptorSet sets[2] = {sceneSet, set};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 2, sets, 0, nullptr);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(m_push), m_push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

void VolumetricClouds::draw(VkCommandBuffer cmd, VkDescriptorSet sceneSet, Target& t) {
    if (!m_enabled || !t.lowFb) return;
    m_push[4] = vec4(float(t.lowW), float(t.lowH), 1.0f / float(t.lowW), 1.0f / float(t.lowH));
    m_push[7].y = t.flipped ? 1.0f : 0.0f;
    pass(cmd, m_lowPass, t.lowFb, t.lowW, t.lowH, m_march, sceneSet, t.set);
    pass(cmd, m_hdrLoadPass, t.hdrFb, t.w, t.h, m_composite, sceneSet, t.set);
}

void VolumetricClouds::record(VkCommandBuffer cmd, VkDescriptorSet sceneSet) { draw(cmd, sceneSet, m_main); }
void VolumetricClouds::recordReflection(VkCommandBuffer cmd, VkDescriptorSet reflSceneSet) { draw(cmd, reflSceneSet, m_refl); }

void VolumetricClouds::shutdown() {
    if (!m_device) return;
    VkDevice d = m_device->handle();
    destroyTargets();
    m_main.pool.destroy();
    m_refl.pool.destroy();
    if (m_gridFb) vkDestroyFramebuffer(d, m_gridFb, nullptr);
    destroyImage(*m_device, m_grid);
    for (VkPipeline p : {m_march, m_composite, m_gridPipe})
        if (p) vkDestroyPipeline(d, p, nullptr);
    vkDestroyPipelineLayout(d, m_layout, nullptr);
    vkDestroyDescriptorSetLayout(d, m_setLayout, nullptr);
    vkDestroySampler(d, m_point, nullptr);
    vkDestroySampler(d, m_linear, nullptr);
    vkDestroySampler(d, m_repeat, nullptr);
    destroyImage(*m_device, m_shapeNoise);
    destroyImage(*m_device, m_detailNoise);
    m_device = nullptr;
}

}  // namespace hz
