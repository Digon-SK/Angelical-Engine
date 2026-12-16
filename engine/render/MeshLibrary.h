#pragma once
#include "core/MathUtil.h"
#include "rhi/Resources.h"
#include <string>
#include <vector>

namespace hz {
class Device;

// Vertice de malla: color por vertice RGBA8 (rgb = albedo, a = peso de viento 0..1).
// Las mallas estilizadas (look PS2) se colorean por vertice: sin texturas, sin ancho de banda.
struct MeshVertex {
    vec3 position;
    vec3 normal;
    u32 color = 0x00FFFFFFu;
    // Superficie texturizada: byte0 = capa del array de texturas + 1 (0 = sin textura),
    // byte1 = tamano de la baldosa en 1/16 m (proyeccion triplanar en espacio de la malla),
    // byte2 = cuanto manda el color propio de la textura (0..255), byte3 bit0 = tarjeta,
    // bits 25..31 = oclusion ambiental horneada (prelight, 0 = cielo libre)
    // (coordenadas UV propias + alpha test: follaje recortado)
    u32 surface = 0;
    u32 uv = 0;  // UV de tarjeta: 2 x unorm16
    u32 fx = 0;  // efecto de material (MatFXLibrary), 0 = ninguno
};

// Ids de malla: las primitivas fijas van primero; las del juego se registran en tiempo de carga.
enum class MeshId : u32 { Cube = 0, Sphere, Cylinder, BuiltinCount };

struct MeshRange {
    u32 firstIndex = 0, indexCount = 0;
    u32 cardFirstIndex = 0, cardIndexCount = 0;  // triangulos de tarjeta (al final): pasada de bordes suaves
    i32 vertexOffset = 0;
    vec3 boundsMin{0.0f}, boundsMax{0.0f};
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<u32> indices;
};

// Primitivas unitarias (cubo [-1,1], esfera r=1, cilindro r=1 alto 2 en Y) + mallas registradas.
// Todo vive en un unico vertex/index buffer: un solo bind para todas las mallas instanciadas.
class MeshLibrary : NonCopyable {
public:
    void init(Device& device);
    void shutdown();
    // Registra una malla. Si la libreria ya esta en GPU, re-sube los buffers (solo en carga).
    MeshId add(const MeshData& data, const std::string& name = {});
    MeshId find(const std::string& name) const;
    const std::string& name(MeshId id) const { return m_names[size_t(id)]; }
    const MeshRange& range(MeshId id) const { return m_ranges[u32(id)]; }
    u32 count() const { return u32(m_ranges.size()); }
    // Carga por lotes: mientras dure, registrar no re-sube la libreria; al cerrarlo se sube una vez
    void deferUpload(bool on) {
        m_defer = on;
        if (!on && m_dirty) upload(), m_dirty = false;
    }
    VkBuffer vertexBuffer() const { return m_vertices.buffer; }
    VkBuffer indexBuffer() const { return m_indices.buffer; }

private:
    void addInternal(const std::vector<MeshVertex>& v, const std::vector<u32>& i, const std::string& name);
    void upload();
    Device* m_device = nullptr;
    Buffer m_vertices, m_indices;
    std::vector<MeshRange> m_ranges;
    std::vector<std::string> m_names;
    std::vector<MeshVertex> m_cpuVertices;
    std::vector<u32> m_cpuIndices;
    bool m_uploaded = false;
    bool m_defer = false, m_dirty = false;
};
} // namespace hz
