#include "TerrainSystem.h"
#include "render/RenderSettings.h"
#include "rhi/Device.h"
#include <algorithm>
#include <cstring>

namespace hz {

bool TerrainSystem::init(Device& device, std::shared_ptr<const TerrainGenerator> generator, const RenderSettings& settings,
                         u32 framesInFlight) {
    m_device = &device;
    m_generator = std::move(generator);
    m_framesInFlight = framesInFlight;
    m_capacity = u32(std::max(256, settings.maxTerrainNodes));
    m_uploadBudget = u32(std::max(1, settings.terrainUploadsPerFrame));

    const VkDeviceSize nodeBytes = sizeof(TerrainVertex) * kTerrainVertsPerNode;
    m_vertexPool = createBuffer(device, nodeBytes * m_capacity,
                                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::GpuOnly,
                                "TerrainVertexPool");
    m_freeSlots.resize(m_capacity);
    for (u32 i = 0; i < m_capacity; ++i) m_freeSlots[i] = m_capacity - 1 - i;

    m_staging.resize(framesInFlight);
    m_copies.resize(framesInFlight);
    m_indexCopies.resize(framesInFlight);
    const VkDeviceSize idxBytes = sizeof(u16) * kTerrainMaxIndices;
    for (auto& s : m_staging)
        s = createBuffer(device, (nodeBytes + idxBytes) * m_uploadBudget, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu,
                         "TerrainStaging");
    // Indices por nodo (triangulacion adaptativa): un tramo fijo de kTerrainMaxIndices por slot
    m_indexPool = createBuffer(device, idxBytes * m_capacity, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               MemoryUsage::GpuOnly, "TerrainIndexPool");
    HZ_INFO("Terreno: pool de %u nodos (%.1f MB), hasta %u indices por nodo (RTIN)", m_capacity,
            double((nodeBytes + idxBytes) * m_capacity) / (1024.0 * 1024.0), kTerrainMaxIndices);
    return true;
}

void TerrainSystem::shutdown() {
    JobSystem::get().wait(m_jobs);
    if (!m_device) return;
    destroyBuffer(*m_device, m_vertexPool);
    destroyBuffer(*m_device, m_indexPool);
    for (auto& s : m_staging) destroyBuffer(*m_device, s);
    m_staging.clear();
    m_entries.clear();
}

void TerrainSystem::generateNode(const TerrainNodeKey& key, GenResult& out) const {
    const u32 N = kTerrainGridN;
    const u32 B = 2;      // borde: normales (1 celda) y oclusion ambiental horneada (2 celdas)
    const u32 S = N + 2 * B;
    const double size = nodeSize(key.lod);
    const double spacing = size / double(N - 1);
    const double ox = double(key.x) * size, oz = double(key.z) * size;
    const TerrainGenerator& gen = *m_generator;

    std::vector<float> h(S * S);
    for (u32 z = 0; z < S; ++z)
        for (u32 x = 0; x < S; ++x)
            h[z * S + x] = gen.fieldHeight(ox + (double(x) - double(B)) * spacing, oz + (double(z) - double(B)) * spacing);

    out.key = key;
    out.vertices.resize(kTerrainVertsPerNode);
    out.minH = 1e30f;
    out.maxH = -1e30f;
    const float inv2s = float(1.0 / (2.0 * spacing));
    for (u32 z = 0; z < N; ++z) {
        for (u32 x = 0; x < N; ++x) {
            u32 c = (z + B) * S + (x + B);
            float hc = h[c];
            vec3 n = glm::normalize(vec3((h[c - 1] - h[c + 1]) * inv2s, 1.0f, (h[c - S] - h[c + S]) * inv2s));
            // Prelight: oclusion ambiental del vertice (horizonte en 8 direcciones a 1 y 2 celdas).
            // Hondonadas, pies de ladera y fondos de canal se oscurecen; crestas y llanos no. Se
            // interpola por triangulo como la luz de vertice (bordes angulares de PS2).
            float occ = 0.0f;
            const int dirs[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
            for (const auto& d : dirs) {
                float best = 0.0f;
                for (int k = 1; k <= 2; ++k) {
                    const int sx = int(x + B) + d[0] * k, sz = int(z + B) + d[1] * k;
                    const float dist = float(spacing) * float(k) * ((d[0] && d[1]) ? 1.4142f : 1.0f);
                    // relativo al plano tangente: una ladera uniforme no se oscurece (de eso ya se
                    // encarga el ambiente hemisferico); solo lo concavo
                    const float plane = -(n.x * float(d[0]) + n.z * float(d[1])) / n.y * float(spacing) * float(k);
                    const float t = (h[u32(sz) * S + u32(sx)] - hc - plane) / dist;
                    best = std::max(best, t / std::sqrt(1.0f + t * t));  // seno del angulo de horizonte
                }
                occ += best;
            }
            occ = std::clamp(occ / 8.0f * 2.2f, 0.0f, 1.0f);
            TerrainMaterial m = gen.material(ox + x * spacing, oz + z * spacing, hc, n);
            TerrainVertex& v = out.vertices[z * N + x];
            v.gx = u16(x);
            v.gz = u16(z | (u32(occ * 255.0f + 0.5f) << 8));  // byte alto = oclusion ambiental
            v.height = hc;
            u32 oct = packNormalOct16(n);
            v.nx = i16(oct & 0xFFFF);
            v.nz = i16(oct >> 16);
            v.material[0] = u8(std::clamp(m.rock, 0.0f, 1.0f) * 255.0f + 0.5f);
            v.material[1] = u8(std::clamp(m.snow, 0.0f, 1.0f) * 255.0f + 0.5f);
            v.material[2] = u8(std::clamp(m.sand, 0.0f, 1.0f) * 255.0f + 0.5f);
            v.material[3] = u8(std::clamp(m.moisture, 0.0f, 1.0f) * 255.0f + 0.5f);
            out.minH = std::min(out.minH, hc);
            out.maxH = std::max(out.maxH, hc);
        }
    }
    // Faldones: copias de los bordes marcadas con el bit 15 (el shader las baja)
    auto edge = [&](u32 e, u32 i) -> u32 {
        switch (e) {
        case 0: return i;
        case 1: return (N - 1) * N + i;
        case 2: return i * N;
        default: return i * N + (N - 1);
        }
    };
    for (u32 e = 0; e < 4; ++e) {
        for (u32 i = 0; i < N; ++i) {
            TerrainVertex v = out.vertices[edge(e, i)];
            v.gx |= 0x8000;
            out.vertices[N * N + e * N + i] = v;
        }
    }

    // ---- Triangulacion adaptativa (RTIN, triangulos rectangulos que se parten por la hipotenusa).
    // Error de cada vertice = cuanto se aleja de la recta entre los extremos de la hipotenusa que
    // lo crea, propagado desde sus hijos (la malla queda sin grietas). Solo se parte donde ese error
    // pasa del umbral: las llanuras quedan con triangulos grandes y las cimas, crestas y cortados
    // conservan sus vertices. A pleno detalle da la rejilla de diagonales en tablero que usa
    // TerrainGenerator::height.
    const u32 T = N - 1;
    auto H = [&](u32 x, u32 z) { return h[(z + B) * S + (x + B)]; };
    std::vector<float> err(N * N, 0.0f);
    {
        struct Tri { u8 ax, az, bx, bz, cx, cz; };
        // recorrido en anchura de todos los triangulos (hijos despues que padres): se recorre al reves
        std::vector<Tri> all;
        all.reserve(2 * T * T * 2);
        all.push_back({0, 0, u8(T), u8(T), u8(T), 0});
        all.push_back({u8(T), u8(T), 0, 0, 0, u8(T)});
        for (size_t i = 0; i < all.size(); ++i) {
            const Tri t = all[i];
            if (std::abs(int(t.ax) - int(t.cx)) + std::abs(int(t.az) - int(t.cz)) <= 1) continue;
            const u8 mx = u8((t.ax + t.bx) >> 1), mz = u8((t.az + t.bz) >> 1);
            all.push_back({t.cx, t.cz, t.ax, t.az, mx, mz});
            all.push_back({t.bx, t.bz, t.cx, t.cz, mx, mz});
        }
        for (size_t i = all.size(); i-- > 0;) {
            const Tri t = all[i];
            if (std::abs(int(t.ax) - int(t.cx)) + std::abs(int(t.az) - int(t.cz)) <= 1) continue;
            const u32 mx = (t.ax + t.bx) >> 1, mz = (t.az + t.bz) >> 1;
            float e = std::abs((H(t.ax, t.az) + H(t.bx, t.bz)) * 0.5f - H(mx, mz));
            // hijos: puntos medios de las dos hipotenusas nuevas
            const u32 lx = (t.cx + t.ax) >> 1, lz = (t.cz + t.az) >> 1, rx = (t.bx + t.cx) >> 1, rz = (t.bz + t.cz) >> 1;
            if (std::abs(int(t.cx) - int(mx)) + std::abs(int(t.cz) - int(mz)) > 1)  // los hijos tambien se parten
                e = std::max({e, err[lz * N + lx], err[rz * N + rx]});
            float& dst = err[mz * N + mx];
            dst = std::max(dst, e);
        }
    }
    // umbral: casi exacto en LOD0 (el jugador pisa esta superficie), proporcional a la separacion despues
    const float eps = key.lod == 0 ? 0.05f : float(spacing) * 0.06f;
    std::vector<u8> used(N * N, 0);
    out.indices.clear();
    out.indices.reserve(kTerrainMaxIndices);
    struct Emit { u32 a, b, c; };
    std::vector<Emit> tris;
    tris.reserve(T * T * 2);
    auto process = [&](auto&& self, u32 ax, u32 az, u32 bx, u32 bz, u32 cx, u32 cz) -> void {
        const u32 mx = (ax + bx) >> 1, mz = (az + bz) >> 1;
        if (u32(std::abs(int(ax) - int(cx)) + std::abs(int(az) - int(cz))) > 1 && err[mz * N + mx] > eps) {
            self(self, cx, cz, ax, az, mx, mz);
            self(self, bx, bz, cx, cz, mx, mz);
            return;
        }
        u32 ia = az * N + ax, ib = bz * N + bx, ic = cz * N + cx;
        // mismo sentido de giro que la rejilla original (cara frontal hacia +Y con el culling actual)
        const int cr = (int(bx) - int(ax)) * (int(cz) - int(az)) - (int(bz) - int(az)) * (int(cx) - int(ax));
        if (cr > 0) std::swap(ib, ic);
        tris.push_back({ia, ib, ic});
        used[ia] = used[ib] = used[ic] = 1;
    };
    process(process, 0, 0, T, T, T, 0);
    process(process, T, T, 0, 0, 0, T);
    for (const Emit& t : tris) out.indices.insert(out.indices.end(), {u16(t.a), u16(t.b), u16(t.c)});
    // Faldones solo entre los vertices de borde que usa la malla (si no, sobresaldrian como muros)
    for (u32 e = 0; e < 4; ++e) {
        u32 prev = ~0u;
        for (u32 i = 0; i < N; ++i) {
            if (!used[edge(e, i)]) continue;
            if (prev != ~0u) {
                const u16 a = u16(edge(e, prev)), b = u16(edge(e, i));
                const u16 sa = u16(N * N + e * N + prev), sb = u16(N * N + e * N + i);
                out.indices.insert(out.indices.end(), {a, b, sb, a, sb, sa});
                out.indices.insert(out.indices.end(), {a, sb, b, a, sa, sb});
            }
            prev = i;
        }
    }

    // ---- Error frente a la superficie de referencia (la rejilla de 8 m de LOD0): se muestrea la
    // malla simplificada en una rejilla hasta 4 veces mas fina y se compara con el campo de alturas.
    // Es lo que decide si el nodo se divide: un pico que la malla pierde da un error grande.
    float maxErr = 0.0f;
    {
        const u32 f = key.lod == 0 ? 1u : std::min(4u, 1u << key.lod);
        const u32 M = T * f + 1;
        std::vector<float> mesh(M * M, 0.0f);
        const float invF = 1.0f / float(f);
        for (const Emit& t : tris) {
            const float x0 = float(t.a % N), z0 = float(t.a / N), x1 = float(t.b % N), z1 = float(t.b / N), x2 = float(t.c % N),
                        z2 = float(t.c / N);
            const float h0 = H(t.a % N, t.a / N), h1 = H(t.b % N, t.b / N), h2 = H(t.c % N, t.c / N);
            const float den = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2);
            if (std::abs(den) < 1e-6f) continue;
            const u32 sx0 = u32(std::min({x0, x1, x2}) * float(f)), sx1 = u32(std::max({x0, x1, x2}) * float(f));
            const u32 sz0 = u32(std::min({z0, z1, z2}) * float(f)), sz1 = u32(std::max({z0, z1, z2}) * float(f));
            for (u32 sz = sz0; sz <= sz1; ++sz) {
                for (u32 sx = sx0; sx <= sx1; ++sx) {
                    const float px = float(sx) * invF, pz = float(sz) * invF;
                    const float w0 = ((z1 - z2) * (px - x2) + (x2 - x1) * (pz - z2)) / den;
                    const float w1 = ((z2 - z0) * (px - x2) + (x0 - x2) * (pz - z2)) / den;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                    mesh[sz * M + sx] = w0 * h0 + w1 * h1 + w2 * h2;
                }
            }
        }
        const double fs = spacing / double(f);
        for (u32 sz = 0; sz < M; ++sz) {
            for (u32 sx = 0; sx < M; ++sx) {
                float ref;
                if (sx % f == 0 && sz % f == 0) ref = H(sx / f, sz / f);
                else ref = gen.fieldHeight(ox + double(sx) * fs, oz + double(sz) * fs);
                maxErr = std::max(maxErr, std::abs(ref - mesh[sz * M + sx]));
            }
        }
    }
    out.error = maxErr;
    out.minH -= float(spacing);  // margen por los faldones
}

bool TerrainSystem::isResident(const TerrainNodeKey& key) {
    auto it = m_entries.find(key);
    return it != m_entries.end() && it->second.state == State::Resident;
}

void TerrainSystem::request(const TerrainNodeKey& key, float priority) {
    auto it = m_entries.find(key);
    if (it != m_entries.end()) return;  // ya pedido o residente
    m_requests.push_back({priority, key});
}

// Seleccion del detalle con presupuesto: se parte de las raices y se divide siempre el nodo cuyo
// error proyectado en pantalla es mayor, hasta que el error cae por debajo de terrain_error_px o se
// agota el presupuesto de triangulos. El detalle va primero a las siluetas que mas cambian
// (montanas, cortados) y las llanuras se quedan con nodos grandes. Cerca del jugador y en las
// zonas de detalle (ciudades) se divide siempre por distancia.
void TerrainSystem::selectTree(const dvec3& cam, u64 frame, const RenderSettings& s) {
    struct Cand {
        float prio;
        TerrainNodeKey key;
        bool operator<(const Cand& o) const { return prio < o.prio; }
    };
    auto distTo = [&](const TerrainNodeKey& k, float minH, float maxH) {
        const double size = nodeSize(k.lod), x0 = k.x * size, z0 = k.z * size;
        const double dx = std::max({x0 - cam.x, 0.0, cam.x - (x0 + size)});
        const double dz = std::max({z0 - cam.z, 0.0, cam.z - (z0 + size)});
        const double dy = std::max({double(minH) - cam.y, 0.0, cam.y - double(maxH)});
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };
    auto inDetail = [&](const TerrainNodeKey& k) {
        const double size = nodeSize(k.lod), x0 = k.x * size, z0 = k.z * size;
        for (const dvec3& r : m_detailRegions) {
            const double cx = std::clamp(r.x, x0, x0 + size), cz = std::clamp(r.y, z0, z0 + size);
            if ((cx - r.x) * (cx - r.x) + (cz - r.y) * (cz - r.y) < r.z * r.z) return true;
        }
        return false;
    };
    constexpr float kForced = 1e30f;
    // prioridad de division: forzada (cerca / ciudad) o error en pixeles; < 0 = no hace falta
    auto splitPriority = [&](const TerrainNodeKey& k, const Entry& e) {
        if (k.lod == 0) return -1.0f;
        const double dist = distTo(k, e.minH, e.maxH);
        if (dist < s.terrainNearFull) return kForced;
        if (inDetail(k) && dist < nodeSize(k.lod) * s.lodDistanceFactor) return kForced;
        const float px = e.error * m_projScale / float(std::max(dist, 1.0));
        const bool was = m_splitPrev.count(k) != 0;
        const float thr = s.terrainErrorPx * (was ? 0.7f : 1.0f);
        if (px <= thr) return -1.0f;
        return was ? px * 1.25f : px;  // histeresis tambien frente al presupuesto
    };
    auto children = [](const TerrainNodeKey& k, TerrainNodeKey out[4]) {
        out[0] = {k.x * 2, k.z * 2, k.lod - 1};
        out[1] = {k.x * 2 + 1, k.z * 2, k.lod - 1};
        out[2] = {k.x * 2, k.z * 2 + 1, k.lod - 1};
        out[3] = {k.x * 2 + 1, k.z * 2 + 1, k.lod - 1};
    };

    std::vector<Cand> heap;
    std::vector<TerrainNodeKey> leaves;
    i64 tris = 0, planned = 0;  // planned: lo que anadiran las divisiones cuyos hijos se estan generando
    const i64 budget = i64(std::max(1000, s.terrainTriangleBudget));
    const size_t nodeCap = size_t(std::max<u32>(64, m_capacity / 2));
    auto push = [&](const TerrainNodeKey& k) {
        Entry& e = m_entries.find(k)->second;
        e.lastUsed = frame;
        tris += e.indexCount / 3;
        heap.push_back({splitPriority(k, e), k});
        std::push_heap(heap.begin(), heap.end());
    };

    const double rootSize = nodeSize(kMaxLod);
    const i32 minX = i32(std::floor((cam.x - s.viewDistance) / rootSize)), maxX = i32(std::floor((cam.x + s.viewDistance) / rootSize));
    const i32 minZ = i32(std::floor((cam.z - s.viewDistance) / rootSize)), maxZ = i32(std::floor((cam.z + s.viewDistance) / rootSize));
    for (i32 z = minZ; z <= maxZ; ++z) {
        for (i32 x = minX; x <= maxX; ++x) {
            const TerrainNodeKey k{x, z, kMaxLod};
            if (distTo(k, m_generator->params().minHeight, m_generator->params().maxHeight) > s.viewDistance) continue;
            if (isResident(k)) push(k);
            else request(k, -1e9f);  // las raices sin cargar van primero
        }
    }

    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end());
        const Cand c = heap.back();
        heap.pop_back();
        const bool forced = c.prio >= kForced;
        const bool fits = tris + planned < budget && heap.size() + leaves.size() + 4 <= nodeCap;
        if (c.prio < 0.0f || (!forced && !fits)) {
            leaves.push_back(c.key);
            continue;
        }
        TerrainNodeKey ch[4];
        children(c.key, ch);
        bool all = true;
        for (const TerrainNodeKey& k : ch) {
            if (isResident(k)) continue;
            all = false;
            request(k, forced ? -1e8f : -c.prio);  // lo que mas error tiene se genera antes
        }
        if (!all) {
            planned += 3 * i64(m_entries.find(c.key)->second.indexCount / 3);
            leaves.push_back(c.key);
            continue;
        }
        m_splitNow.insert(c.key);
        tris -= m_entries.find(c.key)->second.indexCount / 3;
        for (const TerrainNodeKey& k : ch) push(k);
    }

    for (const TerrainNodeKey& k : leaves) {
        const Entry& e = m_entries.find(k)->second;
        const double size = nodeSize(k.lod);
        m_selected.push_back({dvec3(k.x * size, 0.0, k.z * size), float(size), e.minH, e.maxH, e.slot, k.lod, e.indexCount});
        m_selectedKeys.push_back(k);
    }
}

u32 TerrainSystem::allocateSlot(u64 frame) {
    if (m_freeSlots.empty()) {
        // Expulsa los nodos menos usados que la GPU ya no puede estar leyendo
        std::vector<std::pair<u64, TerrainNodeKey>> candidates;
        for (auto& [k, e] : m_entries)
            if (e.state == State::Resident && e.lastUsed + m_framesInFlight + 1 < frame) candidates.push_back({e.lastUsed, k});
        if (candidates.empty()) return ~0u;
        size_t evict = std::min<size_t>(candidates.size(), 64);
        std::partial_sort(candidates.begin(), candidates.begin() + evict, candidates.end(),
                          [](auto& a, auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < evict; ++i) {
            auto it = m_entries.find(candidates[i].second);
            m_freeSlots.push_back(it->second.slot);
            m_entries.erase(it);
        }
    }
    u32 slot = m_freeSlots.back();
    m_freeSlots.pop_back();
    return slot;
}

void TerrainSystem::update(const dvec3& cam, u64 frame, const RenderSettings& s, float projScale) {
    m_frame = frame;
    m_projScale = projScale;
    m_selected.clear();
    m_selectedKeys.clear();
    m_requests.clear();
    m_splitNow.clear();

    selectTree(cam, frame, s);
    std::swap(m_splitPrev, m_splitNow);
    updateFades(s);

    // Lanza trabajos de generacion por orden de prioridad
    std::sort(m_requests.begin(), m_requests.end(), [](auto& a, auto& b) { return a.first < b.first; });
    const i32 maxInFlight = i32(JobSystem::get().workerCount() * 3 + 2);
    for (auto& [prio, key] : m_requests) {
        if (m_inFlight.load() >= maxInFlight) break;
        if (m_entries.count(key)) continue;
        m_entries[key] = Entry{State::Pending};
        m_inFlight.fetch_add(1);
        JobSystem::get().submit(
            [this, key] {
                auto result = std::make_unique<GenResult>();
                generateNode(key, *result);
                std::lock_guard lock(m_doneMutex);
                m_done.push_back(std::move(result));
                m_inFlight.fetch_sub(1);
            },
            &m_jobs, JobPriority::Low);
    }

    m_stats.selected = u32(m_selected.size());
    m_stats.pending = u32(std::max(0, m_inFlight.load()));
    m_stats.capacity = m_capacity;
    m_stats.resident = m_capacity - u32(m_freeSlots.size());
}

// Fundido entre niveles con tramado: lo que entra aparece y lo que sale se sigue dibujando hasta
// desaparecer, con el mismo progreso. Al dividir un nodo, padre (sale) e hijos (entran) empiezan a
// la vez y se reparten los pixeles con un patron de Bayer complementario: sin huecos ni doble
// dibujo donde coinciden. Si un nodo da la vuelta a mitad, el fundido sigue desde donde iba.
void TerrainSystem::updateFades(const RenderSettings& s) {
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_clock0).count();
    const double T = std::max(0.0, double(s.terrainLodFade));
    std::unordered_set<TerrainNodeKey, TerrainNodeKeyHash> visible;
    visible.reserve(m_selectedKeys.size() * 2);
    for (size_t i = 0; i < m_selected.size(); ++i) {
        const TerrainNodeKey& k = m_selectedKeys[i];
        visible.insert(k);
        if (T <= 0.0) continue;
        auto f = m_fades.find(k);
        if (!m_visiblePrev.count(k)) {
            double start = now;
            if (f != m_fades.end() && !f->second.in) {  // estaba saliendo: invierte en el punto donde iba
                const double p = std::clamp((now - f->second.start) / T, 0.0, 1.0);
                start = now - (1.0 - p) * T;
            }
            Fade& nf = m_fades[k];
            nf.start = start;
            nf.in = true;
            f = m_fades.find(k);
        }
        if (f == m_fades.end()) continue;
        const float t = float(std::clamp((now - f->second.start) / T, 0.0, 1.0));
        if (t >= 1.0f) {
            m_fades.erase(f);
            continue;
        }
        m_selected[i].fade = t;
        m_selected[i].fadeDir = 1.0f;
        f->second.node = m_selected[i];
    }
    if (T > 0.0) {
        for (const TerrainNodeKey& k : m_visiblePrev) {
            if (visible.count(k)) continue;
            auto e = m_entries.find(k);
            if (e == m_entries.end() || e->second.state != State::Resident) {
                m_fades.erase(k);
                continue;
            }
            // empieza a salir (si estaba entrando, desde lo que ya se veia)
            auto f = m_fades.find(k);
            double start = now;
            if (f != m_fades.end() && f->second.in) start = now - (1.0 - double(f->second.node.fade)) * T;
            const size_t size = size_t(nodeSize(k.lod));
            Fade& nf = m_fades[k];
            nf.start = start;
            nf.in = false;
            nf.node = {dvec3(double(k.x) * double(size), 0.0, double(k.z) * double(size)), float(size), e->second.minH, e->second.maxH,
                       e->second.slot, k.lod, e->second.indexCount};
        }
        // los que salen se dibujan aparte hasta terminar
        for (auto it = m_fades.begin(); it != m_fades.end();) {
            Fade& f = it->second;
            if (f.in || visible.count(it->first)) {
                ++it;
                continue;
            }
            auto e = m_entries.find(it->first);
            const float t = float(std::clamp((now - f.start) / T, 0.0, 1.0));
            if (t >= 1.0f || e == m_entries.end() || e->second.state != State::Resident || e->second.slot != f.node.slot) {
                it = m_fades.erase(it);
                continue;
            }
            e->second.lastUsed = m_frame;
            TerrainDrawNode n = f.node;
            n.fade = t;
            n.fadeDir = -1.0f;
            m_selected.push_back(n);
            ++it;
        }
        // entradas que ya no son visibles ni salen (nodo expulsado): limpiar
        for (auto it = m_fades.begin(); it != m_fades.end();)
            it = (it->second.in && !visible.count(it->first)) ? m_fades.erase(it) : std::next(it);
    } else {
        m_fades.clear();
    }
    m_visiblePrev = std::move(visible);
}

void TerrainSystem::recordUploads(VkCommandBuffer cmd, u32 frameIndex) {
    std::vector<std::unique_ptr<GenResult>> ready;
    {
        std::lock_guard lock(m_doneMutex);
        size_t n = std::min<size_t>(m_done.size(), m_uploadBudget);
        for (size_t i = 0; i < n; ++i) ready.push_back(std::move(m_done[i]));
        m_done.erase(m_done.begin(), m_done.begin() + n);
    }
    m_stats.uploadsThisFrame = 0;
    auto& copies = m_copies[frameIndex];
    auto& icopies = m_indexCopies[frameIndex];
    copies.clear();
    icopies.clear();
    const VkDeviceSize nodeBytes = sizeof(TerrainVertex) * kTerrainVertsPerNode;
    const VkDeviceSize idxBytes = sizeof(u16) * kTerrainMaxIndices;
    const VkDeviceSize idxBase = nodeBytes * m_uploadBudget;  // los indices van detras de los vertices en el staging
    Buffer& staging = m_staging[frameIndex];
    for (auto& r : ready) {
        auto it = m_entries.find(r->key);
        if (it == m_entries.end()) continue;
        u32 slot = allocateSlot(m_frame);
        if (slot == ~0u) {  // pool lleno: se descarta y se pedira de nuevo
            m_entries.erase(it);
            continue;
        }
        VkDeviceSize srcOffset = nodeBytes * copies.size();
        std::memcpy(static_cast<u8*>(staging.mapped) + srcOffset, r->vertices.data(), nodeBytes);
        copies.push_back({srcOffset, nodeBytes * slot, nodeBytes});
        const VkDeviceSize iOff = idxBase + idxBytes * icopies.size();
        const size_t ib = std::min(r->indices.size(), size_t(kTerrainMaxIndices)) * sizeof(u16);
        std::memcpy(static_cast<u8*>(staging.mapped) + iOff, r->indices.data(), ib);
        icopies.push_back({iOff, idxBytes * slot, ib});
        Entry& e = it->second;
        e.state = State::Resident;
        e.slot = slot;
        e.minH = r->minH;
        e.maxH = r->maxH;
        e.error = r->error;
        e.indexCount = u32(std::min(r->indices.size(), size_t(kTerrainMaxIndices)));
        e.lastUsed = m_frame;
    }
    if (copies.empty()) return;
    vmaFlushAllocation(m_device->allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
    vkCmdCopyBuffer(cmd, staging.buffer, m_vertexPool.buffer, u32(copies.size()), copies.data());
    vkCmdCopyBuffer(cmd, staging.buffer, m_indexPool.buffer, u32(icopies.size()), icopies.data());
    VkBufferMemoryBarrier b[2]{};
    for (int i = 0; i < 2; ++i) {
        b[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        b[i].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[i].size = VK_WHOLE_SIZE;
    }
    b[0].dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    b[0].buffer = m_vertexPool.buffer;
    b[1].dstAccessMask = VK_ACCESS_INDEX_READ_BIT;
    b[1].buffer = m_indexPool.buffer;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 0, nullptr, 2, b, 0, nullptr);
    m_stats.uploadsThisFrame = u32(copies.size());
}
} // namespace hz
