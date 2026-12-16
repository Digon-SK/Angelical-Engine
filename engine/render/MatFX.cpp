#include "MatFX.h"
#include "rhi/Device.h"
#include "rhi/Pipeline.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace hz {

namespace {
float hash2(int x, int y) {
    u32 h = u32(x) * 374761393u + u32(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) / 4294967295.0f;
}
float vnoise(float x, float y) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float fx = x - float(ix), fy = y - float(iy);
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const float a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}
float sstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
vec3 mixv(const vec3& a, const vec3& b, float t) { return a + (b - a) * t; }

// Mapas esfericos de 64 px pintados a mano en codigo. (x, y) recorre el disco del mapa: y = +1
// es "arriba" en espacio de camara (cielo), y = -1 el suelo; fuera del disco se repite el borde.
vec3 envTexel(EnvMap m, float x, float y) {
    const float r = std::min(std::sqrt(x * x + y * y), 1.0f);
    const float e = y;  // elevacion aparente
    switch (m) {
    case EnvMap::Sheen: {
        // brillo de cielo frio: cenit gris azulado, franja clara en el horizonte, suelo oscuro
        const vec3 zenith(0.50f, 0.58f, 0.72f), horizon(0.92f, 0.94f, 0.97f), ground(0.10f, 0.10f, 0.11f);
        vec3 c = mixv(horizon, zenith, sstep(0.08f, 0.95f, e));
        // jirones de nube horizontales
        const float cloud = sstep(0.55f, 0.8f, vnoise(x * 3.0f + 7.0f, y * 9.0f)) * sstep(0.1f, 0.4f, e);
        c = mixv(c, vec3(0.95f, 0.96f, 0.98f), cloud * 0.6f);
        c = mixv(ground, c, sstep(-0.10f, 0.02f, e));
        return c * (0.85f + 0.15f * (1.0f - r));
    }
    case EnvMap::Chrome: {
        // acero pulido: cielo casi blanco, linea negra bajo el horizonte, suelo gris con un filo de luz
        vec3 c = mixv(vec3(0.98f), vec3(0.62f, 0.68f, 0.78f), sstep(0.05f, 1.0f, e));
        c *= 1.0f - 0.35f * sstep(0.12f, 0.0f, std::abs(std::abs(x) - 0.55f)) * sstep(0.0f, 0.2f, e);  // marcos oscuros
        const vec3 ground = mixv(vec3(0.22f, 0.21f, 0.20f), vec3(0.85f), sstep(0.05f, 0.0f, std::abs(e + 0.35f)));
        c = mixv(ground, c, sstep(-0.02f, 0.02f, e));
        c = mixv(vec3(0.02f), c, sstep(0.0f, 0.10f, std::abs(e + 0.04f)));  // la linea oscura del horizonte
        return c;
    }
    default: {
        // brillo de barniz: negro con una mancha de luz arriba a la izquierda y otra pequena a la derecha
        auto blob = [&](float cx, float cy, float rad) {
            const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) / rad;
            return std::pow(std::max(1.0f - d, 0.0f), 1.6f);
        };
        const float v = blob(-0.32f, 0.45f, 0.42f) + 0.45f * blob(0.42f, 0.28f, 0.18f) + 0.18f * sstep(0.8f, 1.0f, r) * sstep(-0.2f, 0.5f, y);
        return vec3(std::min(v, 1.0f)) * vec3(0.95f, 0.97f, 1.0f);
    }
    }
}
} // namespace

void MatFXLibrary::init(Device& device) {
    m_device = &device;
    m_table = createBuffer(device, sizeof(vec4) * 4 * kMaxEffects, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUsage::CpuToGpu, "MatFXTable");
    std::memset(m_table.mapped, 0, sizeof(vec4) * 4 * kMaxEffects);
    // entrada 0: sin efecto (capa de relieve y doble pasada a -1)
    vec4* t = static_cast<vec4*>(m_table.mapped);
    t[1] = vec4(0.0f, -1.0f, 0.0f, 0.0f);
    t[2] = vec4(-1.0f, 0.0f, 1.0f, 0.0f);
    vmaFlushAllocation(device.allocator(), m_table.allocation, 0, VK_WHOLE_SIZE);
    createEnvMaps();
}

void MatFXLibrary::createEnvMaps() {
    const u32 n = kEnvSize, layers = u32(EnvMap::Count);
    std::vector<u8> px(size_t(n) * n * 4 * layers);
    for (u32 l = 0; l < layers; ++l)
        for (u32 j = 0; j < n; ++j)
            for (u32 i = 0; i < n; ++i) {
                // la fila 0 es "arriba"
                const float x = (float(i) + 0.5f) / float(n) * 2.0f - 1.0f, y = 1.0f - (float(j) + 0.5f) / float(n) * 2.0f;
                const vec3 c = envTexel(EnvMap(l), x, y);
                u8* p = &px[((size_t(l) * n + j) * n + i) * 4];
                for (int k = 0; k < 3; ++k) p[k] = u8(std::clamp(c[k], 0.0f, 1.0f) * 255.0f + 0.5f);
                p[3] = 255;
            }
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    m_env = createImage(*m_device, {VK_FORMAT_R8G8B8A8_UNORM, n, n, layers, 1, usage, true}, "MatFXEnv");
    m_sampler = createSampler(*m_device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    Buffer staging = createBuffer(*m_device, px.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu, "MatFXStaging");
    std::memcpy(staging.mapped, px.data(), px.size());
    vmaFlushAllocation(m_device->allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
    m_device->immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_env.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 1, layers);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
        r.imageExtent = {n, n, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, m_env.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        imageBarrier(cmd, m_env.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 1, layers);
    });
    destroyBuffer(*m_device, staging);
}

u32 MatFXLibrary::add(const MatFX& fx) {
    if (!m_device || m_count >= kMaxEffects) return 0;
    const u32 id = m_count++;
    m_src.push_back(fx);
    write(id);
    vmaFlushAllocation(m_device->allocator(), m_table.allocation, 0, VK_WHOLE_SIZE);
    return id;
}

void MatFXLibrary::write(u32 id) {
    const MatFX& fx = m_src[id];
    vec4* t = static_cast<vec4*>(m_table.mapped) + id * 4;
    t[0] = vec4(fx.envCoeff * m_scale.x, float(int(fx.envMap)), fx.envFresnel, fx.envReflect ? 1.0f : 0.0f);
    t[1] = vec4(fx.bumpCoeff * m_scale.y, float(fx.bumpLayer), fx.bumpTile, 0.0f);
    t[2] = vec4(float(fx.dualLayer), float(int(fx.dualBlend)), std::max(fx.dualTile, 0.0625f), fx.dualStrength * m_scale.z);
    t[3] = vec4(fx.uvScroll, fx.uvWobble, fx.uvWobbleFreq);
}

void MatFXLibrary::setScale(float env, float bump, float dual) {
    const vec3 s(std::max(env, 0.0f), std::max(bump, 0.0f), std::max(dual, 0.0f));
    if (s == m_scale || !m_device) {
        m_scale = s;
        return;
    }
    // la tabla es memoria visible por la CPU: el cambio llega al siguiente frame (un frame en vuelo
    // puede leer la mezcla; es una herramienta de depuracion)
    m_scale = s;
    for (u32 id = 1; id < m_count; ++id) write(id);
    vmaFlushAllocation(m_device->allocator(), m_table.allocation, 0, VK_WHOLE_SIZE);
}

void MatFXLibrary::shutdown() {
    if (!m_device) return;
    destroyBuffer(*m_device, m_table);
    destroyImage(*m_device, m_env);
    vkDestroySampler(m_device->handle(), m_sampler, nullptr);
    m_device = nullptr;
}
} // namespace hz
