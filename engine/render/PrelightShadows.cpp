#include "PrelightShadows.h"
#include "core/Log.h"
#include "rhi/Device.h"
#include "rhi/Pipeline.h"
#include "world/TerrainGenerator.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/gtc/packing.hpp>

namespace hz {

namespace {
constexpr double kBlendSeconds = 1.5;  // fundido entre el horneado anterior y el nuevo
constexpr u32 kRowsPerJob = 16;
constexpr double kLattice = TerrainGenerator::kSurfaceSpacing;  // rejilla de la superficie dibujada (8 m)

u32 gridSide(u32 level) { return PrelightShadows::kSize + 2 * PrelightShadows::kMargin[level]; }
}  // namespace

double PrelightShadows::now() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count();
}

void PrelightShadows::init(Device& device, std::shared_ptr<const TerrainGenerator> terrain) {
    m_device = &device;
    m_terrain = std::move(terrain);
    m_tex = createImage(device, {VK_FORMAT_R16G16_SFLOAT, kSize, kSize, kLevels * 2, 1,
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, true},
                        "PrelightShadows");
    m_sampler = createSampler(device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    for (u32 l = 0; l < kLevels; ++l)
        m_staging[l] = createBuffer(device, VkDeviceSize(kSize) * kSize * 2 * sizeof(u16), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                    MemoryUsage::CpuToGpu, "PrelightStaging");
    device.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_tex.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 1, kLevels * 2);
    });
    HZ_INFO("Sombras prelight: %u niveles de %ux%u (%.0f m y %.0f m por texel)", kLevels, kSize, kSize, kCell[0], kCell[1]);
}

void PrelightShadows::shutdown() {
    for (Level& L : m_levels) JobSystem::get().wait(L.jobs);
    if (!m_device) return;
    for (Buffer& b : m_staging) destroyBuffer(*m_device, b);
    vkDestroySampler(m_device->handle(), m_sampler, nullptr);
    destroyImage(*m_device, m_tex);
    m_device = nullptr;
}

// ---------------------------------------------------------------------------------------------
void PrelightShadows::update(const dvec3& cam, const vec3& lightIn, bool enabled) {
    m_enabled = enabled;
    if (!enabled || !m_terrain) return;
    const vec3 light = glm::normalize(lightIn);
    const double t = now();
    for (u32 l = 0; l < kLevels; ++l) {
        Level& L = m_levels[l];
        if (L.busy) {
            if (!L.jobs.done()) continue;
            const u32 G = gridSide(l);
            if (L.phase == 0) {  // reticula de 8 m lista: alturas finas + volumenes
                L.phase = 1;
                for (u32 r = 0; r < G; r += kRowsPerJob)
                    JobSystem::get().submit([this, l, r, G] { heightsChunk(l, r, std::min(G, r + kRowsPerJob)); }, &L.jobs, JobPriority::Low);
            } else if (L.phase == 1) {  // alturas listas: marcha hacia la luz
                L.phase = 2;
                const u32 c = G / 2;
                L.refY = double(L.heights[size_t(c) * G + c]);
                for (u32 r = 0; r < kSize; r += kRowsPerJob)
                    JobSystem::get().submit([this, l, r] { marchChunk(l, r, std::min(kSize, r + kRowsPerJob)); }, &L.jobs, JobPriority::Low);
            } else {
                L.busy = false;
                L.ready = true;
            }
            continue;
        }
        if (L.ready) continue;  // esperando a subirse
        // Recalcular si la camara se aleja del centro, si la luz gira o (cerca) cada cierto tiempo
        const double extent = double(kSize) * kCell[l];
        const dvec2 center = L.lastOrigin + dvec2(extent * 0.5);
        const double moved = glm::length(dvec2(cam.x, cam.z) - center);
        const float cosA = glm::dot(light, L.lastLight);
        const float maxAngle = glm::radians(l == 0 ? 1.0f : 1.5f);
        const bool stale = l == 0 && t - L.lastTime > 20.0;  // vegetacion y ciudad que entran por streaming
        if (moved > extent * (l == 0 ? 0.14 : 0.12) || cosA < std::cos(maxAngle) || stale) startJob(l, cam, light);
    }
}

void PrelightShadows::startJob(u32 l, const dvec3& cam, const vec3& light) {
    Level& L = m_levels[l];
    const double cell = kCell[l];
    const double snap = l == 0 ? kLattice : cell;  // los puntos de la rejilla caen en la reticula de la superficie
    const double extent = double(kSize) * cell;
    L.origin = dvec2(std::floor((cam.x - extent * 0.5) / snap) * snap, std::floor((cam.z - extent * 0.5) / snap) * snap);
    L.light = light;
    L.lastOrigin = L.origin;
    L.lastLight = light;
    L.lastTime = now();
    const u32 G = gridSide(l);
    L.heights.assign(size_t(G) * G, 0.0f);
    L.ground.assign(size_t(G) * G, 0.0f);
    L.result.assign(size_t(kSize) * kSize * 2, 0);
    L.occluders.clear();
    if (l == 0) {
        const double g0x = L.origin.x - kMargin[l] * cell, g0z = L.origin.y - kMargin[l] * cell;
        for (const Provider& p : m_providers) p(g0x, g0z, g0x + (G - 1) * cell, g0z + (G - 1) * cell, L.occluders);
    }
    L.busy = true;
    if (l == 0) {
        // reticula de 8 m que cubre la rejilla (las alturas finas se interpolan como la superficie)
        const u32 n = u32(std::ceil((G - 1) * cell / kLattice)) + 2;
        L.lattice.assign(size_t(n) * n, 0.0f);
        L.phase = 0;
        const dvec2 o(L.origin.x - kMargin[l] * cell, L.origin.y - kMargin[l] * cell);
        for (u32 r = 0; r < n; r += kRowsPerJob)
            JobSystem::get().submit(
                [this, l, r, n, o] {
                    Level& LL = m_levels[l];
                    for (u32 z = r; z < std::min(n, r + kRowsPerJob); ++z)
                        for (u32 x = 0; x < n; ++x)
                            LL.lattice[size_t(z) * n + x] = m_terrain->fieldHeight(o.x + x * kLattice, o.y + z * kLattice);
                },
                &L.jobs, JobPriority::Low);
    } else {
        L.phase = 1;
        for (u32 r = 0; r < G; r += kRowsPerJob)
            JobSystem::get().submit([this, l, r, G] { heightsChunk(l, r, std::min(G, r + kRowsPerJob)); }, &L.jobs, JobPriority::Low);
    }
}

// Alturas de la rejilla: superficie del terreno (la misma triangulacion que se dibuja) y, en el
// nivel cercano, los volumenes de edificios, copas y rocas
void PrelightShadows::heightsChunk(u32 l, u32 r0, u32 r1) {
    Level& L = m_levels[l];
    const u32 G = gridSide(l);
    const double cell = kCell[l];
    const dvec2 g0(L.origin.x - kMargin[l] * cell, L.origin.y - kMargin[l] * cell);
    if (l == 0) {
        const u32 n = u32(std::sqrt(double(L.lattice.size())) + 0.5);
        const double baseX = std::floor(g0.x / kLattice), baseZ = std::floor(g0.y / kLattice);
        for (u32 z = r0; z < r1; ++z) {
            for (u32 x = 0; x < G; ++x) {
                const double wx = g0.x + x * cell, wz = g0.y + z * cell;
                const double cx = std::floor(wx / kLattice), cz = std::floor(wz / kLattice);
                const float fx = float(wx / kLattice - cx), fz = float(wz / kLattice - cz);
                const u32 ix = u32(cx - baseX), iz = u32(cz - baseZ);
                const float h00 = L.lattice[size_t(iz) * n + ix], h10 = L.lattice[size_t(iz) * n + ix + 1];
                const float h01 = L.lattice[size_t(iz + 1) * n + ix], h11 = L.lattice[size_t(iz + 1) * n + ix + 1];
                float h;  // misma diagonal que TerrainGenerator::height y el indice del terreno
                if (((i64(cx) + i64(cz)) & 1) != 0)
                    h = fx + fz <= 1.0f ? h00 + (h10 - h00) * fx + (h01 - h00) * fz : h11 + (h01 - h11) * (1.0f - fx) + (h10 - h11) * (1.0f - fz);
                else
                    h = fx >= fz ? h00 + (h10 - h00) * fx + (h11 - h10) * fz : h00 + (h01 - h00) * fz + (h11 - h01) * fx;
                L.heights[size_t(z) * G + x] = h;
                L.ground[size_t(z) * G + x] = h;
            }
        }
        // volumenes
        const double zMin = g0.y + r0 * cell, zMax = g0.y + (r1 - 1) * cell;
        for (const ShadowOccluder& o : L.occluders) {
            const double rad = double(glm::length(o.half));
            if (o.center.y + rad < zMin || o.center.y - rad > zMax) continue;
            const i32 xa = std::max(0, i32(std::floor((o.center.x - rad - g0.x) / cell)));
            const i32 xb = std::min(i32(G) - 1, i32(std::ceil((o.center.x + rad - g0.x) / cell)));
            const i32 za = std::max(i32(r0), i32(std::floor((o.center.y - rad - g0.y) / cell)));
            const i32 zb = std::min(i32(r1) - 1, i32(std::ceil((o.center.y + rad - g0.y) / cell)));
            for (i32 z = za; z <= zb; ++z) {
                for (i32 x = xa; x <= xb; ++x) {
                    const float dx = float(g0.x + x * cell - o.center.x), dz = float(g0.y + z * cell - o.center.y);
                    const float lx = (o.cosYaw * dx - o.sinYaw * dz) / std::max(o.half.x, 0.01f);
                    const float lz = (o.sinYaw * dx + o.cosYaw * dz) / std::max(o.half.y, 0.01f);
                    float h;
                    if (o.round) {
                        const float q = lx * lx + lz * lz;
                        if (q > 1.0f) continue;
                        h = o.base + (o.top - o.base) * std::sqrt(1.0f - q);
                    } else {
                        if (std::abs(lx) > 1.0f || std::abs(lz) > 1.0f) continue;
                        h = o.top;
                    }
                    float& dst = L.heights[size_t(z) * G + x];
                    dst = std::max(dst, h);
                }
            }
        }
    } else {
        for (u32 z = r0; z < r1; ++z)
            for (u32 x = 0; x < G; ++x)
                L.ground[size_t(z) * G + x] = L.heights[size_t(z) * G + x] = m_terrain->fieldHeight(g0.x + x * cell, g0.y + z * cell);
    }
}

// Oclusion del cielo a ras de suelo en un texel: horizonte en 8 direcciones sobre el campo de alturas
// (terreno + edificios + copas) medido contra el plano del terreno, mas el "techo" si el punto queda
// bajo un volumen (alero, copa). Cerca: 12 m alrededor (pie de muros, callejones, sotobosque);
// lejos: 72 m (gargantas y fondos de valle). La lee el vertex shader (prelight de vertice).
float PrelightShadows::skyOcclusion(u32 l, u32 gx, u32 gz) const {
    const Level& L = m_levels[l];
    const u32 G = gridSide(l);
    const float cell = kCell[l];
    const float* H = L.heights.data();
    const float* Gd = L.ground.data();
    const size_t c = size_t(gz) * G + gx;
    const float hg = Gd[c];
    // pendiente del terreno (una ladera uniforme no se oscurece: de eso se encarga el ambiente)
    const float sx = (Gd[c + 1] - Gd[c - 1]) / (2.0f * cell), sz = (Gd[c + G] - Gd[c - G]) / (2.0f * cell);
    const int steps = l == 0 ? 6 : 3;
    static const int dirs[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    float occ = 0.0f;
    for (const auto& d : dirs) {
        float best = 0.0f;
        for (int k = 1; k <= steps; ++k) {
            const i32 x = i32(gx) + d[0] * k, z = i32(gz) + d[1] * k;
            const float run = cell * float(k);
            const float dist = run * ((d[0] && d[1]) ? 1.4142f : 1.0f);
            const float plane = (sx * float(d[0]) + sz * float(d[1])) * run;
            const float t = (H[size_t(z) * G + u32(x)] - hg - plane - 0.3f) / dist;
            // lo cercano pesa mas: el pie del muro se hunde, el centro de la calle respira
            const float fall = 1.0f - 0.55f * float(k - 1) / float(steps);
            if (t > 0.0f) best = std::max(best, t / std::sqrt(1.0f + t * t) * fall);
        }
        occ += best;
    }
    occ = occ / 8.0f * (l == 0 ? 1.5f : 1.6f);
    if (l == 0) occ += 0.6f * glm::smoothstep(0.8f, 3.0f, H[c] - hg);  // bajo un alero o una copa
    return std::clamp(occ, 0.0f, 1.0f);
}

// Marcha hacia la luz: altura de luz = altura propia + lo que sobresale el obstaculo mas alto por
// encima de la recta que sube hacia el sol (negativo: margen hasta la sombra)
void PrelightShadows::marchChunk(u32 l, u32 r0, u32 r1) {
    Level& L = m_levels[l];
    const u32 G = gridSide(l), M = kMargin[l];
    const float cell = kCell[l];
    const float horiz = std::sqrt(L.light.x * L.light.x + L.light.z * L.light.z);
    const float elev = std::max(L.light.y, 0.03f);
    const vec2 dir = horiz > 1e-4f ? vec2(L.light.x, L.light.z) / horiz : vec2(0.0f);
    const float rise = horiz > 1e-4f ? cell * elev / horiz : 1e6f;  // subida de la recta por texel recorrido
    float hMax = -1e30f;
    for (float h : L.heights) hMax = std::max(hMax, h);
    const float* H = L.heights.data();
    auto sample = [&](float x, float z) {
        x = std::clamp(x, 0.0f, float(G - 1) - 0.001f);
        z = std::clamp(z, 0.0f, float(G - 1) - 0.001f);
        const u32 ix = u32(x), iz = u32(z);
        const float fx = x - float(ix), fz = z - float(iz);
        const float* p = H + size_t(iz) * G + ix;
        return (p[0] * (1.0f - fx) + p[1] * fx) * (1.0f - fz) + (p[G] * (1.0f - fx) + p[G + 1] * fx) * fz;
    };
    const float floorS = l == 0 ? -30.0f : -200.0f;
    for (u32 i = r0; i < r1; ++i) {
        for (u32 k = 0; k < kSize; ++k) {
            const u32 gx = k + M, gz = i + M;
            const float h0 = H[size_t(gz) * G + gx];
            float S = floorS;
            if (horiz > 1e-4f) {
                for (u32 s = 1; s <= M; ++s) {
                    const float climb = float(s) * rise;
                    if (climb > hMax - h0 + 1.0f) break;  // ya nada puede asomar por encima de la recta
                    S = std::max(S, sample(float(gx) + dir.x * float(s), float(gz) + dir.y * float(s)) - h0 - climb);
                }
            }
            const float lit = h0 + S;
            const size_t o = (size_t(i) * kSize + k) * 2;
            L.result[o] = glm::packHalf1x16(float(double(lit) - L.refY));
            L.result[o + 1] = glm::packHalf1x16(skyOcclusion(l, gx, gz));
        }
    }
}

// ---------------------------------------------------------------------------------------------
void PrelightShadows::recordUploads(VkCommandBuffer cmd, u64 frameNumber, u32 framesInFlight) {
    if (!m_device) return;
    const double t = now();
    for (u32 l = 0; l < kLevels; ++l) {
        Level& L = m_levels[l];
        if (!L.ready) continue;
        if (L.everUploaded && (frameNumber < L.lastUploadFrame + framesInFlight || t - L.blendStart < kBlendSeconds)) continue;
        const int slot = L.everUploaded ? 1 - L.current : 0;
        std::memcpy(m_staging[l].mapped, L.result.data(), L.result.size() * sizeof(u16));
        vmaFlushAllocation(m_device->allocator(), m_staging[l].allocation, 0, VK_WHOLE_SIZE);
        const u32 layer = l * 2 + u32(slot);
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = m_tex.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
        r.imageExtent = {kSize, kSize, 1};
        vkCmdCopyBufferToImage(cmd, m_staging[l].buffer, m_tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &b);
        L.slots[slot] = {true, L.origin, L.refY};
        L.current = slot;
        L.blendStart = L.everUploaded ? t : -1e9;  // la primera vez aparece sin fundido
        L.everUploaded = true;
        L.lastUploadFrame = frameNumber;
        L.ready = false;
    }
}

void PrelightShadows::fillUniforms(const dvec3& cam, vec4 layers[4], vec4& mix) const {
    const double t = now();
    mix = vec4(0.0f, 0.0f, m_enabled ? 1.0f : 0.0f, 0.0f);
    for (u32 l = 0; l < kLevels; ++l) {
        const Level& L = m_levels[l];
        for (u32 s = 0; s < 2; ++s) {
            const Slot& S = L.slots[s];
            vec4& u = layers[l * 2 + s];
            if (!m_enabled || !S.valid) {
                u = vec4(0.0f);
                continue;
            }
            // el texel i esta centrado en origin + i*cell: la textura empieza medio texel antes
            const double half = 0.5 * kCell[l];
            u = vec4(float(S.origin.x - half - cam.x), float(S.origin.y - half - cam.z), float(1.0 / (double(kSize) * kCell[l])),
                     float(S.refY - cam.y));
        }
        const float w = float(std::clamp((t - L.blendStart) / kBlendSeconds, 0.0, 1.0));
        mix[l] = L.current == 1 ? w : 1.0f - w;  // peso del hueco 1
    }
}
} // namespace hz
