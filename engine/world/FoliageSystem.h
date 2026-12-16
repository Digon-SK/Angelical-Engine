#pragma once
#include "Noise.h"
#include "TerrainGenerator.h"
#include "core/JobSystem.h"
#include "physics/PhysicsWorld.h"
#include "render/Renderer.h"
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace hz {

// Punto candidato evaluado por las reglas de colocacion de una capa
struct FoliageSample {
    dvec3 position;
    vec3 normal;
    TerrainMaterial material;
    float slope;     // 0 = plano, 1 = vertical
    float clump;     // ruido de agrupacion de la capa [0,1] (bosques, bambusales, claros)
    float random;    // aleatorio determinista [0,1]
    Biome biome = Biome::Temperate;  // del mapa del mundo (Temperate si no hay mapa)
};

struct FoliageCollider {
    enum class Shape { None, Capsule, Box } shape = Shape::None;
    float radius = 0.3f;       // capsula
    float halfHeight = 2.0f;   // capsula (eje Y)
    vec3 halfExtents{0.5f};    // caja
    float centerY = 2.0f;      // altura del centro sobre la base (se escala con la instancia)
};

// Capa de dispersion: un tipo de objeto (pino, bambu, roca, hierba, farol...) y sus reglas.
// rule() debe ser segura entre hilos (se evalua en los trabajadores del JobSystem).
struct FoliageLayer {
    std::string name;
    MeshId lod0 = MeshId::Cube, lod1 = MeshId::Cube;
    float lodDistance = 150.0f;   // a partir de aqui se usa lod1
    float minDistance = 0.0f;     // SLOD: no se dibuja mas cerca (ahi esta la version detallada)
    float maxDistance = 800.0f;   // distancia maxima de dibujo/streaming
    float spacing = 8.0f;         // rejilla de candidatos (m)
    float clumpScale = 1.0f / 180.0f;
    std::function<float(const FoliageSample&)> rule;  // probabilidad [0,1]
    // Biomas donde puede aparecer (bit = Biome): descarta candidatos antes de evaluar altura y
    // material, que es lo caro de generar. ~0 = todos.
    u32 biomeMask = ~0u;
    vec2 scaleRange{0.8f, 1.2f};
    float maxLean = 0.04f;        // inclinacion aleatoria (rad)
    vec3 tintMin{1.0f}, tintMax{1.0f};
    // Tinte opcional segun la muestra (p. ej. color de la copa segun el bioma); t = aleatorio [0,1]
    std::function<vec3(const FoliageSample&, float t)> tintFn;
    float roughness = 0.85f;
    float wind = 0.0f;
    float sink = 0.15f;           // hundimiento en el suelo (m)
    bool castShadows = true;
    FoliageCollider collider;
};

struct FoliageStats {
    u32 cells = 0, pendingJobs = 0, drawnInstances = 0, colliders = 0;
};

// Sistema de vegetacion/props procedural por celdas:
//  - celdas de 'cellSize' m alrededor de la camara, generadas en hilos de baja prioridad
//  - resultado determinista: misma semilla -> mismo bosque (se puede descartar y regenerar)
//  - cada capa tiene su propia distancia: la hierba solo existe cerca, los arboles lejos
//  - culling por celda (frustum) + LOD por distancia + sombras solo dentro de su rango
//  - colisionadores estaticos de Box3D solo cerca de los puntos de interes (jugador/NPCs)
class FoliageSystem : NonCopyable {
public:
    void init(std::shared_ptr<const TerrainGenerator> terrain, u32 seed, float cellSize = 64.0f);
    void shutdown(PhysicsWorld* physics);
    u32 addLayer(const FoliageLayer& layer);
    FoliageLayer& layer(u32 i) { return m_layers[i]; }

    // Streaming de celdas y colisionadores
    void update(const dvec3& cameraPos, PhysicsWorld* physics, const std::vector<dvec3>& focusPoints);
    // Envia al renderer las instancias visibles
    void submit(Renderer& renderer, const Camera& camera, float shadowDistance);

    // Volumenes que hacen sombra en el prelight (capas con castShadows) dentro de un rectangulo
    void collectOccluders(double minX, double minZ, double maxX, double maxZ, const MeshLibrary& meshes,
                          std::vector<ShadowOccluder>& out) const;

    // Busca instancias cercanas de una capa (interaccion: talar, recoger, esconderse...)
    template <typename F>
    void forEachNear(u32 layer, const dvec3& p, float radius, F&& fn) const;

    float distanceScale = 1.0f;   // multiplica maxDistance de todas las capas (presets de calidad)
    float densityScale = 1.0f;    // multiplica la probabilidad (requiere regenerar: clear())
    float colliderRadius = 48.0f;
    void clear(PhysicsWorld* physics);
    const FoliageStats& stats() const { return m_stats; }

private:
    struct LayerData {
        std::vector<InstanceData> instances;
        float minY = 0.0f, maxY = 0.0f;
        bool generated = false;
        bool requested = false;
    };
    struct Cell {
        i32 cx = 0, cz = 0;
        std::vector<LayerData> layers;
        std::vector<BodyId> bodies;
        bool collidersBuilt = false;
        u64 lastUsed = 0;
    };
    struct Result {
        i64 key;
        u32 layer;
        LayerData data;
    };
    static i64 key(i32 x, i32 z) { return (i64(x) << 32) ^ i64(u32(z)); }
    dvec3 cellOrigin(i32 cx, i32 cz) const { return dvec3(double(cx) * m_cellSize, 0.0, double(cz) * m_cellSize); }
    void generate(i32 cx, i32 cz, u32 layerIndex, LayerData& out) const;
    void buildColliders(Cell& c, PhysicsWorld& physics);
    void destroyColliders(Cell& c, PhysicsWorld& physics);

    std::shared_ptr<const TerrainGenerator> m_terrain;
    std::vector<FoliageLayer> m_layers;
    std::vector<Noise> m_clumpNoise;
    u32 m_seed = 1;
    double m_cellSize = 64.0;
    std::unordered_map<i64, Cell> m_cells;
    std::mutex m_resultMutex;
    std::vector<Result> m_results;
    JobCounter m_jobs;
    u64 m_frame = 0;      // pasadas completas de mantenimiento (no fotogramas)
    u32 m_maxJobsInFlight = 24;
    // Mantenimiento incremental: el recorrido de celdas (peticiones, liberacion, colisionadores) solo
    // se repite si la camara o los focos se movieron, si quedaron peticiones sin lanzar o si llegaron
    // celdas nuevas. Quieto, update() no cuesta casi nada.
    dvec3 m_lastScanCam{1e30};
    float m_lastScanScale = -1.0f;
    bool m_scanPending = true;
    bool m_collidersDirty = true;
    bool m_needMore = false;  // el ultimo recorrido dejo peticiones sin lanzar (cola llena)
    std::vector<dvec3> m_lastFocus;
    FoliageStats m_stats;
    std::vector<std::pair<float, i64>> m_sortScratch;
    // Instancias filtradas por distancia minima (deben vivir hasta que el renderer las copie)
    std::vector<std::vector<InstanceData>> m_filtered;
    u32 m_filteredUsed = 0;
};

template <typename F>
void FoliageSystem::forEachNear(u32 layer, const dvec3& p, float radius, F&& fn) const {
    i32 x0 = i32(std::floor((p.x - radius) / m_cellSize)), x1 = i32(std::floor((p.x + radius) / m_cellSize));
    i32 z0 = i32(std::floor((p.z - radius) / m_cellSize)), z1 = i32(std::floor((p.z + radius) / m_cellSize));
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            auto it = m_cells.find(key(cx, cz));
            if (it == m_cells.end() || layer >= it->second.layers.size()) continue;
            const LayerData& ld = it->second.layers[layer];
            if (!ld.generated) continue;
            dvec3 o = cellOrigin(cx, cz);
            for (const InstanceData& d : ld.instances) {
                dvec3 w = o + dvec3(d.offset);
                if (glm::length(vec3(w - p)) <= radius) fn(w, d);
            }
        }
}
} // namespace hz
