#pragma once
#include "core/JobSystem.h"
#include "core/MathUtil.h"
#include <box3d/box3d.h>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace hz {
class TerrainGenerator;

using BodyId = b3BodyId;

// Conversiones entre tipos del motor y de Box3D (compilado en doble precision)
inline b3Vec3 toB3(const vec3& v) { return {v.x, v.y, v.z}; }
inline b3Pos toB3Pos(const dvec3& p) { return {p.x, p.y, p.z}; }
inline b3Quat toB3(const quat& q) { return {{q.x, q.y, q.z}, q.w}; }
inline vec3 fromB3(const b3Vec3& v) { return {v.x, v.y, v.z}; }
inline dvec3 fromB3Pos(const b3Pos& p) { return {double(p.x), double(p.y), double(p.z)}; }
inline quat fromB3(const b3Quat& q) { return quat(q.s, q.v.x, q.v.y, q.v.z); }

struct RigidTransform {
    dvec3 position{0.0};
    quat rotation{1, 0, 0, 0};
};

struct RayHit {
    dvec3 point;
    vec3 normal;
    float distance;
    BodyId body;
};

struct PhysicsStats {
    float stepMs = 0.0f;
    u32 stepsThisFrame = 0;
    u32 terrainTiles = 0;
    u32 bodies = 0;
};

// Mundo fisico basado en Box3D:
//  - paso fijo (60 Hz por defecto) con interpolacion de transformadas para render a cualquier FPS
//  - el solver de Box3D corre sobre el JobSystem del motor (sin hilos extra compitiendo)
//  - colisiones de terreno por "tiles" de heightfield generados en segundo plano alrededor
//    de los puntos de interes (jugador, ragdolls...)
class PhysicsWorld : NonCopyable {
public:
    bool init(std::shared_ptr<const TerrainGenerator> terrain);
    void shutdown();

    // Avanza la simulacion con acumulador de paso fijo. Llamar una vez por frame.
    // preStep se llama antes de cada paso fijo (controladores: ragdolls, vehiculos...)
    void update(float dt, const std::function<void(float)>& preStep = {});
    // Mantiene los tiles de colision cerca de los puntos de interes
    void updateTerrainColliders(const std::vector<dvec3>& focusPoints);
    // true si el tile de colision de terreno bajo (x, z) ya esta creado (viajes / teletransporte)
    bool terrainReady(double x, double z) const;

    BodyId createBox(const dvec3& pos, const quat& rot, const vec3& halfExtents, float density, bool dynamic = true);
    BodyId createSphere(const dvec3& pos, float radius, float density, bool dynamic = true);
    BodyId createCapsule(const dvec3& pos, const quat& rot, float halfHeight, float radius, float density, int group = 0);
    // Cuerpo estatico (troncos, postes, rocas): no se interpola ni se simula
    BodyId createStaticCapsule(const dvec3& pos, const quat& rot, float halfHeight, float radius);
    void destroyBody(BodyId id);

    // Transformada interpolada entre los dos ultimos pasos fijos (para render suave)
    RigidTransform interpolated(BodyId id) const;
    RigidTransform transform(BodyId id) const;
    bool raycast(const dvec3& origin, const vec3& dir, float maxDistance, RayHit& hit, u64 maskBits = ~0ull) const;
    void applyImpulse(BodyId id, const vec3& impulse, const dvec3& point);

    b3WorldId world() const { return m_world; }
    float fixedDt() const { return m_fixedDt; }
    float alpha() const { return m_alpha; }
    const PhysicsStats& stats() const { return m_stats; }
    bool paused = false;
    int subSteps = 4;
    float tileSize = 64.0f;   // metros por tile de colision
    int tileRadius = 2;       // tiles alrededor de cada punto de interes

private:
    struct Tracked {
        b3BodyId id;
        RigidTransform prev, curr;
    };
    struct Tile {
        b3BodyId body = b3_nullBodyId;
        b3HeightFieldData* data = nullptr;
        bool ready = false;
        u64 lastWanted = 0;
    };
    struct TileResult {
        i64 key;
        i32 tx, tz;
        b3HeightFieldData* data;
    };
    static i64 tileKey(i32 x, i32 z) { return (i64(x) << 32) ^ i64(u32(z)); }
    static void* enqueueTask(b3TaskCallback* task, void* taskContext, void* userContext, const char* name);
    static void finishTask(void* userTask, void* userContext);
    JobCounter* acquireCounter();
    void releaseCounter(JobCounter* c);
    void snapshot(bool shiftPrevious);

    b3WorldId m_world = b3_nullWorldId;
    std::shared_ptr<const TerrainGenerator> m_terrain;
    float m_fixedDt = 1.0f / 60.0f;
    float m_accumulator = 0.0f;
    float m_alpha = 1.0f;
    u64 m_tick = 0;

    std::vector<Tracked> m_tracked;
    std::unordered_map<u64, u32> m_trackedIndex;  // clave = id empaquetado

    std::unordered_map<i64, Tile> m_tiles;
    std::mutex m_tileMutex;
    std::vector<TileResult> m_tileResults;
    JobCounter m_tileJobs;

    std::mutex m_counterMutex;
    std::deque<JobCounter> m_counters;
    std::vector<JobCounter*> m_freeCounters;
    PhysicsStats m_stats;
};

inline u64 bodyKey(b3BodyId id) { return b3StoreBodyId(id); }
} // namespace hz
