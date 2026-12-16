#include "MeshLibrary.h"
#include "rhi/Device.h"

namespace hz {

void MeshLibrary::addInternal(const std::vector<MeshVertex>& v, const std::vector<u32>& idx, const std::string& name) {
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
    // triangulos macizos primero y tarjetas de follaje al final (orden estable): la pasada de bordes
    // suaves dibuja solo el tramo de tarjetas
    const size_t base = m_cpuIndices.size();
    u32 cards = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t t = 0; t + 2 < idx.size(); t += 3) {
            const bool card = idx[t] < v.size() && ((v[idx[t]].surface >> 24) & 1u) != 0u;
            if (card != (pass == 1)) continue;
            m_cpuIndices.insert(m_cpuIndices.end(), idx.begin() + std::ptrdiff_t(t), idx.begin() + std::ptrdiff_t(t + 3));
            if (card) cards += 3;
        }
    m_cpuIndices.resize(base + idx.size(), 0u);  // indices sueltos (no multiplos de 3): nunca deberia pasar
    r.cardIndexCount = cards;
    r.cardFirstIndex = r.firstIndex + r.indexCount - cards;
    m_ranges.push_back(r);
    m_names.push_back(name);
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
