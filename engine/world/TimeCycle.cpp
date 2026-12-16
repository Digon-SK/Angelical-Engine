#include "TimeCycle.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace hz {

PaintedSky paintedSkyForElevation(float e) {
    // Cielo pintado (cielos de N64/PS2): azul real intenso arriba, azul vivo en medio, horizonte
    // blanco azulado; atardecer naranja y violeta; noche azul tinta. Colores de pantalla (sRGB).
    struct Key { float e; vec3 top, mid, hor, band, lit, shade; };
    static const Key keys[] = {
        {-0.30f, {0.02f, 0.03f, 0.12f}, {0.04f, 0.07f, 0.20f}, {0.09f, 0.13f, 0.30f}, {0.13f, 0.17f, 0.34f}, {0.30f, 0.34f, 0.50f}, {0.14f, 0.16f, 0.30f}},
        {-0.06f, {0.10f, 0.12f, 0.38f}, {0.32f, 0.26f, 0.55f}, {0.78f, 0.45f, 0.48f}, {0.90f, 0.58f, 0.50f}, {0.75f, 0.55f, 0.62f}, {0.38f, 0.30f, 0.50f}},
        {0.06f, {0.20f, 0.22f, 0.60f}, {0.52f, 0.42f, 0.72f}, {0.98f, 0.62f, 0.45f}, {1.00f, 0.80f, 0.58f}, {1.00f, 0.86f, 0.70f}, {0.72f, 0.55f, 0.70f}},
        {0.25f, {0.15f, 0.27f, 0.78f}, {0.36f, 0.52f, 0.92f}, {0.82f, 0.80f, 0.86f}, {0.96f, 0.90f, 0.85f}, {1.00f, 0.96f, 0.88f}, {0.80f, 0.82f, 0.95f}},
        {0.50f, {0.13f, 0.24f, 0.80f}, {0.30f, 0.48f, 0.93f}, {0.64f, 0.76f, 0.95f}, {0.80f, 0.87f, 0.96f}, {0.98f, 0.99f, 1.00f}, {0.80f, 0.86f, 0.98f}},
    };
    size_t i = 0;
    while (i + 2 < std::size(keys) && e > keys[i + 1].e) ++i;
    const Key& a = keys[i];
    const Key& b = keys[i + 1];
    float t = glm::clamp((e - a.e) / (b.e - a.e), 0.0f, 1.0f);
    t = t * t * (3.0f - 2.0f * t);
    PaintedSky s;
    s.top = glm::mix(a.top, b.top, t);
    s.mid = glm::mix(a.mid, b.mid, t);
    s.horizon = glm::mix(a.hor, b.hor, t);
    s.band = glm::mix(a.band, b.band, t);
    s.cloudLit = glm::mix(a.lit, b.lit, t);
    s.cloudShade = glm::mix(a.shade, b.shade, t);
    return s;
}

namespace {
// orden de las columnas del archivo (y de la interpolacion)
template <class F>
void forEachValue(TimeCycleKey& k, F&& f) {
    f(k.hour);
    for (vec3* v : {&k.sun, &k.ambientSky, &k.ambientGround, &k.fog})
        for (int c = 0; c < 3; ++c) f((*v)[c]);
    f(k.exposure);
    f(k.fogDensity);
    for (vec3* v : {&k.sky.top, &k.sky.mid, &k.sky.horizon, &k.sky.band, &k.sky.cloudLit, &k.sky.cloudShade})
        for (int c = 0; c < 3; ++c) f((*v)[c]);
    for (int c = 0; c < 3; ++c) f(k.filterTint[c]);
    f(k.filterAmount);
    f(k.trails);
    for (vec3* v : {&k.water.deep, &k.water.tint, &k.water.reflection})
        for (int c = 0; c < 3; ++c) f((*v)[c]);
}
} // namespace

void TimeCycle::sort() {
    std::sort(keys.begin(), keys.end(), [](const TimeCycleKey& a, const TimeCycleKey& b) { return a.hour < b.hour; });
}

bool TimeCycle::load(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::vector<TimeCycleKey> loaded;
    bool en = true;
    std::string line;
    while (std::getline(f, line)) {
        const size_t c = line.find('#');
        if (c != std::string::npos) line.resize(c);
        if (line.find("enabled") != std::string::npos) {
            en = line.find('1') != std::string::npos || line.find("true") != std::string::npos;
            continue;
        }
        std::istringstream ss(line);
        std::vector<float> v;
        float x;
        while (ss >> x) v.push_back(x);
        if (int(v.size()) != kFloatsPerKey && int(v.size()) != kFloatsWithoutWater) continue;
        TimeCycleKey k;
        size_t i = 0;
        forEachValue(k, [&](float& dst) {
            if (i < v.size()) dst = v[i];
            ++i;
        });
        k.hour = std::fmod(std::fmod(k.hour, 24.0f) + 24.0f, 24.0f);
        loaded.push_back(k);
    }
    if (loaded.empty()) return false;
    keys = std::move(loaded);
    enabled = en;
    sort();
    return true;
}

bool TimeCycle::save(const std::string& path) const {
    std::ofstream f(path);
    if (!f) return false;
    f << "# Angelical Engine - ciclo de tiempo (timecyc). Una linea por franja horaria; entre franjas se\n"
         "# interpola linealmente. Se edita en el juego con Ctrl+M (pagina Timecyc).\n"
         "# Columnas:\n"
         "#  hora | sol (luz directa, lineal HDR) r g b | ambiente cielo r g b | ambiente suelo r g b |\n"
         "#  niebla r g b | exposicion | densidad de niebla (x) |\n"
         "#  cielo arriba r g b | cielo medio | horizonte | banda | nube con luz | nube en sombra (sRGB 0-1) |\n"
         "#  filtro de color r g b | cantidad de filtro (x post.vc_glow) | trails (x post.trail_persistence) |\n"
         "#  agua honda r g b | tinte de lo sumergido r g b | tinte del reflejo r g b (sRGB; en blanco = los de ICO)\n";
    f << "enabled = " << (enabled ? 1 : 0) << "\n";
    for (TimeCycleKey k : keys) {
        bool first = true;
        int col = 0;
        forEachValue(k, [&](float& v) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), first ? "%5.2f" : " %.4g", v);
            f << buf;
            // separadores visuales entre grupos
            ++col;
            if (col == 1 || col == 13 || col == 15 || col == 33 || col == 38) f << " ";
            first = false;
        });
        f << "\n";
    }
    return true;
}

TimeCycleKey TimeCycle::sample(float hour) const {
    if (keys.empty()) return {};
    if (keys.size() == 1) return keys[0];
    hour = std::fmod(std::fmod(hour, 24.0f) + 24.0f, 24.0f);
    // franja anterior y siguiente con vuelta de 24 h
    size_t b = 0;
    while (b < keys.size() && keys[b].hour <= hour) ++b;
    const TimeCycleKey& A = keys[(b + keys.size() - 1) % keys.size()];
    const TimeCycleKey& B = keys[b % keys.size()];
    float span = B.hour - A.hour;
    if (span <= 0.0f) span += 24.0f;
    float d = hour - A.hour;
    if (d < 0.0f) d += 24.0f;
    const float t = std::clamp(d / span, 0.0f, 1.0f);
    TimeCycleKey a = A, bk = B, out;
    std::vector<float> va, vb;
    forEachValue(a, [&](float& v) { va.push_back(v); });
    forEachValue(bk, [&](float& v) { vb.push_back(v); });
    size_t i = 0;
    forEachValue(out, [&](float& v) { v = va[i] + (vb[i] - va[i]) * t; ++i; });
    out.hour = hour;
    return out;
}
} // namespace hz
