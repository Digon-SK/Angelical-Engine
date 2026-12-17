#include "GroundCache.h"
#include "core/Log.h"
#include "rhi/Device.h"
#include <algorithm>
#include <cmath>

namespace hz {
namespace {
constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_SRGB;  // rgb = color del suelo (lineal al leer), a = relieve
// semilado cubierto del nivel 0 alrededor de la camara, en texeles: la region del nivel empieza en
// floor(camara) - RES/2, y el filtro bilineal + 2 muestras anisotropas leen hasta ~2 texeles mas alla
i64 coveredHalf(u32 res) { return i64(res / 2) - 4; }
i64 floorDiv(double v) { return i64(std::floor(v)); }
i64 posMod(i64 a, i64 m) { const i64 r = a % m; return r < 0 ? r + m : r; }
} // namespace

void GroundCache::init(Device& device, RenderPassCache& passes, VkDescriptorSetLayout sceneSet, u32 res, float texel0, float reach,
                       float anisotropy) {
    m_device = &device;
    m_sceneSet = sceneSet;
    m_res = res;
    m_texel0 = texel0;
    m_reach = reach;
    const double half = double(coveredHalf(res)) * texel0;
    m_levelCount = 1;
    while (m_levelCount < kMaxLevels && half * std::exp2(double(m_levelCount - 1)) < double(reach)) ++m_levelCount;

    m_tex = createImage(device,
                        {kFormat, res, res, m_levelCount, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, true},
                        "GroundCache");
    RenderPassKey key;
    key.color = kFormat;
    key.colorLoad = VK_ATTACHMENT_LOAD_OP_LOAD;  // solo se escribe la tijera: el resto se conserva
    key.colorFinal = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    m_pass = passes.get(key);
    for (u32 l = 0; l < m_levelCount; ++l) {
        VkImageView v = createImageView(device, m_tex, l, 1, 0, 1);
        m_layerViews.push_back(v);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = m_pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &v;
        fi.width = fi.height = res;
        fi.layers = 1;
        VkFramebuffer fb;
        VK_CHECK(vkCreateFramebuffer(device.handle(), &fi, nullptr, &fb));
        m_fbs.push_back(fb);
    }
    device.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_tex.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    // repeticion: la vuelta toroidal la resuelve el muestreador; anisotropia como las texturas de superficie
    m_sampler = createSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, anisotropy);
    m_layout = createPipelineLayout(device, {sceneSet}, sizeof(vec4) * 2, VK_SHADER_STAGE_FRAGMENT_BIT);
    invalidate();
    HZ_INFO("GroundCache: %u niveles de %ux%u, texel %.2f mm, cubre %.0f m (%.0f MB)", m_levelCount, res, res, texel0 * 1000.0,
            half * std::exp2(double(m_levelCount - 1)), double(res) * res * 4.0 * m_levelCount / (1024.0 * 1024.0));
}

void GroundCache::createPipeline(VkPipelineCache cache) {
    VkShaderModule vs = loadShaderModule(*m_device, "shaders/fullscreen.vert.spv");
    VkShaderModule fs = loadShaderModule(*m_device, "shaders/ground_bake.frag.spv");
    GraphicsPipelineDesc d;
    d.vertex = vs;
    d.fragment = fs;
    d.layout = m_layout;
    d.renderPass = m_pass;
    d.cull = VK_CULL_MODE_NONE;
    d.depthTest = false;
    d.depthWrite = false;
    m_pipe = createGraphicsPipeline(*m_device, d, cache);
    vkDestroyShaderModule(m_device->handle(), vs, nullptr);
    vkDestroyShaderModule(m_device->handle(), fs, nullptr);
    invalidate();  // (shaders nuevos: todo se vuelve a hornear)
}

void GroundCache::destroyPipeline() {
    if (m_pipe) vkDestroyPipeline(m_device->handle(), m_pipe, nullptr);
    m_pipe = VK_NULL_HANDLE;
}

void GroundCache::shutdown() {
    if (!m_device) return;
    destroyPipeline();
    for (auto fb : m_fbs) vkDestroyFramebuffer(m_device->handle(), fb, nullptr);
    for (auto v : m_layerViews) vkDestroyImageView(m_device->handle(), v, nullptr);
    m_fbs.clear();
    m_layerViews.clear();
    if (m_sampler) vkDestroySampler(m_device->handle(), m_sampler, nullptr);
    if (m_layout) vkDestroyPipelineLayout(m_device->handle(), m_layout, nullptr);
    m_sampler = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    destroyImage(*m_device, m_tex);
    m_device = nullptr;
}

void GroundCache::invalidate() {
    for (Level& l : m_levels) l.valid = false;
    m_rects.clear();  // (sin prepare este frame no se hornea nada)
    m_pendingTexels = 0;
}

// Rectangulo de texeles absolutos [ax, ax + w) x [az, az + h) (w, h <= RES): en la textura puede
// dar la vuelta por cada eje, asi que sale en hasta 4 trozos
void GroundCache::addAbsRect(u32 level, i64 ax, i64 az, i64 w, i64 h, const dvec3& camera) {
    if (w <= 0 || h <= 0) return;
    const i64 R = i64(m_res);
    const double sL = m_texel0 * std::exp2(double(level));
    i64 xs[2][3], zs[2][3];  // por trozo: absoluto, en la textura, ancho
    int nx = 0, nz = 0;
    auto split = [&](i64 a, i64 len, i64 (*out)[3], int& n) {
        const i64 s = posMod(a, R);
        const i64 first = std::min(len, R - s);
        out[n][0] = a, out[n][1] = s, out[n][2] = first, ++n;
        if (len > first) out[n][0] = a + first, out[n][1] = 0, out[n][2] = len - first, ++n;
    };
    split(ax, w, xs, nx);
    split(az, h, zs, nz);
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < nz; ++j) {
            Rect r;
            r.level = level;
            r.x = i32(xs[i][1]);
            r.y = i32(zs[j][1]);
            r.w = i32(xs[i][2]);
            r.h = i32(zs[j][2]);
            r.relBase = vec2(float(double(xs[i][0]) * sL - camera.x), float(double(zs[j][0]) * sL - camera.z));
            m_rects.push_back(r);
            m_pendingTexels += u64(r.w) * u64(r.h);
        }
}

void GroundCache::prepare(const dvec3& camera, vec4& params, vec4 offsets[kMaxLevels / 2]) {
    m_rects.clear();
    m_pendingTexels = 0;
    const i64 R = i64(m_res);
    const double extent0 = m_texel0 * double(m_res);
    params = vec4(float(1.0 / extent0), float(m_levelCount), float(1.0 / (double(coveredHalf(m_res)) * m_texel0)), float(1.0 / m_texel0));
    for (u32 l = 0; l < kMaxLevels / 2; ++l) offsets[l] = vec4(0.0f);
    for (u32 l = 0; l < m_levelCount; ++l) {
        const double sL = m_texel0 * std::exp2(double(l));
        const double ext = extent0 * std::exp2(double(l));
        // uv de la camara en la textura del nivel (la vuelta toroidal es la repeticion del muestreador)
        const double ux = camera.x / ext - std::floor(camera.x / ext), uz = camera.z / ext - std::floor(camera.z / ext);
        if (l & 1u) offsets[l / 2].z = float(ux), offsets[l / 2].w = float(uz);
        else offsets[l / 2].x = float(ux), offsets[l / 2].y = float(uz);

        Level& lv = m_levels[l];
        const i64 nlo[2] = {floorDiv(camera.x / sL) - R / 2, floorDiv(camera.z / sL) - R / 2};
        if (!lv.valid || std::abs(nlo[0] - lv.lo[0]) >= R || std::abs(nlo[1] - lv.lo[1]) >= R) {
            addAbsRect(l, nlo[0], nlo[1], R, R, camera);
        } else {
            // columnas que entran (todo el alto nuevo) y filas que entran (todo el ancho nuevo)
            const i64 dx = nlo[0] - lv.lo[0], dz = nlo[1] - lv.lo[1];
            if (dx > 0) addAbsRect(l, lv.lo[0] + R, nlo[1], dx, R, camera);
            else if (dx < 0) addAbsRect(l, nlo[0], nlo[1], -dx, R, camera);
            if (dz > 0) addAbsRect(l, nlo[0], lv.lo[1] + R, R, dz, camera);
            else if (dz < 0) addAbsRect(l, nlo[0], nlo[1], R, -dz, camera);
        }
        lv.lo[0] = nlo[0];
        lv.lo[1] = nlo[1];
        lv.valid = true;
    }
}

void GroundCache::record(VkCommandBuffer cmd, VkDescriptorSet sceneSet) {
    if (m_rects.empty() || !m_pipe) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &sceneSet, 0, nullptr);
    const VkViewport vp{0.0f, 0.0f, float(m_res), float(m_res), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    for (const Rect& r : m_rects) {
        // un render pass por trozo: LOAD/STORE solo dentro de su area
        VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rb.renderPass = m_pass;
        rb.framebuffer = m_fbs[r.level];
        rb.renderArea = {{r.x, r.y}, {u32(r.w), u32(r.h)}};
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        const VkRect2D sc{{r.x, r.y}, {u32(r.w), u32(r.h)}};
        vkCmdSetScissor(cmd, 0, 1, &sc);
        const vec4 push[2] = {vec4(r.relBase, float(r.x), float(r.y)), vec4(float(m_texel0 * std::exp2(double(r.level))), 0.0f, 0.0f, 0.0f)};
        vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
    }
}
} // namespace hz
