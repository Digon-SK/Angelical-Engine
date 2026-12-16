#include "FoliageSystem.h"
#include "core/Log.h"
#include "render/MeshBuilder.h"
#include <algorithm>

namespace hz {

namespace {
inline u32 hash32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
inline float rnd(u32& state) {
    state = hash32(state + 0x9e3779b9u);
    return float(state >> 8) * (1.0f / 16777216.0f);
}
// Distancia 2D de un punto al rectangulo de una celda
inline float distToCell(const dvec3& p, const dvec3& o, double size) {
    double dx = std::max({o.x - p.x, 0.0, p.x - (o.x + size)});
    double dz = std::max({o.z - p.z, 0.0, p.z - (o.z + size)});
    return float(std::sqrt(dx * dx + dz * dz));
}
} // namespace

void FoliageSystem::init(std::shared_ptr<const TerrainGenerator> terrain, u32 seed, float cellSize) {
    m_terrain = std::move(terrain);
    m_seed = seed;
    m_cellSize = cellSize;
}

u32 FoliageSystem::addLayer(const FoliageLayer& layer) {
    m_layers.push_back(layer);
    m_clumpNoise.emplace_back(m_seed * 31u + u32(m_layers.size()) * 977u);
    return u32(m_layers.size() - 1);
}

void FoliageSystem::clear(PhysicsWorld* physics) {
    JobSystem::get().wait(m_jobs);
    if (physics)
        for (auto& [k, c] : m_cells) destroyColliders(c, *physics);
    m_cells.clear();
    std::lock_guard<std::mutex> lock(m_resultMutex);
    m_results.clear();
}

void FoliageSystem::shutdown(PhysicsWorld* physics) { clear(physics); }

void FoliageSystem::generate(i32 cx, i32 cz, u32 li, LayerData& out) const {
    const FoliageLayer& L = m_layers[li];
    const TerrainGenerator& gen = *m_terrain;
    const dvec3 o = cellOrigin(cx, cz);
    const int n = std::max(1, int(m_cellSize / L.spacing));
    const float spacing = float(m_cellSize) / float(n);
    const float seaLevel = gen.params().seaLevel;
    out.minY = 1e30f;
    out.maxY = -1e30f;
    for (int gz = 0; gz < n; ++gz)
        for (int gx = 0; gx < n; ++gx) {
            u32 st = hash32(u32(cx) * 73856093u ^ u32(cz) * 19349663u ^ (li + 1) * 83492791u ^ m_seed) ^ hash32(u32(gx) | (u32(gz) << 16));
            float r0 = rnd(st), r1 = rnd(st);
            double x = o.x + (double(gx) + 0.5 + (r0 - 0.5) * 0.9) * spacing;
            double z = o.z + (double(gz) + 0.5 + (r1 - 0.5) * 0.9) * spacing;
            float accept = rnd(st);
            const Biome biome = L.biomeMask != ~0u ? gen.biome(x, z) : Biome::Temperate;
            if (!(L.biomeMask & (1u << u32(biome)))) continue;
            float y = gen.height(x, z);
            if (y < seaLevel + 0.3f) continue;
            if (gen.worldMap()) {
                const float wl = gen.waterLevel(x, z);
                if (wl > 0.5f && y < wl + 0.3f) continue;  // dentro de un lago o del agua de un paraje
            }
            FoliageSample s;
            s.position = dvec3(x, y, z);
            s.normal = gen.normal(x, z, std::min(spacing * 0.5f, 2.0f));
            s.slope = 1.0f - s.normal.y;
            s.material = gen.material(x, z, y, s.normal);
            s.clump = glm::clamp(0.5f + 0.6f * m_clumpNoise[li].fbm(x * L.clumpScale, z * L.clumpScale, 3), 0.0f, 1.0f);
            s.random = rnd(st);
            s.biome = L.biomeMask != ~0u ? biome : gen.biome(x, z);
            float p = L.rule ? L.rule(s) : 1.0f;
            if (accept >= p * densityScale) continue;
            InstanceData d;
            d.scale = glm::mix(L.scaleRange.x, L.scaleRange.y, rnd(st));
            d.offset = vec3(float(x - o.x), y - L.sink * d.scale, float(z - o.z));
            d.yaw = rnd(st) * 2.0f * kPi;
            d.lean = (rnd(st) * 2.0f - 1.0f) * L.maxLean;
            const float tr = rnd(st);
            vec3 tint = L.tintFn ? L.tintFn(s, tr) : glm::mix(L.tintMin, L.tintMax, tr);
            d.tint = packColorRGBA8(vec4(tint, L.roughness));
            d.wind = L.wind;
            out.instances.push_back(d);
            out.minY = std::min(out.minY, d.offset.y);
            out.maxY = std::max(out.maxY, d.offset.y);
        }
    if (out.instances.empty()) out.minY = out.maxY = 0.0f;
    out.generated = true;
}

void FoliageSystem::buildColliders(Cell& c, PhysicsWorld& physics) {
    const dvec3 o = cellOrigin(c.cx, c.cz);
    for (u32 li = 0; li < u32(m_layers.size()); ++li) {
        const FoliageCollider& col = m_layers[li].collider;
        if (col.shape == FoliageCollider::Shape::None) continue;
        for (const InstanceData& d : c.layers[li].instances) {
            quat rot = glm::angleAxis(d.yaw, vec3(0, 1, 0)) * glm::angleAxis(d.lean, vec3(1, 0, 0));
            dvec3 center = o + dvec3(d.offset) + dvec3(rot * vec3(0.0f, col.centerY * d.scale, 0.0f));
            BodyId b = col.shape == FoliageCollider::Shape::Capsule
                           ? physics.createStaticCapsule(center, rot, col.halfHeight * d.scale, col.radius * d.scale)
                           : physics.createBox(center, rot, col.halfExtents * d.scale, 1000.0f, false);
            c.bodies.push_back(b);
        }
    }
    c.collidersBuilt = true;
}

void FoliageSystem::destroyColliders(Cell& c, PhysicsWorld& physics) {
    for (BodyId b : c.bodies) physics.destroyBody(b);
    c.bodies.clear();
    c.collidersBuilt = false;
}

void FoliageSystem::update(const dvec3& cam, PhysicsWorld* physics, const std::vector<dvec3>& focus) {
    // 1) Integra resultados terminados
    {
        std::vector<Result> done;
        {
            std::lock_guard<std::mutex> lock(m_resultMutex);
            done.swap(m_results);
        }
        for (Result& r : done) {
            auto it = m_cells.find(r.key);
            if (it == m_cells.end()) continue;
            Cell& c = it->second;
            c.layers[r.layer] = std::move(r.data);
            if (c.collidersBuilt && physics && m_layers[r.layer].collider.shape != FoliageCollider::Shape::None)
                destroyColliders(c, *physics);  // se reconstruyen abajo con los datos nuevos
            m_collidersDirty = true;
        }
        if (!done.empty() && m_needMore) m_scanPending = true;  // quedaron peticiones y ya hay hueco en la cola
    }

    // Recorrido completo solo si hace falta (umbral de 4 m: las capas aparecen como mucho 4 m tarde)
    {
        const dvec3 dc = cam - m_lastScanCam;
        if (dc.x * dc.x + dc.z * dc.z > 16.0 || std::abs(dc.y) > 8.0 || distanceScale != m_lastScanScale) m_scanPending = true;
        bool focusMoved = focus.size() != m_lastFocus.size();
        for (size_t i = 0; !focusMoved && i < focus.size(); ++i) {
            const dvec3 d = focus[i] - m_lastFocus[i];
            focusMoved = d.x * d.x + d.z * d.z > 4.0;
        }
        if (focusMoved) m_collidersDirty = true;
        if (!m_scanPending && !m_collidersDirty) {
            m_stats.pendingJobs = u32(std::max(0, m_jobs.pending.load()));
            return;
        }
        if (focusMoved || m_collidersDirty) m_lastFocus = focus;
    }
    const bool scan = m_scanPending;
    if (scan) {
        m_frame++;
        m_lastScanCam = cam;
        m_lastScanScale = distanceScale;
        m_scanPending = false;
        m_needMore = false;
    }
    m_collidersDirty = false;

    // 2) Celdas necesarias y peticiones ordenadas por distancia
    float maxDist = 0.0f;
    for (const FoliageLayer& L : m_layers) maxDist = std::max(maxDist, L.maxDistance * distanceScale);
    const i32 radius = i32(std::ceil(maxDist / m_cellSize)) + 1;
    const i32 ccx = i32(std::floor(cam.x / m_cellSize)), ccz = i32(std::floor(cam.z / m_cellSize));
    struct Request {
        float dist;
        i64 key;
        i32 cx, cz;
        u32 layer;
    };
    std::vector<Request> requests;
    if (scan)
    for (i32 dz = -radius; dz <= radius; ++dz)
        for (i32 dx = -radius; dx <= radius; ++dx) {
            const i32 cx = ccx + dx, cz = ccz + dz;
            const float d = distToCell(cam, cellOrigin(cx, cz), m_cellSize);
            if (d > maxDist + float(m_cellSize)) continue;
            const i64 k = key(cx, cz);
            Cell& c = m_cells[k];
            if (c.layers.empty()) {
                c.cx = cx;
                c.cz = cz;
                c.layers.resize(m_layers.size());
            }
            c.lastUsed = m_frame;
            for (u32 li = 0; li < u32(m_layers.size()); ++li) {
                LayerData& ld = c.layers[li];
                const float layerMax = m_layers[li].maxDistance * distanceScale;
                if (d <= layerMax) {
                    if (!ld.generated && !ld.requested) requests.push_back({d, k, cx, cz, li});
                } else if (ld.generated && d > layerMax + float(m_cellSize)) {
                    ld = LayerData{};  // libera memoria (histeresis de una celda)
                }
            }
        }
    std::sort(requests.begin(), requests.end(), [](const Request& a, const Request& b) { return a.dist < b.dist; });
    i32 budget = i32(m_maxJobsInFlight) - m_jobs.pending.load();
    if (i32(requests.size()) > budget) m_needMore = true;  // cola llena: se repite al llegar resultados
    for (const Request& r : requests) {
        if (budget-- <= 0) break;
        m_cells[r.key].layers[r.layer].requested = true;
        JobSystem::get().submit(
            [this, r] {
                Result res{r.key, r.layer, {}};
                generate(r.cx, r.cz, r.layer, res.data);
                std::lock_guard<std::mutex> lock(m_resultMutex);
                m_results.push_back(std::move(res));
            },
            &m_jobs, JobPriority::Low);
    }

    // 3) Colisionadores cerca de los puntos de interes; 4) expulsion de celdas lejanas
    m_stats.colliders = 0;
    for (auto it = m_cells.begin(); it != m_cells.end();) {
        Cell& c = it->second;
        bool pending = false;
        for (const LayerData& ld : c.layers) pending |= ld.requested && !ld.generated;
        if (scan && m_frame - c.lastUsed > 16 && !pending) {  // 16 recorridos (>= 64 m de viaje) fuera del radio
            if (physics) destroyColliders(c, *physics);
            it = m_cells.erase(it);
            continue;
        }
        if (physics) {
            float best = 1e30f;
            const dvec3 o = cellOrigin(c.cx, c.cz);
            for (const dvec3& f : focus) best = std::min(best, distToCell(f, o, m_cellSize));
            bool ready = true;
            for (u32 li = 0; li < u32(m_layers.size()); ++li)
                if (m_layers[li].collider.shape != FoliageCollider::Shape::None && !c.layers[li].generated) ready = false;
            if (!c.collidersBuilt && ready && best < colliderRadius) buildColliders(c, *physics);
            else if (c.collidersBuilt && best > colliderRadius + 16.0f) destroyColliders(c, *physics);
        }
        m_stats.colliders += u32(c.bodies.size());
        ++it;
    }
    m_stats.cells = u32(m_cells.size());
    m_stats.pendingJobs = u32(std::max(0, m_jobs.pending.load()));
}

void FoliageSystem::submit(Renderer& renderer, const Camera& cam, float shadowDistance) {
    const mat4 vp = perspectiveReversedInfinite(cam.fovY, renderer.aspect(), cam.nearPlane) * cam.viewRotation();
    const Frustum fr = Frustum::fromMatrix(vp, true);
    const MeshLibrary& meshes = renderer.meshes();
    u32 drawn = 0;
    m_filteredUsed = 0;
    for (auto& [k, c] : m_cells) {
        const dvec3 o = cellOrigin(c.cx, c.cz);
        const float d = distToCell(cam.position, o, m_cellSize);
        const vec3 rel = vec3(o - cam.position);
        for (u32 li = 0; li < u32(m_layers.size()); ++li) {
            const LayerData& ld = c.layers[li];
            if (!ld.generated || ld.instances.empty()) continue;
            const FoliageLayer& L = m_layers[li];
            if (d > L.maxDistance * distanceScale) continue;
            // SLOD: la celda entera esta dentro de la zona detallada -> nada que dibujar
            const float minD = L.minDistance * distanceScale;
            const double fx = std::max(std::abs(cam.position.x - o.x), std::abs(cam.position.x - (o.x + m_cellSize)));
            const double fz = std::max(std::abs(cam.position.z - o.z), std::abs(cam.position.z - (o.z + m_cellSize)));
            if (minD > 0.0f && float(std::sqrt(fx * fx + fz * fz)) < minD) continue;
            const MeshRange& mr = meshes.range(L.lod0);
            const float s = L.scaleRange.y;
            const float horiz = std::max({std::abs(mr.boundsMin.x), std::abs(mr.boundsMax.x), std::abs(mr.boundsMin.z),
                                          std::abs(mr.boundsMax.z)}) * s;
            vec3 mn(rel.x - horiz, ld.minY + mr.boundsMin.y * s - float(cam.position.y) - 1.0f, rel.z - horiz);
            vec3 mx(rel.x + float(m_cellSize) + horiz, ld.maxY + mr.boundsMax.y * s - float(cam.position.y) + 1.0f,
                    rel.z + float(m_cellSize) + horiz);
            const bool shadow = L.castShadows && d < shadowDistance;
            if (!fr.testAABB(mn, mx) && !(shadow && d < shadowDistance * 0.5f)) continue;
            const float lodD = L.lodDistance * distanceScale;
            const float farD = float(std::sqrt(fx * fx + fz * fz));
            const bool splitLod = L.lod0 != L.lod1 && d < lodD && farD > lodD;
            if (!(minD > 0.0f && d < minD) && !splitLod) {
                const MeshId mesh = d > lodD ? L.lod1 : L.lod0;
                renderer.drawInstances(mesh, o, ld.instances.data(), u32(ld.instances.size()), shadow);
                drawn += u32(ld.instances.size());
                continue;
            }
            // celda frontera: LOD por instancia y/o solo lo que queda fuera del radio detallado
            // (crecer antes de tomar referencias; los buffers internos sobreviven al mover el vector)
            if (m_filtered.size() < m_filteredUsed + 2) m_filtered.resize(m_filteredUsed + 2);
            std::vector<InstanceData>& f0 = m_filtered[m_filteredUsed++];
            std::vector<InstanceData>& f1 = m_filtered[m_filteredUsed++];
            f0.clear();
            f1.clear();
            const float min2 = minD * minD, lod2 = lodD * lodD;
            for (const InstanceData& inst : ld.instances) {
                const float dx = rel.x + inst.offset.x, dz = rel.z + inst.offset.z;
                const float dd = dx * dx + dz * dz;
                if (dd < min2) continue;
                (dd < lod2 ? f0 : f1).push_back(inst);
            }
            if (!f0.empty()) renderer.drawInstances(L.lod0, o, f0.data(), u32(f0.size()), shadow);
            if (!f1.empty()) renderer.drawInstances(L.lod1, o, f1.data(), u32(f1.size()), shadow);
            drawn += u32(f0.size() + f1.size());
        }
    }
    m_stats.drawnInstances = drawn;
}
void FoliageSystem::collectOccluders(double minX, double minZ, double maxX, double maxZ, const MeshLibrary& meshes,
                                     std::vector<ShadowOccluder>& out) const {
    const i32 x0 = i32(std::floor(minX / m_cellSize)), x1 = i32(std::floor(maxX / m_cellSize));
    const i32 z0 = i32(std::floor(minZ / m_cellSize)), z1 = i32(std::floor(maxZ / m_cellSize));
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            auto it = m_cells.find(key(cx, cz));
            if (it == m_cells.end()) continue;
            const dvec3 o = cellOrigin(cx, cz);
            for (u32 li = 0; li < it->second.layers.size() && li < m_layers.size(); ++li) {
                const FoliageLayer& L = m_layers[li];
                const LayerData& ld = it->second.layers[li];
                if (!L.castShadows || !ld.generated || ld.instances.empty()) continue;
                const MeshRange& r = meshes.range(L.lod0);
                const vec3 bc = (r.boundsMin + r.boundsMax) * 0.5f, bh = (r.boundsMax - r.boundsMin) * 0.5f;
                if (bh.y * L.scaleRange.y < 0.4f) continue;  // demasiado bajo para hacer sombra
                for (const InstanceData& d : ld.instances) {
                    const float c = std::cos(d.yaw), s = std::sin(d.yaw);
                    ShadowOccluder oc;
                    // centro de la caja de la malla girado (x = c*lx + s*lz, z = -s*lx + c*lz)
                    oc.center = dvec2(o.x + d.offset.x + (c * bc.x + s * bc.z) * d.scale, o.z + d.offset.z + (-s * bc.x + c * bc.z) * d.scale);
                    oc.half = vec2(bh.x, bh.z) * d.scale;
                    oc.cosYaw = c;
                    oc.sinYaw = s;
                    oc.base = float(o.y) + d.offset.y + r.boundsMin.y * d.scale;
                    oc.top = float(o.y) + d.offset.y + r.boundsMax.y * d.scale;
                    oc.round = true;  // copas, matas y rocas: cupula
                    out.push_back(oc);
                }
            }
        }
}
} // namespace hz
