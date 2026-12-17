#include "TimeCycle.h"
#include "core/Log.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <glaze/json.hpp>

// Reflexion de glaze: los vec3 van como [r, g, b]; TimeCycleKey y PaintedSky son agregados y glaze
// toma los nombres de sus campos tal cual (hour, sun, ambientSky, ..., sky.top, ...).
template <>
struct glz::meta<glm::vec3> {
    using T = glm::vec3;
    static constexpr auto value = glz::array(&T::x, &T::y, &T::z);
};
template <>
struct glz::meta<hz::TimeCycle> {
    using T = hz::TimeCycle;
    static constexpr auto value = glz::object("enabled", &T::enabled, "keys", &T::keys);
};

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

namespace {
// Escritura legible: indentado de 2 y cada color [r, g, b] en una sola linea
struct WriteOpts : glz::opts {
    uint8_t indentation_width = 2;
    bool new_lines_in_arrays = false;
};
constexpr WriteOpts kWriteOpts = [] {
    WriteOpts o{};
    o.prettify = true;
    return o;
}();
// Lectura: admite comentarios (JSONC) y rechaza claves desconocidas (una errata no pasa en silencio)
constexpr glz::opts kReadOpts{.comments = true};

bool endsWith(const std::string& s, const char* suffix) {
    const size_t n = std::char_traits<char>::length(suffix);
    return s.size() >= n && std::equal(s.end() - std::ptrdiff_t(n), s.end(), suffix, [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == b;
    });
}
} // namespace

bool TimeCycle::load(const std::string& path) {
    if (!endsWith(path, ".json")) return loadLegacyDat(path);
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string buffer((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    TimeCycle loaded;
    if (const auto ec = glz::read<kReadOpts>(loaded, buffer)) {
        HZ_ERROR("Timecyc: %s no se pudo leer:\n%s", path.c_str(), glz::format_error(ec, buffer).c_str());
        return false;
    }
    if (loaded.keys.empty()) {
        HZ_ERROR("Timecyc: %s no tiene franjas", path.c_str());
        return false;
    }
    for (TimeCycleKey& k : loaded.keys) k.hour = std::fmod(std::fmod(k.hour, 24.0f) + 24.0f, 24.0f);
    keys = std::move(loaded.keys);
    enabled = loaded.enabled;
    sort();
    return true;
}

bool TimeCycle::save(const std::string& path) const {
    std::string buffer;
    if (const auto ec = glz::write<kWriteOpts>(*this, buffer)) {
        HZ_ERROR("Timecyc: no se pudo serializar (%s)", glz::format_error(ec, buffer).c_str());
        return false;
    }
    buffer += '\n';
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(buffer.data(), std::streamsize(buffer.size()));
    return bool(f);
}

// Formato anterior (timecyc.dat): una linea de kFloatsPerKey numeros por franja. Solo se lee, para
// migrar archivos viejos a JSON.
bool TimeCycle::loadLegacyDat(const std::string& path) {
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
    out.sunSize = A.sunSize + (B.sunSize - A.sunSize) * t;  // (va aparte: el formato .dat antiguo no lo tiene)
    out.volCloudLit = glm::mix(A.volCloudLit, B.volCloudLit, t);  // (igual)
    out.volCloudShade = glm::mix(A.volCloudShade, B.volCloudShade, t);
    out.hour = hour;
    return out;
}
} // namespace hz
