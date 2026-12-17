#include "WaterSim.h"
#include "core/Log.h"
#include "core/Timer.h"
#include "world/TerrainGenerator.h"
#include <algorithm>

namespace hz {

namespace {
constexpr double kTau = 6.283185307179586;
template <class T> constexpr T sqr(T x) { return x * x; }
constexpr float kRho = 1000.0f;  // densidad del agua (kg/m3)

// Estanque del molino de ICO (src/pool.c): una caida crea una fuente de ondas que dura 1000 ticks de 1/60 s. Su
// frente avanza 3 unidades por tick (1,8 m/s); detras, la superficie oscila con 128 unidades (1,28 m) de onda,
// o sea a 1,406 Hz, y una altura de 80 / (2 ticks + 10) unidades que se dibuja multiplicada por 0,3 m.
// Aqui eso sale de la fisica: el golpe hunde las columnas y el agua que cierra el hueco sigue subiendo y bajando
// a esa frecuencia mientras se apaga. kCoupling esta elegido para que, en una rejilla de 0,5 m (menos de tres
// columnas por onda), la ola de 1,406 Hz mida 1,28 m y el frente salga a 1,8 m/s.
constexpr float kWaveHz = 1.40625f;
constexpr float kCoupling = 22.0f;     // (1/s2) tiron entre columnas vecinas
constexpr float kRestHz = 0.64f;       // vuelta de una columna suelta a su nivel
constexpr float kNearMass = 26.0f;     // agua que mueve cada columna (kg)
constexpr float kSourceLife = 1000.0f / 60.0f;
constexpr float kRefImpulse = 420.0f;  // 70 kg a 6 m/s: la caida con la que se ha medido la amplitud de ICO
constexpr float kSourceForce = 650.0f; // (N) vaiven del hueco con ese golpe, antes del factor 80 / (2 ticks + 10)
} // namespace

bool WaterSim::init(std::shared_ptr<const TerrainGenerator> terrain) {
    m_terrain = std::move(terrain);
    const size_t n = size_t(kN) * kN;
    m_near.acc.assign(n, 0.0f);
    m_swell.acc.assign(n, 0.0f);
    m_target.assign(n, 0.0f);
    m_targetPrev.assign(n, 0.0f);
    m_gpu.assign(kGpuVec4, vec4(0.0f));

    m_near.cell = kNearCell;
    m_near.k = kCoupling;
    m_near.w0sq = float(sqr(kTau * double(kRestHz)));
    m_near.gamma = 0.2f;
    m_near.mass = kNearMass;

    m_swell.cell = kSwellCell;
    m_swell.k = sqr(8.0f / kSwellCell);
    m_swell.w0sq = sqr(0.35f);
    m_swell.gamma = 0.25f;
    m_swell.mass = kRho * kSwellCell * kSwellCell * 2.0f;
    // viento del oeste: tres trenes de mar de fondo. La fuerza de cada uno es la que le falta al medio para
    // sostener esa ola en mar abierto; cerca de tierra las vecinas que faltan la frenan y la devuelven
    const vec2 dirs[3] = {vec2(0.86f, 0.51f), vec2(0.62f, 0.78f), vec2(0.97f, -0.24f)};
    const float lens[3] = {58.0f, 34.0f, 23.0f}, amps[3] = {0.20f, 0.11f, 0.06f};
    for (int i = 0; i < 3; ++i) {
        Train t;
        const float k = float(kTau) / lens[i];
        const vec2 d = glm::normalize(dirs[i]);
        t.amp = amps[i];
        t.kx = d.x * k, t.kz = d.y * k;
        t.omega = std::sqrt(9.81f * k);
        const float lap = 2.0f * std::cos(t.kx * kSwellCell) + 2.0f * std::cos(t.kz * kSwellCell) - 4.0f;
        t.drive = -sqr(t.omega) + m_swell.w0sq - m_swell.k * lap;
        m_trains.push_back(t);
    }
    return true;
}

void WaterSim::setRadii(float nearRadius, float swellRadius) {
    m_near.radius = std::max(nearRadius, 0.0f);
    m_swell.radius = std::max(swellRadius, 0.0f);
}

float WaterSim::radiusMargin(const Grid& g, i64 i, i64 j) const {
    const double dx = double(i) * double(g.cell) - m_focus.x, dz = double(j) * double(g.cell) - m_focus.z;
    return float((double(g.radius) - std::sqrt(dx * dx + dz * dz)) / double(g.cell));
}

// Activa en Box3D las columnas con agua dentro del radio y desactiva las demas (no cuestan nada al resolver).
// Una columna que entra en el radio arranca con el movimiento sin fisica que llevaba.
void WaterSim::updateSim(Grid& g, float dt) {
    g.simCount = 0;
    for (i64 j = g.oj; j < g.oj + kN; ++j)
        for (i64 i = g.oi; i < g.oi + kN; ++i) {
            const int s = slotOf(i, j);
            const bool want = g.wet[s] && radiusMargin(g, i, j) > 0.0f;
            if (want != bool(g.sim[s])) {
                if (want) {
                    b3Body_Enable(g.body[s]);
                    b3Body_SetTransform(g.body[s], b3Pos{double(i) * g.cell, double(g.level[s]) + double(g.y[s]), double(j) * g.cell},
                                        b3Quat{{0.0f, 0.0f, 0.0f}, 1.0f});
                    b3Body_SetLinearVelocity(g.body[s], {0.0f, (g.y[s] - g.prevY[s]) / dt, 0.0f});
                } else {
                    b3Body_Disable(g.body[s]);
                }
                g.sim[s] = want;
            }
            g.simCount += u32(want);
        }
}

void WaterSim::createGrid(Grid& g) {
    b3WorldDef wd = b3DefaultWorldDef();
    wd.gravity = {0.0f, 0.0f, 0.0f};  // el peso de cada columna ya va en su fuerza hacia el nivel
    wd.enableSleep = false;
    wd.enableContinuous = false;
    wd.workerCount = 1;
    g.world = b3CreateWorld(&wd);
    const size_t n = size_t(kN) * kN;
    g.body.assign(n, b3_nullBodyId);
    g.y.assign(n, 0.0f);
    g.prevY.assign(n, 0.0f);
    g.push.assign(n, 0.0f);
    g.level.assign(n, -1000.0f);
    g.ground.assign(n, 0.0f);
    g.wet.assign(n, 0);
    g.sim.assign(n, 1);  // los cuerpos nacen activos: updateSim apaga los que sobran
    g.tgt.assign(n, 0.0f);
    for (size_t s = 0; s < n; ++s) {
        b3BodyDef bd = b3DefaultBodyDef();
        bd.type = b3_dynamicBody;
        bd.enableSleep = false;
        bd.userData = reinterpret_cast<void*>(uintptr_t(s));
        bd.motionLocks = {true, false, true, true, true, true};  // solo arriba y abajo
        g.body[s] = b3CreateBody(g.world, &bd);
        b3MassData md{};
        md.mass = g.mass;
        const float I = g.mass * g.cell * g.cell / 6.0f;
        md.inertia.cx = {I, 0.0f, 0.0f};
        md.inertia.cy = {0.0f, I, 0.0f};
        md.inertia.cz = {0.0f, 0.0f, I};
        b3Body_SetMassData(g.body[s], md);
    }
}

void WaterSim::shutdown() {
    for (Grid* g : {&m_near, &m_swell}) {
        if (B3_IS_NON_NULL(g->world)) b3DestroyWorld(g->world);
        g->world = b3_nullWorldId;
        g->active = g->placed = false;
    }
}

// Temblor continuo del estanque de ICO: h = 0,05 sin(((28 i + j) * 50 * 1000 + fase) mod 65536). El producto da
// la vuelta muchas veces por celda: cada vertice queda con una fase propia, sin dibujo reconocible.
float WaterSim::ambient(i64 i, i64 j, double time) const {
    const u32 ph = u32((i * 28 + j) * 50000) & 65535u;
    return kHeightScale * kAmbientH * float(std::sin((double(ph) / 65536.0 + std::fmod(time * double(kAmbientHz), 1.0)) * kTau));
}

float WaterSim::swellAt(double x, double z, double time, float* velocity) const {
    double h = 0.0, v = 0.0;
    for (const Train& t : m_trains) {
        const double p = std::fmod(double(t.kx) * x + double(t.kz) * z, kTau) - std::fmod(double(t.omega) * time, kTau);
        h += double(t.amp) * std::sin(p);
        v -= double(t.amp * t.omega) * std::cos(p);
    }
    if (velocity) *velocity = float(v);
    return float(h);
}

float WaterSim::restLevel(double x, double z) const {
    const float wl = m_terrain->waterLevel(x, z);
    return std::max(wl, m_terrain->params().seaLevel);
}

float WaterSim::surfaceAt(double x, double z) const {
    const float sea = m_terrain->params().seaLevel;
    // mar de fondo como wsSwell (water_sim.slang): suave entre esquinas y apagado hacia el borde de su ventana
    auto swell = [&]() -> float {
        const Grid& g = m_swell;
        if (!g.active) return 0.0f;
        const double px = x / double(g.cell), pz = z / double(g.cell);
        const i64 i = i64(std::floor(px)), j = i64(std::floor(pz));
        if (i < g.oi || j < g.oj || i + 1 >= g.oi + kN || j + 1 >= g.oj + kN) return 0.0f;
        auto at = [&](i64 a, i64 b) { const int s = slotOf(a, b); return glm::mix(g.prevY[s], g.y[s], m_drawSwellAlpha); };
        float fu = float(px - double(i)), fv = float(pz - double(j));
        fu = fu * fu * (3.0f - 2.0f * fu), fv = fv * fv * (3.0f - 2.0f * fv);
        const float h = glm::mix(glm::mix(at(i, j), at(i + 1, j), fu), glm::mix(at(i, j + 1), at(i + 1, j + 1), fu), fv);
        const double half = double(kN) * 0.5;
        const double q = std::max(std::abs(px - double(g.oi) - half), std::abs(pz - double(g.oj) - half)) / half;
        return h * (1.0f - glm::smoothstep(0.7f, 0.97f, float(q)));
    };
    // malla cercana (modo 4 de water.slang): cada celda con sus cuatro esquinas mojadas, en dos triangulos
    const Grid& g = m_near;
    if (g.active) {
        const double fx = x / double(g.cell), fz = z / double(g.cell);
        const i64 i = i64(std::floor(fx)), j = i64(std::floor(fz));
        if (i >= g.oi && j >= g.oj && i + 1 < g.oi + kN && j + 1 < g.oj + kN) {
            const int sa = slotOf(i, j), sb = slotOf(i + 1, j), sc = slotOf(i, j + 1), sd = slotOf(i + 1, j + 1);
            if (g.wet[sa] && g.wet[sb] && g.wet[sc] && g.wet[sd]) {
                auto H = [&](int s) { return g.level[s] + glm::mix(g.prevY[s], g.y[s], m_drawAlpha); };
                const float u = float(fx - double(i)), v = float(fz - double(j));
                float h = u + v <= 1.0f ? H(sa) + (H(sb) - H(sa)) * u + (H(sc) - H(sa)) * v
                                        : H(sd) + (H(sc) - H(sd)) * (1.0f - u) + (H(sb) - H(sd)) * (1.0f - v);
                if (std::abs(g.level[sa] - sea) < 0.02f) h += swell();
                return h;
            }
        }
    }
    const float level = restLevel(x, z);
    if (m_terrain->height(x, z) >= level) return -1000.0f;
    return level + (std::abs(level - sea) < 0.02f ? swell() : 0.0f);
}

// Columna que entra en la rejilla: hay agua? a que nivel? Nace ya con el movimiento que le toca
void WaterSim::sampleColumn(Grid& g, i64 i, i64 j, bool sea) {
    const int s = slotOf(i, j);
    const double x = double(i) * double(g.cell), z = double(j) * double(g.cell);
    const float ground = m_terrain->height(x, z);
    const float seaLevel = m_terrain->params().seaLevel;
    float level = m_terrain->waterLevel(x, z);
    if (sea) level = level > -999.0f && level > seaLevel + 0.01f ? -1000.0f : seaLevel;
    else level = std::max(level, seaLevel);
    const bool wet = level > -999.0f && ground < level - (sea ? 0.6f : 0.0f);
    g.wetCount += u32(wet) - u32(g.wet[s]);
    g.wet[s] = wet;
    g.level[s] = wet ? level : -1000.0f;
    g.ground[s] = ground;
    float y = 0.0f, v = 0.0f;
    if (wet) {
        if (sea) {
            y = swellAt(x, z, m_time, &v);
        } else {
            y = ambient(i, j, m_time);
            v = (y - ambient(i, j, m_time - double(m_dt))) / m_dt;
        }
    }
    g.y[s] = y;
    g.prevY[s] = y - v * m_dt * (sea ? 2.0f : 1.0f);
    g.push[s] = 0.0f;
    b3Body_SetTransform(g.body[s], b3Pos{x, double(wet ? level : 0.0f) + double(y), z}, b3Quat{{0.0f, 0.0f, 0.0f}, 1.0f});
    b3Body_SetLinearVelocity(g.body[s], {0.0f, v, 0.0f});
}

void WaterSim::recenter(Grid& g, const dvec3& focus, bool sea) {
    const i64 oi = i64(std::floor(focus.x / double(g.cell))) - kN / 2, oj = i64(std::floor(focus.z / double(g.cell))) - kN / 2;
    if (g.placed && oi == g.oi && oj == g.oj) return;
    const bool jump = !g.placed || std::abs(oi - g.oi) >= kN / 2 || std::abs(oj - g.oj) >= kN / 2;
    if (jump) {
        // tanteo antes de medir toda la ventana: lejos del agua la rejilla no existe
        if (g.probed && std::abs(oi - g.probeI) < kN / 8 && std::abs(oj - g.probeJ) < kN / 8) return;
        g.probed = true, g.probeI = oi, g.probeJ = oj;
        bool any = false;
        const float sl = m_terrain->params().seaLevel;
        for (int b = 0; b <= 8 && !any; ++b)
            for (int a = 0; a <= 8 && !any; ++a) {
                const double x = double(oi + a * kN / 8) * double(g.cell), z = double(oj + b * kN / 8) * double(g.cell);
                any = (!sea && m_terrain->waterLevel(x, z) > -999.0f) || m_terrain->height(x, z) < sl;
            }
        if (!any) {
            g.active = g.placed = false;
            return;
        }
        if (B3_IS_NULL(g.world)) createGrid(g);
    }
    const i64 pi = g.oi, pj = g.oj;
    g.oi = oi, g.oj = oj;
    for (i64 j = oj; j < oj + kN; ++j)
        for (i64 i = oi; i < oi + kN; ++i)
            if (jump || i < pi || i >= pi + kN || j < pj || j >= pj + kN) sampleColumn(g, i, j, sea);
    g.placed = true;
    g.active = g.wetCount > 0;
    if (!g.active) {  // ya no queda agua a la vista: se vuelve a tantear al alejarse
        g.placed = false;
        g.probed = true, g.probeI = oi, g.probeJ = oj;
        return;
    }
    if (!sea) {
        double best = 1e30;
        for (i64 j = oj; j < oj + kN; ++j)
            for (i64 i = oi; i < oi + kN; ++i) {
                const double x = double(i) * g.cell, z = double(j) * g.cell, d = sqr(x - focus.x) + sqr(z - focus.z);
                if (g.wet[slotOf(i, j)] && d < best) best = d, g.nearest = vec3(float(x), g.level[slotOf(i, j)], float(z));
            }
        // el agua se dibuja metiendose un poco bajo la orilla: las columnas secas toman el nivel de la mas cercana
        std::vector<float>& lv = g.level;
        for (size_t s = 0; s < lv.size(); ++s)
            if (!g.wet[s]) lv[s] = -1000.0f;
        for (int it = 0; it < 5; ++it) {
            g.acc = lv;
            for (i64 j = oj; j < oj + kN; ++j)
                for (i64 i = oi; i < oi + kN; ++i) {
                    const int s = slotOf(i, j);
                    if (g.acc[s] > -999.0f) continue;
                    float best = -1000.0f;
                    if (i > oi) best = std::max(best, g.acc[slotOf(i - 1, j)]);
                    if (i + 1 < oi + kN) best = std::max(best, g.acc[slotOf(i + 1, j)]);
                    if (j > oj) best = std::max(best, g.acc[slotOf(i, j - 1)]);
                    if (j + 1 < oj + kN) best = std::max(best, g.acc[slotOf(i, j + 1)]);
                    lv[s] = best;
                }
        }
    }
}

// Aplica a cada columna su fuerza y da el paso de Box3D
void WaterSim::integrate(Grid& g, float dt) {
    for (int s = 0; s < kN * kN; ++s) {
        if (!g.sim[s]) continue;
        b3Body_ApplyForceToCenter(g.body[s], {0.0f, g.acc[s] * g.mass + g.push[s], 0.0f}, false);
        g.push[s] = 0.0f;
    }
    b3World_Step(g.world, dt, 1);
    g.prevY = g.y;
    const b3BodyEvents ev = b3World_GetBodyEvents(g.world);
    for (int e = 0; e < ev.moveCount; ++e) {
        const size_t s = size_t(reinterpret_cast<uintptr_t>(ev.moveEvents[e].userData));
        if (!g.sim[s]) continue;
        g.y[s] = float(double(ev.moveEvents[e].transform.p.y) - double(g.level[s]));
    }
    // sin fisica: el movimiento de siempre, sin ondas
    for (int s = 0; s < kN * kN; ++s)
        if (g.wet[s] && !g.sim[s]) g.y[s] = g.tgt[s];
}

void WaterSim::stepNear(float dt) {
    Grid& g = m_near;
    // el temblor continuo es la posicion de reposo de cada columna; las ondas van encima
    const double th = std::fmod(m_time * double(kAmbientHz), 1.0), dth = double(dt) * double(kAmbientHz);
    const float amp = kHeightScale * kAmbientH;
    const float s0 = float(std::sin(th * kTau)), c0 = float(std::cos(th * kTau));
    const float s1 = float(std::sin((th - dth) * kTau)), c1 = float(std::cos((th - dth) * kTau));
    const float accK = float(2.0 * std::cos(dth * kTau) - 2.0) / (dt * dt);  // segunda diferencia de un seno
    static const std::vector<vec2> table = [] {  // seno y coseno de las fases posibles de (28 i + j)
        std::vector<vec2> t(4096);
        for (u32 q = 0; q < 4096; ++q) {
            const double a = double((q * 50000u) & 65535u) / 65536.0 * kTau;
            t[q] = vec2(float(std::sin(a)), float(std::cos(a)));
        }
        return t;
    }();  // 50000 = 16 * 3125: la fase se repite cada 4096
    for (i64 j = g.oj; j < g.oj + kN; ++j)
        for (i64 i = g.oi; i < g.oi + kN; ++i) {
            const int s = slotOf(i, j);
            const vec2 p = table[size_t((i * 28 + j) & 4095)];
            m_target[s] = amp * (p.x * c0 + p.y * s0);
            m_targetPrev[s] = amp * (p.x * c1 + p.y * s1);
        }
    for (Source& src : m_sources) {  // el agua que rellena el hueco de cada caida
        if (src.age < 0.0f) continue;
        const float osc = -std::cos(float(kTau) * kWaveHz * src.age) * 80.0f / (2.0f * src.age * 60.0f + 10.0f);
        spread(src.p, src.reach, [&](int s, float w) { g.push[s] += src.force * osc * w; });
        src.age += dt;
        if (src.age > kSourceLife) src.age = -1.0f;
    }
    for (int b = 0; b < kN; ++b)
        for (int a = 0; a < kN; ++a) {
            const i64 i = g.oi + a, j = g.oj + b;
            const int s = slotOf(i, j);
            g.acc[s] = 0.0f;
            g.tgt[s] = m_target[s];
            if (!g.sim[s]) continue;
            const float w = g.y[s] - m_target[s];
            float f = m_target[s] * accK - g.w0sq * w;
            auto link = [&](i64 ni, i64 nj) {
                const int q = slotOf(ni, nj);
                if (!g.wet[q] || std::abs(g.level[q] - g.level[s]) > 0.3f) return;  // orilla o salto: la onda rebota
                // (una vecina sin fisica sigue su temblor: para la onda es agua en reposo)
                f += g.k * ((g.y[q] - m_target[q]) - w);
            };
            if (a > 0) link(i - 1, j);
            if (a + 1 < kN) link(i + 1, j);
            if (b > 0) link(i, j - 1);
            if (b + 1 < kN) link(i, j + 1);
            // el borde de la ventana y el del radio con fisica absorben: fuera solo queda el temblor
            const float e = std::min(float(std::min(std::min(a, kN - 1 - a), std::min(b, kN - 1 - b))), radiusMargin(g, i, j));
            const float damp = g.gamma + (e < 7.0f ? 5.0f * sqr((7.0f - e) / 7.0f) : 0.0f);
            const float vw = (w - (g.prevY[s] - m_targetPrev[s])) / dt;
            g.acc[s] = f - damp * vw;
        }
    integrate(g, dt);
}

void WaterSim::stepSwell(float dt) {
    Grid& g = m_swell;
    // senos por filas y columnas: sin(a + b) sale de los de cada eje
    struct Axis {
        float s[kN], c[kN];
    };
    Axis ax[3], az[3];
    const int nt = int(m_trains.size());
    for (int t = 0; t < nt; ++t) {
        const Train& tr = m_trains[t];
        const double wt = std::fmod(double(tr.omega) * m_time, kTau);
        for (int a = 0; a < kN; ++a) {
            const double px = std::fmod(double(tr.kx) * double(g.oi + a) * double(g.cell), kTau) - wt;
            const double pz = std::fmod(double(tr.kz) * double(g.oj + a) * double(g.cell), kTau);
            ax[t].s[a] = float(std::sin(px)), ax[t].c[a] = float(std::cos(px));
            az[t].s[a] = float(std::sin(pz)), az[t].c[a] = float(std::cos(pz));
        }
    }
    for (int b = 0; b < kN; ++b)
        for (int a = 0; a < kN; ++a) {
            const i64 i = g.oi + a, j = g.oj + b;
            const int s = slotOf(i, j);
            g.acc[s] = 0.0f;
            if (!g.wet[s]) continue;
            // hondo: el viento la lleva a su altura; somero: el fondo se come la ola
            const float depth = g.level[s] - g.ground[s];
            const float shoal = 1.0f - glm::smoothstep(1.0f, 7.0f, depth);
            float tgt = 0.0f, tv = 0.0f, wind = 0.0f;
            for (int t = 0; t < nt; ++t) {
                const Train& tr = m_trains[t];
                const float sn = ax[t].s[a] * az[t].c[b] + ax[t].c[a] * az[t].s[b];
                const float cs = ax[t].c[a] * az[t].c[b] - ax[t].s[a] * az[t].s[b];
                tgt += tr.amp * sn;
                tv -= tr.amp * tr.omega * cs;
                wind += tr.amp * tr.drive * sn;
            }
            g.tgt[s] = tgt * (1.0f - shoal);  // sin fisica: la ola de mar abierto, apagada en lo somero
            if (!g.sim[s]) continue;
            const float e = std::min(float(std::min(std::min(a, kN - 1 - a), std::min(b, kN - 1 - b))), radiusMargin(g, i, j));
            const float y = g.y[s], v = (y - g.prevY[s]) / dt;
            float f = wind - g.w0sq * y;
            auto link = [&](bool in, i64 ni, i64 nj, float dx, float dz) {
                if (in) {
                    const int q = slotOf(ni, nj);
                    if (g.wet[q]) f += g.k * (g.y[q] - y);
                } else {  // fuera de la ventana sigue el mar abierto
                    f += g.k * (swellAt(double(i) * g.cell + dx, double(j) * g.cell + dz, m_time) - y);
                }
            };
            link(a > 0, i - 1, j, -g.cell, 0.0f);
            link(a + 1 < kN, i + 1, j, g.cell, 0.0f);
            link(b > 0, i, j - 1, 0.0f, -g.cell);
            link(b + 1 < kN, i, j + 1, 0.0f, g.cell);
            const float edge = e < 6.0f ? 2.0f * sqr((6.0f - e) / 6.0f) : 0.0f;
            f -= (g.gamma * (1.0f - shoal) + edge) * (v - tv) + shoal * 2.5f * v;
            f -= edge * 0.5f * (y - tgt);
            g.acc[s] = f;
        }
    integrate(g, dt);
}

void WaterSim::step(float dt, const dvec3& focus) {
    if (!m_terrain || dt <= 0.0f) return;
    Timer timer;
    m_dt = dt;
    m_focus = focus;
    recenter(m_near, focus, false);
    recenter(m_swell, focus, true);
    if (m_near.active) {
        updateSim(m_near, dt);
        stepNear(dt);
    }
    // el mar de fondo (olas de 23 a 58 m) va a la mitad de pasos, de doble duracion; frame() lo interpola
    m_swellOdd = !m_swellOdd;
    if (m_swell.active && !m_swellOdd) {
        updateSim(m_swell, dt * 2.0f);
        stepSwell(dt * 2.0f);
    }
    m_time += double(dt);
    m_stats.stepMs = float(timer.millis());
    m_stats.columns = (m_near.active ? m_near.simCount : 0u) + (m_swell.active ? m_swell.simCount : 0u);
    m_stats.wetColumns = (m_near.active ? m_near.wetCount : 0u) + (m_swell.active ? m_swell.wetCount : 0u);
}

float WaterSim::bilinear(const Grid& g, double x, double z) const {
    if (!g.active) return 0.0f;
    const double fx = x / double(g.cell), fz = z / double(g.cell);
    const i64 i = i64(std::floor(fx)), j = i64(std::floor(fz));
    if (i < g.oi || j < g.oj || i + 1 >= g.oi + kN || j + 1 >= g.oj + kN) return 0.0f;
    const float u = float(fx - double(i)), v = float(fz - double(j));
    const float a = g.y[slotOf(i, j)], b = g.y[slotOf(i + 1, j)], c = g.y[slotOf(i, j + 1)], d = g.y[slotOf(i + 1, j + 1)];
    return glm::mix(glm::mix(a, b, u), glm::mix(c, d, u), v);
}

float WaterSim::offset(double x, double z) const {
    float h = bilinear(m_near, x, z);
    if (m_swell.active && m_terrain->waterLevel(x, z) <= m_terrain->params().seaLevel + 0.01f) h += bilinear(m_swell, x, z);
    return h;
}

void WaterSim::push(const dvec3& p, float radius, const vec3& velocity) {
    Grid& g = m_near;
    const float speed = glm::length(velocity);
    if (!g.active || speed < 0.05f) return;
    const float reach = radius + g.cell * 1.1f;
    const i64 i0 = i64(std::ceil((p.x - reach) / g.cell)), i1 = i64(std::floor((p.x + reach) / g.cell));
    const i64 j0 = i64(std::ceil((p.z - reach) / g.cell)), j1 = i64(std::floor((p.z + reach) / g.cell));
    // resistencia del agua: 1/2 rho Cd A v^2. La parte vertical hunde o levanta las columnas; la horizontal
    // amontona agua delante del cuerpo y la baja detras
    const float q = 0.5f * kRho * 1.2f * 3.14159f * radius * radius;
    const vec2 vh(velocity.x, velocity.z);
    const float sh = glm::length(vh);
    const vec2 dir = sh > 1e-3f ? vh / sh : vec2(0.0f);
    for (i64 j = j0; j <= j1; ++j)
        for (i64 i = i0; i <= i1; ++i) {
            if (i < g.oi || j < g.oj || i >= g.oi + kN || j >= g.oj + kN) continue;
            const int s = slotOf(i, j);
            if (!g.sim[s]) continue;
            const float surf = g.level[s] + g.y[s];
            const float sub = glm::clamp((surf - float(p.y) + radius) / (2.0f * radius), 0.0f, 1.0f);  // parte sumergida
            const float deep = glm::clamp(1.0f - (surf - float(p.y) - radius) / 1.6f, 0.0f, 1.0f);     // lo hondo no llega arriba
            if (sub <= 0.0f || deep <= 0.0f) continue;
            const vec2 d(float(double(i) * g.cell - p.x), float(double(j) * g.cell - p.z));
            const float l = glm::length(d), w = sqr(std::max(0.0f, 1.0f - l / reach)) * sub * deep;
            const float front = l > 1e-3f ? glm::dot(d, dir) / l : 0.0f;
            // velocidad respecto al agua: el cuerpo la arrastra hasta la suya, nunca mas alla (sin realimentarse)
            const float rel = velocity.y - (g.y[s] - g.prevY[s]) / m_dt;
            const float lim = g.mass / m_dt * 0.15f * w * std::abs(rel);
            g.push[s] += glm::clamp(q * w * 0.6f * rel * std::abs(rel), -lim, lim) + q * w * front * std::min(sh * sh, 9.0f) * 3.0f;
        }
}

// Recorre las columnas con agua a menos de 'reach' de p con un peso que suma 1
template <class F> void WaterSim::spread(const dvec3& p, float reach, F&& f) {
    const Grid& g = m_near;
    const i64 i0 = i64(std::ceil((p.x - reach) / g.cell)), i1 = i64(std::floor((p.x + reach) / g.cell));
    const i64 j0 = i64(std::ceil((p.z - reach) / g.cell)), j1 = i64(std::floor((p.z + reach) / g.cell));
    float total = 0.0f;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1 && total < 1e-4f) return;
        for (i64 j = j0; j <= j1; ++j)
            for (i64 i = i0; i <= i1; ++i) {
                if (i < g.oi || j < g.oj || i >= g.oi + kN || j >= g.oj + kN) continue;
                const int s = slotOf(i, j);
                if (!g.sim[s]) continue;
                const float l = glm::length(vec2(float(double(i) * g.cell - p.x), float(double(j) * g.cell - p.z)));
                const float w = sqr(std::max(0.0f, 1.0f - l / reach));
                if (pass == 0) total += w;
                else f(s, w / total);
            }
    }
}

void WaterSim::impact(const dvec3& p, float radius, float impulse, bool splash) {
    Grid& g = m_near;
    if (g.active) {
        impulse = std::min(impulse, kRefImpulse * 2.5f);
        const float reach = radius + g.cell * 1.1f;
        // parte del golpe hunde el agua ya; el resto vuelve cuando el hueco se cierra
        spread(p, reach, [&](int s, float w) { b3Body_ApplyLinearImpulseToCenter(g.body[s], {0.0f, -0.38f * impulse * w, 0.0f}, false); });
        m_sources[m_nextSource] = {p, reach, kSourceForce * impulse / kRefImpulse, 0.0f};
        m_nextSource = (m_nextSource + 1) % int(std::size(m_sources));
    }
    if (!splash || m_fx.size() + 80 > kMaxFx) return;
    const float lv = restLevel(p.x, p.z);
    const dvec3 s(p.x, double(lv), p.z);
    const float k = glm::clamp(impulse / 420.0f, 0.35f, 1.3f);
    m_fx.push_back({1, s, vec3(0.0f), rnd() * 6.28f, 1.6f * std::sqrt(k), 0.0f, 1.7f, 1.0f, rnd()});
    m_fx.push_back({2, s, vec3(0.0f), 0.0f, 0.50f * std::sqrt(k), 0.0f, 2.2f, 1.0f, rnd()});
    droplets(s, vec3(0.0f, 2.6f * std::sqrt(k), 0.0f), int(60.0f * k), 1.7f);
}

void WaterSim::floatBox(BodyId body, const vec3& he) {
    const b3WorldTransform x = b3Body_GetTransform(body);
    const dvec3 c = fromB3Pos(x.p);
    const float level = restLevel(c.x, c.z);
    const float rad = glm::length(he);
    if (level < -999.0f || c.y - double(rad) > double(level) + 1.0 || m_terrain->height(c.x, c.z) > level) return;
    const quat q = fromB3(x.q);
    const float cellA = 4.0f * he.x * he.z / 4.0f;  // area de cada cuarto de la base
    const float vol = 8.0f * he.x * he.y * he.z;
    for (int k = 0; k < 4; ++k) {
        const vec3 local((k & 1 ? 0.5f : -0.5f) * he.x, 0.0f, (k & 2 ? 0.5f : -0.5f) * he.z);
        const dvec3 p = c + dvec3(q * local);
        const float surf = level + offset(p.x, p.z);
        const float sub = glm::clamp((surf - float(p.y) + he.y) / (2.0f * he.y), 0.0f, 1.0f);
        if (sub <= 0.0f) continue;
        const vec3 v = fromB3(b3Body_GetWorldPointVelocity(body, toB3Pos(p)));
        vec3 f(0.0f, kRho * 9.81f * vol * 0.25f * sub, 0.0f);
        const vec3 drag = -v * (kRho * cellA * sub * (0.35f + 0.5f * glm::length(v)));
        // el freno no puede invertir el movimiento en un paso
        const float lim = b3Body_GetMass(body) * 0.25f * glm::length(v) / m_dt * 0.5f;
        const float dl = glm::length(drag);
        f += dl > lim && dl > 1e-5f ? drag * (lim / dl) : drag;
        b3Body_ApplyForce(body, toB3(f), toB3Pos(p), true);
        if (sub < 1.0f) push(dvec3(p.x, p.y - double(he.y) * 0.5, p.z), std::min(he.x, he.z) * 0.5f, v);
    }
}

// ---------------------------------------------------------------------------
// Efectos de la superficie
// ---------------------------------------------------------------------------
float WaterSim::rnd() {
    m_rand = m_rand * 1664525u + 1013904223u;
    return float(m_rand >> 8) / 16777216.0f;
}

void WaterSim::strokeArcs(const dvec3& p, const vec2& dir, float strength) {
    if (m_fx.size() >= kMaxFx || glm::length(dir) < 1e-3f) return;
    const dvec3 s(p.x, double(restLevel(p.x, p.z)), p.z);
    m_fx.push_back({0, s, vec3(dir.x, 0.0f, dir.y) * -0.25f, std::atan2(dir.y, dir.x), 0.85f, 0.0f, 0.75f, 0.72f * strength, rnd()});
}

// Gotas de ICO (src/waterDot.c): puntos blancos que viven 30 fotogramas, con alfa al azar entre 32 y 96 de 128
void WaterSim::droplets(const dvec3& p, const vec3& velocity, int count, float spread) {
    for (int i = 0; i < count && m_fx.size() < kMaxFx; ++i) {
        const float a = rnd() * 6.2832f, r = spread * (0.25f + 0.75f * rnd());
        const vec3 v = velocity * (0.35f + 0.65f * rnd()) + vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        m_fx.push_back({3, p + dvec3(std::cos(a) * 0.15, 0.02, std::sin(a) * 0.15), v, 0.0f, 0.010f + 0.012f * rnd(), 0.0f, 0.5f + 0.35f * rnd(),
                        0.25f + 0.5f * rnd(), rnd()});
    }
}

void WaterSim::frame(float dt, float alpha) {
    for (Fx& f : m_fx) {
        f.age += dt;
        f.p += dvec3(f.v * dt);
        if (f.type == 3) {
            f.v.y -= 9.81f * dt;
            f.v *= std::exp(-dt * 1.2f);
            if (f.v.y < 0.0f && f.p.y < double(restLevel(f.p.x, f.p.z))) f.age = f.life;
        } else {
            f.v *= std::exp(-dt * 3.0f);
        }
    }
    m_fx.erase(std::remove_if(m_fx.begin(), m_fx.end(), [](const Fx& f) { return f.age >= f.life; }), m_fx.end());

    const double t = m_time - double(m_dt) * double(1.0f - alpha);
    m_drawAlpha = alpha;
    m_gpu[0] = vec4(float(m_near.oi), float(m_near.oj), float(kN), m_near.active ? 1.0f : 0.0f);
    m_gpu[1] = vec4(m_near.cell, float(std::fmod(t * double(kAmbientHz), 1.0)), kHeightScale, float(m_fx.size()));
    m_gpu[2] = vec4(float(m_swell.oi), float(m_swell.oj), float(kN), m_swell.active ? 1.0f : 0.0f);
    m_gpu[3] = vec4(m_swell.cell, m_near.nearest.y, m_near.nearest.x, m_near.nearest.z);  // y: nivel del agua mas cercana
    if (m_near.active) {
        // por columna: altura (16 bits, +-4 m) y hondura (16 bits, 0..16 m) en un uint, y nivel en reposo
        struct Column {
            u32 heightDepth;
            float level;
        };
        auto* o = reinterpret_cast<Column*>(&m_gpu[kGpuHeader]);
        for (int s = 0; s < kN * kN; ++s) {
            const float y = glm::mix(m_near.prevY[s], m_near.y[s], alpha), d = m_near.level[s] - m_near.ground[s];
            o[s] = {u32(glm::clamp(y * 0.125f + 0.5f, 0.0f, 1.0f) * 65535.0f + 0.5f) | (u32(glm::clamp(d / 16.0f, 0.0f, 1.0f) * 65535.0f) << 16),
                    m_near.level[s]};
        }
    }
    const float swellAlpha = (alpha + (m_swellOdd ? 1.0f : 0.0f)) * 0.5f;
    m_drawSwellAlpha = swellAlpha;
    if (m_swell.active) {
        float* o = &m_gpu[kGpuHeader + kGpuNear].x;
        for (int s = 0; s < kN * kN; ++s) o[s] = glm::mix(m_swell.prevY[s], m_swell.y[s], swellAlpha);
    }
    vec4* o = &m_gpu[kGpuHeader + kGpuNear + kGpuSwell];
    for (size_t i = 0; i < m_fx.size(); ++i) {
        const Fx& f = m_fx[i];
        o[i * 2] = vec4(vec3(f.p), f.size);
        o[i * 2 + 1] = vec4(float(f.type) + std::min(f.age / f.life, 0.999f), f.angle, f.alpha, f.seed);
    }
}
} // namespace hz
