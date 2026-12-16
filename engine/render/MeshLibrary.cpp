#include "MeshLibrary.h"
#include "rhi/Device.h"
#include "core/Log.h"
#include <meshoptimizer.h>

namespace hz {

// Al registrar una malla, meshoptimizer ordena sus datos para la GPU:
//  1) une los vertices repetidos (mismos bytes) y quita los que ningun indice usa;
//  2) triangulos macizos primero y tarjetas de follaje al final: la pasada de bordes suaves dibuja
//     solo el tramo de tarjetas. Las tarjetas conservan su orden (esa pasada mezcla con alfa, el
//     orden se ve); los macizos se reordenan para la cache de vertices y para menos overdraw;
//  3) los vertices quedan en el orden en que los leen los indices (fetch secuencial).
void MeshLibrary::addInternal(const std::vector<MeshVertex>& vIn, const std::vector<u32>& idxIn, const std::string& name) {
    // triangulos completos con indices validos (lo demas seria un error de la malla)
    std::vector<u32> tris;
    tris.reserve(idxIn.size());
    for (size_t t = 0; t + 2 < idxIn.size(); t += 3)
        if (idxIn[t] < vIn.size() && idxIn[t + 1] < vIn.size() && idxIn[t + 2] < vIn.size())
            tris.insert(tris.end(), idxIn.begin() + std::ptrdiff_t(t), idxIn.begin() + std::ptrdiff_t(t + 3));
    if (tris.size() != idxIn.size()) HZ_WARN("Malla '%s': %zu indices invalidos descartados", name.c_str(), idxIn.size() - tris.size());

    std::vector<u32> remap(vIn.size());
    const size_t uniqueCount =
        tris.empty() ? 0 : meshopt_generateVertexRemap(remap.data(), tris.data(), tris.size(), vIn.data(), vIn.size(), sizeof(MeshVertex));
    std::vector<MeshVertex> v(uniqueCount);
    if (uniqueCount) {
        meshopt_remapVertexBuffer(v.data(), vIn.data(), vIn.size(), sizeof(MeshVertex), remap.data());
        meshopt_remapIndexBuffer(tris.data(), tris.data(), tris.size(), remap.data());
    }

    std::vector<u32> idx, cards;
    idx.reserve(tris.size());
    for (size_t t = 0; t < tris.size(); t += 3) {
        const bool card = ((v[tris[t]].surface >> 24) & 1u) != 0u;
        (card ? cards : idx).insert((card ? cards : idx).end(), tris.begin() + std::ptrdiff_t(t), tris.begin() + std::ptrdiff_t(t + 3));
    }
    if (!idx.empty()) {
        std::vector<u32> cached(idx.size());
        meshopt_optimizeVertexCache(cached.data(), idx.data(), idx.size(), v.size());
        meshopt_optimizeOverdraw(idx.data(), cached.data(), idx.size(), &v[0].position.x, v.size(), sizeof(MeshVertex), 1.05f);
    }
    idx.insert(idx.end(), cards.begin(), cards.end());
    if (!idx.empty()) {
        std::vector<MeshVertex> fetched(v.size());
        fetched.resize(meshopt_optimizeVertexFetch(fetched.data(), idx.data(), idx.size(), v.data(), v.size(), sizeof(MeshVertex)));
        v.swap(fetched);
    }

    MeshRange r;
    r.firstIndex = u32(m_cpuIndices.size());
    r.indexCount = u32(idx.size());
    r.vertexOffset = i32(m_cpuVertices.size());
    r.boundsMin = vec3(1e30f);
    r.boundsMax = vec3(-1e30f);
    for (const MeshVertex& mv : v) {
        r.boundsMin = glm::min(r.boundsMin, mv.position);
        r.boundsMax = glm::max(r.boundsMax, mv.position);
    }
    r.cardIndexCount = u32(cards.size());
    r.cardFirstIndex = r.firstIndex + r.indexCount - r.cardIndexCount;
    m_ranges.push_back(r);
    m_names.push_back(name);
    m_cpuIndices.insert(m_cpuIndices.end(), idx.begin(), idx.end());
    m_cpuVertices.insert(m_cpuVertices.end(), v.begin(), v.end());
}

MeshId MeshLibrary::add(const MeshData& data, const std::string& name) {
    MeshId id = MeshId(u32(m_ranges.size()));
    addInternal(data.vertices, data.indices, name);
    if (m_uploaded) {
        if (m_defer) m_dirty = true;
        else upload();
    }
    return id;
}

MeshId MeshLibrary::find(const std::string& name) const {
    for (u32 i = 0; i < u32(m_names.size()); ++i)
        if (m_names[i] == name) return MeshId(i);
    return MeshId::Cube;
}

void MeshLibrary::upload() {
    // Copia CPU completa conservada: registrar mallas tarde solo re-sube (tiempo de carga)
    if (m_uploaded) {
        destroyBuffer(*m_device, m_vertices);
        destroyBuffer(*m_device, m_indices);
    }
    m_vertices = createBuffer(*m_device, m_cpuVertices.size() * sizeof(MeshVertex),
                              VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::GpuOnly, "MeshVertices");
    m_indices = createBuffer(*m_device, m_cpuIndices.size() * sizeof(u32),
                             VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::GpuOnly, "MeshIndices");
    uploadBufferImmediate(*m_device, m_vertices, m_cpuVertices.data(), m_vertices.size);
    uploadBufferImmediate(*m_device, m_indices, m_cpuIndices.data(), m_indices.size);
    m_uploaded = true;
}

void MeshLibrary::init(Device& device) {
    m_device = &device;
    {  // cubo
        std::vector<MeshVertex> v;
        std::vector<u32> i;
        const vec3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (int f = 0; f < 6; ++f) {
            vec3 nn = n[f];
            vec3 u = std::abs(nn.y) > 0.5f ? vec3(1, 0, 0) : vec3(0, 1, 0);
            vec3 t = glm::cross(u, nn);  // tangente
            vec3 b = glm::cross(nn, t);
            u32 base = u32(v.size());
            v.push_back({nn - t - b, nn, 0x00FFFFFFu});
            v.push_back({nn + t - b, nn, 0x00FFFFFFu});
            v.push_back({nn + t + b, nn, 0x00FFFFFFu});
            v.push_back({nn - t + b, nn, 0x00FFFFFFu});
            i.insert(i.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
        addInternal(v, i, "cube");
    }
    {  // esfera UV
        std::vector<MeshVertex> v;
        std::vector<u32> i;
        const u32 rings = 16, segs = 24;
        for (u32 r = 0; r <= rings; ++r) {
            float phi = kPi * float(r) / rings;
            for (u32 s = 0; s <= segs; ++s) {
                float th = 2.0f * kPi * float(s) / segs;
                vec3 p(std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th));
                v.push_back({p, p, 0x00FFFFFFu});
            }
        }
        for (u32 r = 0; r < rings; ++r)
            for (u32 s = 0; s < segs; ++s) {
                u32 a = r * (segs + 1) + s, b = a + segs + 1;
                i.insert(i.end(), {a, a + 1, b, a + 1, b + 1, b});
            }
        addInternal(v, i, "sphere");
    }
    {  // cilindro abierto (las tapas las cubren las esferas de la capsula)
        std::vector<MeshVertex> v;
        std::vector<u32> i;
        const u32 segs = 24;
        for (u32 s = 0; s <= segs; ++s) {
            float th = 2.0f * kPi * float(s) / segs;
            vec3 n(std::cos(th), 0, std::sin(th));
            v.push_back({n + vec3(0, -1, 0), n, 0x00FFFFFFu});
            v.push_back({n + vec3(0, 1, 0), n, 0x00FFFFFFu});
        }
        for (u32 s = 0; s < segs; ++s) {
            u32 a = s * 2;
            i.insert(i.end(), {a, a + 1, a + 2, a + 2, a + 1, a + 3});
        }
        addInternal(v, i, "cylinder");
    }
    upload();
}

void MeshLibrary::shutdown() {
    if (!m_device || !m_uploaded) return;
    m_uploaded = false;
    destroyBuffer(*m_device, m_vertices);
    destroyBuffer(*m_device, m_indices);
}
} // namespace hz
