#include "PhysicsWorld.h"
#include "core/Log.h"
#include "core/Timer.h"
#include "world/TerrainGenerator.h"
#include <algorithm>

namespace hz {

// ---------------------------------------------------------------------------
// Puente Box3D <-> JobSystem: cada tarea de Box3D es un trabajo de alta prioridad.
// b3World_Step se llama SIEMPRE desde el hilo principal (no desde un trabajo), tal como
// exige Box3D; la espera ayuda ejecutando otros trabajos de alta prioridad.
// ---------------------------------------------------------------------------
JobCounter* PhysicsWorld::acquireCounter() {
    std::lock_guard lock(m_counterMutex);
    if (m_freeCounters.empty()) {
        m_counters.emplace_back();
        return &m_counters.back();
    }
    JobCounter* c = m_freeCounters.back();
    m_freeCounters.pop_back();
    return c;
}

void PhysicsWorld::releaseCounter(JobCounter* c) {
    std::lock_guard lock(m_counterMutex);
    m_freeCounters.push_back(c);
}

void* PhysicsWorld::enqueueTask(b3TaskCallback* task, void* taskContext, void* userContext, const char*) {
    auto* self = static_cast<PhysicsWorld*>(userContext);
    JobCounter* counter = self->acquireCounter();
    JobSystem::get().submit([task, taskContext] { task(taskContext); }, counter, JobPriority::High);
    return counter;
}

void PhysicsWorld::finishTask(void* userTask, void* userContext) {
    auto* self = static_cast<PhysicsWorld*>(userContext);
    auto* counter = static_cast<JobCounter*>(userTask);
    JobSystem::get().wait(*counter);
    self->releaseCounter(counter);
}

// ---------------------------------------------------------------------------
bool PhysicsWorld::init(std::shared_ptr<const TerrainGenerator> terrain) {
    m_terrain = std::move(terrain);
    b3WorldDef def = b3DefaultWorldDef();
    def.gravity = {0.0f, -9.81f, 0.0f};
    def.enableSleep = true;
    def.enableContinuous = true;
    def.workerCount = std::clamp<u32>(JobSystem::get().threadCount(), 1u, u32(B3_MAX_WORKERS));
    def.enqueueTask = &PhysicsWorld::enqueueTask;
    def.finishTask = &PhysicsWorld::finishTask;
    def.userTaskContext = this;
    m_world = b3CreateWorld(&def);
    HZ_INFO("Box3D: mundo creado (doble precision, %u workers sobre el JobSystem)", def.workerCount);
    return b3World_IsValid(m_world);
}

void PhysicsWorld::shutdown() {
    JobSystem::get().wait(m_tileJobs);
    if (B3_IS_NULL(m_world)) return;
    b3DestroyWorld(m_world);  // destruye tambien todos los cuerpos
    m_world = b3_nullWorldId;
    for (auto& [k, t] : m_tiles)
        if (t.data) b3DestroyHeightField(t.data);
    m_tiles.clear();
    for (auto& r : m_tileResults) b3DestroyHeightField(r.data);
    m_tileResults.clear();
    m_tracked.clear();
    m_trackedIndex.clear();
}

void PhysicsWorld::snapshot(bool shiftPrevious) {
    for (Tracked& t : m_tracked) {
        if (shiftPrevious) t.prev = t.curr;
        b3WorldTransform x = b3Body_GetTransform(t.id);
        t.curr = {fromB3Pos(x.p), fromB3(x.q)};
    }
}

void PhysicsWorld::update(float dt, const std::function<void(float)>& preStep) {
    m_stats.stepsThisFrame = 0;
    if (paused || B3_IS_NULL(m_world)) {
        m_alpha = 1.0f;
        return;
    }
    Timer timer;
    m_accumulator += std::min(dt, 0.25f);  // evita la "espiral de la muerte" tras un parón
    int maxSteps = 4;
    while (m_accumulator >= m_fixedDt && maxSteps-- > 0) {
        if (preStep) preStep(m_fixedDt);
        b3World_Step(m_world, m_fixedDt, subSteps);
        m_accumulator -= m_fixedDt;
        snapshot(true);
        m_stats.stepsThisFrame++;
        m_tick++;
    }
    if (maxSteps < 0) m_accumulator = 0.0f;
    m_alpha = std::clamp(m_accumulator / m_fixedDt, 0.0f, 1.0f);
    m_stats.stepMs = float(timer.millis());
    m_stats.bodies = u32(m_tracked.size());
}

// ---------------------------------------------------------------------------

BodyId PhysicsWorld::createBox(const dvec3& pos, const quat& rot, const vec3& he, float density, bool dynamic) {
    b3BodyDef bd = b3DefaultBodyDef();
    bd.type = dynamic ? b3_dynamicBody : b3_staticBody;
    bd.position = toB3Pos(pos);
    bd.rotation = toB3(rot);
    b3BodyId id = b3CreateBody(m_world, &bd);
    b3ShapeDef sd = b3DefaultShapeDef();
    sd.density = density;
    sd.baseMaterial.friction = 0.7f;
    b3BoxHull box = b3MakeBoxHull(he.x, he.y, he.z);
    b3CreateHullShape(id, &sd, &box.base);
    if (dynamic) {
        m_trackedIndex[bodyKey(id)] = u32(m_tracked.size());
        m_tracked.push_back({id, {pos, rot}, {pos, rot}});
    }
    return id;
}

BodyId PhysicsWorld::createSphere(const dvec3& pos, float radius, float density, bool dynamic) {
    b3BodyDef bd = b3DefaultBodyDef();
    bd.type = dynamic ? b3_dynamicBody : b3_staticBody;
    bd.position = toB3Pos(pos);
    b3BodyId id = b3CreateBody(m_world, &bd);
    b3ShapeDef sd = b3DefaultShapeDef();
    sd.density = density;
    sd.baseMaterial.friction = 0.6f;
    sd.baseMaterial.rollingResistance = 0.05f;
    b3Sphere s{{0, 0, 0}, radius};
    b3CreateSphereShape(id, &sd, &s);
    if (dynamic) {
        m_trackedIndex[bodyKey(id)] = u32(m_tracked.size());
        m_tracked.push_back({id, {pos, quat(1, 0, 0, 0)}, {pos, quat(1, 0, 0, 0)}});
    }
    return id;
}

BodyId PhysicsWorld::createCapsule(const dvec3& pos, const quat& rot, float halfHeight, float radius, float density, int group) {
    b3BodyDef bd = b3DefaultBodyDef();
    bd.type = b3_dynamicBody;
    bd.position = toB3Pos(pos);
    bd.rotation = toB3(rot);
    bd.angularDamping = 0.6f;
    bd.linearDamping = 0.05f;
    b3BodyId id = b3CreateBody(m_world, &bd);
    b3ShapeDef sd = b3DefaultShapeDef();
    sd.density = density;
    sd.baseMaterial.friction = 0.9f;
    sd.filter.groupIndex = group;  // grupo negativo: las partes del mismo ragdoll no chocan entre si
    if (group != 0) sd.filter.categoryBits = 0x2;  // categoria "personaje" (los rayos de suelo la ignoran)
    b3Capsule c{{0, -halfHeight, 0}, {0, halfHeight, 0}, radius};
    b3CreateCapsuleShape(id, &sd, &c);
    m_trackedIndex[bodyKey(id)] = u32(m_tracked.size());
    m_tracked.push_back({id, {pos, rot}, {pos, rot}});
    return id;
}

BodyId PhysicsWorld::createStaticCapsule(const dvec3& pos, const quat& rot, float halfHeight, float radius) {
    b3BodyDef bd = b3DefaultBodyDef();
    bd.type = b3_staticBody;
    bd.position = toB3Pos(pos);
    bd.rotation = toB3(rot);
    b3BodyId id = b3CreateBody(m_world, &bd);
    b3ShapeDef sd = b3DefaultShapeDef();
    sd.baseMaterial.friction = 0.8f;
    b3Capsule c{{0, -halfHeight, 0}, {0, halfHeight, 0}, radius};
    b3CreateCapsuleShape(id, &sd, &c);
    return id;
}

void PhysicsWorld::destroyBody(BodyId id) {
    auto it = m_trackedIndex.find(bodyKey(id));
    if (it != m_trackedIndex.end()) {
        u32 idx = it->second;
        m_trackedIndex.erase(it);
        if (idx != m_tracked.size() - 1) {
            m_tracked[idx] = m_tracked.back();
            m_trackedIndex[bodyKey(m_tracked[idx].id)] = idx;
        }
        m_tracked.pop_back();
    }
    if (b3Body_IsValid(id)) b3DestroyBody(id);
}

RigidTransform PhysicsWorld::transform(BodyId id) const {
    b3WorldTransform x = b3Body_GetTransform(id);
    return {fromB3Pos(x.p), fromB3(x.q)};
}

RigidTransform PhysicsWorld::interpolated(BodyId id) const {
    auto it = m_trackedIndex.find(bodyKey(id));
    if (it == m_trackedIndex.end()) return transform(id);
    const Tracked& t = m_tracked[it->second];
    double a = double(m_alpha);
    return {glm::mix(t.prev.position, t.curr.position, a), glm::slerp(t.prev.rotation, t.curr.rotation, m_alpha)};
}

bool PhysicsWorld::raycast(const dvec3& origin, const vec3& dir, float maxDistance, RayHit& hit, u64 maskBits) const {
    b3QueryFilter filter = b3DefaultQueryFilter();
    filter.maskBits = maskBits;
    b3RayResult r = b3World_CastRayClosest(m_world, toB3Pos(origin), toB3(dir * maxDistance), filter);
    if (!r.hit) return false;
    hit.point = fromB3Pos(r.point);
    hit.normal = fromB3(r.normal);
    hit.distance = r.fraction * maxDistance;
    hit.body = b3Shape_GetBody(r.shapeId);
    return true;
}

void PhysicsWorld::applyImpulse(BodyId id, const vec3& impulse, const dvec3& point) {
    b3Body_ApplyLinearImpulse(id, toB3(impulse), toB3Pos(point), true);
}

// ---------------------------------------------------------------------------
// Colision de terreno por tiles
// ---------------------------------------------------------------------------
bool PhysicsWorld::terrainReady(double x, double z) const {
    if (!m_terrain) return true;
    auto it = m_tiles.find(tileKey(i32(std::floor(x / tileSize)), i32(std::floor(z / tileSize))));
    return it != m_tiles.end() && it->second.ready;
}

void PhysicsWorld::updateTerrainColliders(const std::vector<dvec3>& focusPoints) {
    if (B3_IS_NULL(m_world) || !m_terrain) return;
    const u64 frame = m_tick + 1;

    // 1) Integra los tiles generados en segundo plano (crear cuerpos solo en el hilo principal)
    std::vector<TileResult> results;
    {
        std::lock_guard lock(m_tileMutex);
        results.swap(m_tileResults);
    }
    for (TileResult& r : results) {
        auto it = m_tiles.find(r.key);
        if (it == m_tiles.end()) {
            b3DestroyHeightField(r.data);
            continue;
        }
        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_staticBody;
        bd.position = toB3Pos(dvec3(double(r.tx) * tileSize, 0.0, double(r.tz) * tileSize));
        it->second.body = b3CreateBody(m_world, &bd);
        b3ShapeDef sd = b3DefaultShapeDef();
        sd.baseMaterial.friction = 0.85f;
        b3CreateHeightFieldShape(it->second.body, &sd, r.data);
        it->second.data = r.data;
        it->second.ready = true;
    }

    // 2) Marca los tiles deseados y pide los que faltan
    for (const dvec3& p : focusPoints) {
        i32 cx = i32(std::floor(p.x / tileSize)), cz = i32(std::floor(p.z / tileSize));
        for (i32 z = cz - tileRadius; z <= cz + tileRadius; ++z) {
            for (i32 x = cx - tileRadius; x <= cx + tileRadius; ++x) {
                i64 key = tileKey(x, z);
                auto it = m_tiles.find(key);
                if (it != m_tiles.end()) {
                    it->second.lastWanted = frame;
                    continue;
                }
                m_tiles[key].lastWanted = frame;
                const float size = tileSize;
                std::shared_ptr<const TerrainGenerator> gen = m_terrain;
                JobSystem::get().submit(
                    [this, gen, key, x, z, size] {
                        const int n = int(size) + 1;  // 1 m entre muestras
                        std::vector<float> heights(size_t(n) * n);
                        for (int iz = 0; iz < n; ++iz)
                            for (int ix = 0; ix < n; ++ix)
                                heights[size_t(iz) * n + ix] = gen->height(double(x) * size + ix, double(z) * size + iz);
                        b3HeightFieldDef def{};
                        def.heights = heights.data();
                        std::vector<u8> mats(size_t(n - 1) * (n - 1), 0);
                        def.materialIndices = mats.data();
                        def.scale = {size / float(n - 1), 1.0f, size / float(n - 1)};
                        def.countX = n;
                        def.countZ = n;
                        def.globalMinimumHeight = gen->params().minHeight - 50.0f;
                        def.globalMaximumHeight = gen->params().maxHeight + 50.0f;
                        def.clockwiseWinding = false;
                        b3HeightFieldData* data = b3CreateHeightField(&def);
                        std::lock_guard lock(m_tileMutex);
                        m_tileResults.push_back({key, x, z, data});
                    },
                    &m_tileJobs, JobPriority::Low);
            }
        }
    }

    // 3) Libera los tiles lejanos (con histeresis de unos frames)
    for (auto it = m_tiles.begin(); it != m_tiles.end();) {
        Tile& t = it->second;
        if (t.ready && t.lastWanted + 120 < frame) {
            b3DestroyBody(t.body);
            b3DestroyHeightField(t.data);
            it = m_tiles.erase(it);
        } else {
            ++it;
        }
    }
    m_stats.terrainTiles = u32(m_tiles.size());
}
} // namespace hz
