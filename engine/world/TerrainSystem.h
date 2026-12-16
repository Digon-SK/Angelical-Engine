#pragma once
#include "TerrainGenerator.h"
#include "core/JobSystem.h"
#include "rhi/Resources.h"
#include <chrono>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace hz {
class Device;
struct RenderSettings;

// Vertice de terreno compacto: 16 bytes. XZ se reconstruye en el shader a partir de la
// coordenada de rejilla + origen del nodo, asi el buffer no guarda posiciones absolutas.
struct TerrainVertex {
    u16 gx, gz;      // coordenada de rejilla (bit 15 de gx = vertice de faldon; byte alto de gz = oclusion ambiental)
    float height;
    i16 nx, nz;      // normal octaedrica (snorm16)
    u8 material[4];  // roca, nieve, arena, humedad
};
static_assert(sizeof(TerrainVertex) == 16);

constexpr u32 kTerrainGridN = 9;  // 8x8 quads por nodo: un vertice cada 8 m de cerca, densidad de terreno de PS2
constexpr u32 kTerrainVertsPerNode = kTerrainGridN * kTerrainGridN + 4 * kTerrainGridN;
// indices por nodo como maximo: rejilla completa (128 triangulos) + faldones de doble cara
constexpr u32 kTerrainMaxIndices = (kTerrainGridN - 1) * (kTerrainGridN - 1) * 6 + 4 * (kTerrainGridN - 1) * 12;

struct TerrainNodeKey {
    i32 x = 0, z = 0, lod = 0;
    bool operator==(const TerrainNodeKey&) const = default;
};
struct TerrainNodeKeyHash {
    size_t operator()(const TerrainNodeKey& k) const {
        return size_t(u64(u32(k.x)) * 0x9E3779B97F4A7C15ull ^ u64(u32(k.z)) * 0xC2B2AE3D27D4EB4Full ^ u64(k.lod) << 58);
    }
};

struct TerrainDrawNode {
    dvec3 origin;     // esquina (x, 0, z) en coordenadas del mundo
    float size;       // lado del nodo en metros
    float minH, maxH;
    u32 slot;         // slot en el pool de vertices (y de indices) de la GPU
    i32 lod;
    u32 indexCount;   // triangulacion adaptativa: cada nodo usa solo los triangulos que hacen falta
    float fade = 1.0f;     // progreso del fundido (0..1)
    float fadeDir = 1.0f;  // +1 entra, -1 sale (tramado complementario)
};

struct TerrainStats {
    u32 selected = 0, resident = 0, pending = 0, uploadsThisFrame = 0, capacity = 0;
};

// Terreno infinito con LOD por quadtree ("chunked LOD" con faldones), streaming asincrono
// multinucleo y pool de vertices en VRAM con slots de tamano fijo.
//
// El detalle se reparte por ERROR, no por distancia: cada nodo se triangula de forma adaptativa
// (RTIN: solo se parten los triangulos cuyo punto medio se aleja de la superficie) y guarda cuanto
// se separa de la superficie real. Se divide solo si ese error, proyectado en pantalla, pasa de
// render.terrain_error_px. Llanuras: triangulos enormes; cimas y crestas: conservan sus vertices,
// asi que las montanas no encogen ni desaparecen al cambiar de LOD. Los cambios de nivel se
// funden con un tramado (dithering) complementario entre el nivel que sale y el que entra.
class TerrainSystem : NonCopyable {
public:
    bool init(Device& device, std::shared_ptr<const TerrainGenerator> generator, const RenderSettings& settings, u32 framesInFlight);
    void shutdown();

    // Seleccion de LOD, peticiones de generacion y recogida de resultados (hilo principal)
    // projScale = pixeles por unidad de mundo a distancia 1 (altura interna / (2 tan(fov/2)))
    void update(const dvec3& cameraPos, u64 frameNumber, const RenderSettings& settings, float projScale);
    // Copia los nodos recien generados del staging al pool de la GPU
    void recordUploads(VkCommandBuffer cmd, u32 frameIndex);

    const std::vector<TerrainDrawNode>& selected() const { return m_selected; }
    VkBuffer vertexBuffer() const { return m_vertexPool.buffer; }
    VkBuffer indexBuffer() const { return m_indexPool.buffer; }  // kTerrainMaxIndices por slot
    const TerrainStats& stats() const { return m_stats; }
    const TerrainGenerator& generator() const { return *m_generator; }
    // Zonas que conservan todo el detalle del terreno aunque sean llanas (ciudades): x, z, radio
    void addDetailRegion(double x, double z, double radius) { m_detailRegions.push_back({x, z, radius}); }

    static constexpr float kMinNodeSize = 64.0f;  // LOD0: 8 m entre vertices
    static_assert(double(kMinNodeSize) / double(kTerrainGridN - 1) == TerrainGenerator::kSurfaceSpacing,
                  "la altura de la superficie (TerrainGenerator::height) debe usar la rejilla de LOD0");
    static constexpr i32 kMaxLod = 8;             // raiz: 16384 m

private:
    enum class State : u8 { Pending, Ready, Resident };
    struct Entry {
        State state = State::Pending;
        u32 slot = ~0u;
        float minH = 0.0f, maxH = 0.0f;
        float error = 0.0f;  // separacion maxima (m) entre la malla del nodo y la superficie real
        u32 indexCount = 0;
        u64 lastUsed = 0;
    };
    struct GenResult {
        TerrainNodeKey key;
        std::vector<TerrainVertex> vertices;
        std::vector<u16> indices;
        float minH, maxH, error;
    };
    struct Fade {
        double start = 0.0;
        bool in = true;
        TerrainDrawNode node{};
    };

    static float nodeSize(i32 lod) { return kMinNodeSize * float(1 << lod); }
    void selectTree(const dvec3& cam, u64 frame, const RenderSettings& s);
    void updateFades(const RenderSettings& s);
    void request(const TerrainNodeKey& key, float priority);
    bool isResident(const TerrainNodeKey& key);
    u32 allocateSlot(u64 frame);
    void generateNode(const TerrainNodeKey& key, GenResult& out) const;

    Device* m_device = nullptr;
    std::shared_ptr<const TerrainGenerator> m_generator;
    Buffer m_vertexPool;
    Buffer m_indexPool;
    std::vector<Buffer> m_staging;
    struct PendingCopy {
        VkBufferCopy region;
    };
    std::vector<std::vector<VkBufferCopy>> m_copies;  // por frame en vuelo
    std::vector<std::vector<VkBufferCopy>> m_indexCopies;
    u32 m_framesInFlight = 2;
    u32 m_uploadBudget = 16;

    std::unordered_map<TerrainNodeKey, Entry, TerrainNodeKeyHash> m_entries;
    std::vector<u32> m_freeSlots;
    u32 m_capacity = 0;
    u64 m_frame = 0;

    std::vector<dvec3> m_detailRegions;
    std::vector<std::pair<float, TerrainNodeKey>> m_requests;
    std::vector<TerrainDrawNode> m_selected;
    std::vector<TerrainNodeKey> m_selectedKeys;
    std::unordered_set<TerrainNodeKey, TerrainNodeKeyHash> m_splitPrev, m_splitNow;  // histeresis
    std::unordered_set<TerrainNodeKey, TerrainNodeKeyHash> m_visiblePrev;
    std::unordered_map<TerrainNodeKey, Fade, TerrainNodeKeyHash> m_fades;
    float m_projScale = 300.0f;
    std::chrono::steady_clock::time_point m_clock0 = std::chrono::steady_clock::now();

    std::mutex m_doneMutex;
    std::vector<std::unique_ptr<GenResult>> m_done;
    JobCounter m_jobs;
    std::atomic<i32> m_inFlight{0};
    TerrainStats m_stats;
};
} // namespace hz
