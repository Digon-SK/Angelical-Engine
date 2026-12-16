#include "render/VolumetricClouds.h"

namespace hz {

namespace {
// mismo viento que la capa alta de nubes (shaders/clouds.slang)
const dvec3 kWindDir = glm::normalize(dvec3(0.94, 0.0, 0.34));
constexpr float kFadeSeconds = 1.3f;     // subir o bajar de la altura minima: fundido
constexpr float kFadeBand = 100.0f;      // m antes de maxDistance en los que se funden
constexpr float kSpawnAhead = 200.0f;    // m por delante del radio a los que nacen los racimos
constexpr float kClustersPerSecond = 30.0f;
}  // namespace

void VolumetricClouds::spawnPuff(Slot& slot, const dvec3& at, float scale, const GroundFn& ground) {
    // cada nube: ancho y fondo entre 20 y 100 veces la escala del racimo, alto entre 20 y 40
    const vec3 size(rnd(20.0f * scale, 100.0f * scale), rnd(20.0f * scale, 40.0f * scale), rnd(20.0f * scale, 100.0f * scale));
    // no se siembran dentro del monte: la textura cortada por el terreno se veria como un cartel
    if (ground && at.y - size.y * 0.25 < ground(at.x, at.z)) return;
    slot.used = true;
    slot.justCreated = true;
    slot.pos = at;
    slot.size = size;
    slot.alpha = rnd(36.0f, 128.0f) / 255.0f;
    slot.seed = rnd(0.0f, 1.0f);
}

void VolumetricClouds::spawnCluster(dvec3 at, const VolumetricCloudSettings& s, const GroundFn& ground) {
    (void)s;
    // racimo de 5 nubes encadenadas: cada una a unos metros de la anterior, todas de la misma escala
    const float scale = rnd(1.0f, 5.0f);
    const float step = 3.0f * scale;
    for (int i = 0; i < 5; ++i) {
        Slot* free = nullptr;
        for (Slot& sl : m_slots)
            if (!sl.used) { free = &sl; break; }
        if (!free) return;
        at += dvec3(rnd(-step, step), rnd(-step, step), rnd(-step, step));
        spawnPuff(*free, at, scale, ground);
    }
}

void VolumetricClouds::fillAround(const dvec3& cam, const VolumetricCloudSettings& s, const GroundFn& ground) {
    // llegada (despegue, teletransporte): el cielo se llena de golpe alrededor, no solo por delante
    const float d = s.maxDistance;
    for (Slot& sl : m_slots) {
        sl.used = false;
        const dvec3 at = cam + dvec3(rnd(-d, d), rnd(-d * 0.25f, d * 0.25f), rnd(-d, d));
        spawnPuff(sl, at, rnd(1.0f, 5.0f), ground);
    }
}

void VolumetricClouds::update(const dvec3& cam, const vec3& forward, float dt, const VolumetricCloudSettings& s,
                              const GroundFn& ground) {
    m_visible.clear();
    const size_t count = size_t(std::clamp(s.density, 0.0f, 4.0f) * 180.0f + 0.5f);
    if (!s.enabled || count == 0) {
        m_slots.clear();
        m_hasLast = false;
        return;
    }
    if (m_slots.size() != count) {
        m_slots.assign(count, Slot{});
        m_hasLast = false;
    }
    dt = std::clamp(dt, 0.0f, 0.25f);

    // por debajo de la altura minima se desvanecen; ocultas del todo, la simulacion se para
    if (cam.y < s.minAltitude) {
        m_fader = std::min(1.0f, m_fader + dt / kFadeSeconds);
        if (m_fader >= 1.0f) {
            m_hasLast = false;
            return;
        }
    } else {
        m_fader = std::max(0.0f, m_fader - dt / kFadeSeconds);
    }

    const float maxDist = std::max(150.0f, s.maxDistance);
    const float fadeBegin = maxDist - kFadeBand;
    const float spawnDist = maxDist + kSpawnAhead;

    if (!m_hasLast || glm::length(cam - m_lastCam) > maxDist) fillAround(cam, s, ground);
    const bool moved = m_hasLast && glm::length(cam - m_lastCam) > 1e-4;
    m_lastCam = cam;
    m_hasLast = true;

    // con la camara en marcha nacen racimos por delante, un poco mas alla del radio visible, y se
    // funden al acercarse; quieta, no nace ninguno (las que hay siguen derivando)
    if (moved) {
        m_spawnAcc = std::min(m_spawnAcc + dt * kClustersPerSecond, 4.0f);
        const dvec3 f = glm::normalize(dvec3(forward));
        while (m_spawnAcc >= 1.0f) {
            m_spawnAcc -= 1.0f;
            spawnCluster(cam + f * double(spawnDist) + dvec3(rnd(-200.0f, 200.0f), rnd(-50.0f, 50.0f), rnd(-200.0f, 200.0f)), s,
                         ground);
        }
    } else {
        m_spawnAcc = 0.0f;
    }

    const dvec3 drift = kWindDir * double(s.wind * dt);
    for (Slot& sl : m_slots) {
        if (!sl.used) continue;
        sl.pos += drift;
        const float dist = float(glm::length(sl.pos - cam));
        if (!sl.justCreated && dist > maxDist) {
            sl.used = false;
            continue;
        }
        if (dist <= maxDist || dist >= spawnDist) sl.justCreated = false;
        if (dist > maxDist) continue;
        float a = sl.alpha * (1.0f - m_fader);
        if (dist > fadeBegin) a *= (maxDist - dist) / kFadeBand;
        if (a <= 0.002f) continue;
        m_visible.push_back({vec3(sl.pos - cam), sl.size, a, sl.seed});
    }
    // de lejos a cerca: se mezclan sin escribir profundidad
    std::sort(m_visible.begin(), m_visible.end(),
              [](const Puff& a, const Puff& b) { return glm::dot(a.rel, a.rel) > glm::dot(b.rel, b.rel); });
}

}  // namespace hz
