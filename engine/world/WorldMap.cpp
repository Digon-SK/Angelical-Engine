#include "WorldMap.h"
#include "core/Log.h"
#include <cstring>
#include <fstream>

namespace hz {

const char* biomeName(Biome b) {
    static const char* names[] = {"Mar", "Templado (satoyama)", "Bosque de cedros", "Hayedo", "Bosque boreal", "Alpino",
                                  "Volcanico", "Bambusal", "Subtropical", "Manglar", "Cedros milenarios", "Mar de arboles",
                                  "Dunas", "Karst", "Humedal", "Bosque de escarcha", "Colinas de flores", "Arces de otono",
                                  "Pinar costero", "Pradera de susuki", "Infiernos termales", "Valle de cerezos", "Ciudad (Edo)",
                                  "Pradera", "Bosque mixto caducifolio", "Laurisilva"};
    u32 i = u32(b);
    return i < u32(Biome::Count) ? names[i] : "?";
}

bool WorldMap::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        HZ_WARN("Mapa del mundo no encontrado: %s (se usa terreno procedural)", path.c_str());
        return false;
    }
    char magic[8];
    f.read(magic, 8);
    if (std::memcmp(magic, "HZMAP001", 8) != 0) {
        HZ_ERROR("Mapa del mundo con formato desconocido: %s", path.c_str());
        return false;
    }
    u32 n;
    float hdr[5], geo[4];
    f.read(reinterpret_cast<char*>(&n), 4);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    f.read(reinterpret_cast<char*>(geo), sizeof(geo));
    u32 lakes = 0;
    f.read(reinterpret_cast<char*>(&lakes), 4);
    m_lakes.resize(lakes);
    for (LakeInfo& l : m_lakes) {
        float v[5];
        f.read(reinterpret_cast<char*>(v), sizeof(v));
        l.min = vec2(v[0], v[1]);
        l.max = vec2(v[2], v[3]);
        l.level = v[4];
    }
    const size_t count = size_t(n) * n;
    m_height.resize(count);
    m_water.resize(count);
    m_rgba.resize(count);
    m_rough.resize(count);
    f.read(reinterpret_cast<char*>(m_height.data()), std::streamsize(count * 2));
    f.read(reinterpret_cast<char*>(m_water.data()), std::streamsize(count * 2));
    f.read(reinterpret_cast<char*>(m_rgba.data()), std::streamsize(count * 4));
    f.read(reinterpret_cast<char*>(m_rough.data()), std::streamsize(count));
    if (!f) {
        HZ_ERROR("Mapa del mundo truncado: %s", path.c_str());
        return false;
    }
    m_n = n;
    m_minX = hdr[0];
    m_minZ = hdr[1];
    m_size = hdr[2];
    m_hmin = hdr[3];
    m_hmax = hdr[4];
    m_invTex = double(n) / m_size;
    m_lon0 = geo[0];
    m_lat0 = geo[1];
    m_mLon = geo[2];
    m_mLat = geo[3];
    HZ_INFO("Mapa del mundo: %ux%u texeles, %.1f km de lado, %u lagos", n, n, m_size / 1000.0, lakes);
    // rios: fichero hermano (japan.hzmap -> japan_rivers.bin)
    const size_t dot = path.rfind('.');
    loadRivers((dot == std::string::npos ? path : path.substr(0, dot)) + "_rivers.bin");
    return true;
}

void WorldMap::loadRivers(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    char magic[8];
    f.read(magic, 8);
    if (!f || std::memcmp(magic, "HZRIV001", 8) != 0) {
        HZ_WARN("Rios con formato desconocido: %s", path.c_str());
        return;
    }
    u32 count = 0;
    f.read(reinterpret_cast<char*>(&count), 4);
    size_t samples = 0;
    for (u32 i = 0; i < count && f; ++i) {
        RiverInfo r;
        u8 len = 0;
        f.read(reinterpret_cast<char*>(&len), 1);
        r.name.resize(len);
        f.read(r.name.data(), len);
        u32 n = 0;
        f.read(reinterpret_cast<char*>(&n), 4);
        r.pts.resize(n);
        f.read(reinterpret_cast<char*>(r.pts.data()), std::streamsize(size_t(n) * sizeof(vec4)));
        samples += n;
        m_rivers.push_back(std::move(r));
    }
    if (!f) {
        HZ_ERROR("Rios truncados: %s", path.c_str());
        m_rivers.clear();
        return;
    }
    HZ_INFO("Rios: %zu (%.1f km de cauce)", m_rivers.size(), double(samples) * 6.0 / 1000.0);
}

bool WorldMap::isRiver(double x, double z) const {
    if (!m_n || !inside(x, z)) return false;
    const u32 ix = std::min(u32((x - m_minX) * m_invTex), m_n - 1), iz = std::min(u32((z - m_minZ) * m_invTex), m_n - 1);
    return (m_water[size_t(iz) * m_n + ix] & 1u) != 0;
}

bool WorldMap::inside(double x, double z) const {
    return x >= m_minX && z >= m_minZ && x < m_minX + m_size && z < m_minZ + m_size;
}

float WorldMap::heightTexel(i32 x, i32 z) const {
    x = std::clamp(x, 0, i32(m_n) - 1);
    z = std::clamp(z, 0, i32(m_n) - 1);
    return m_hmin + float(m_height[size_t(z) * m_n + size_t(x)]) * ((m_hmax - m_hmin) / 65535.0f);
}

float WorldMap::height(double x, double z) const {
    if (!m_n) return 0.0f;
    // fuera del mapa: oceano profundo
    const double u = (x - m_minX) * m_invTex - 0.5, v = (z - m_minZ) * m_invTex - 0.5;
    if (u < -2.0 || v < -2.0 || u > double(m_n) + 1.0 || v > double(m_n) + 1.0) return -80.0f;
    const i32 ix = i32(std::floor(u)), iz = i32(std::floor(v));
    const float fx = float(u - ix), fz = float(v - iz);
    auto cr = [](float p0, float p1, float p2, float p3, float t) {
        return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
    };
    float rows[4];
    for (int j = 0; j < 4; ++j) {
        const i32 zz = iz - 1 + j;
        rows[j] = cr(heightTexel(ix - 1, zz), heightTexel(ix, zz), heightTexel(ix + 1, zz), heightTexel(ix + 2, zz), fx);
    }
    return cr(rows[0], rows[1], rows[2], rows[3], fz);
}

vec2 WorldMap::gradient(double x, double z) const {
    if (!m_n) return vec2(0.0f);
    const double u = (x - m_minX) * m_invTex - 0.5, v = (z - m_minZ) * m_invTex - 0.5;
    const i32 ix = i32(std::floor(u)), iz = i32(std::floor(v));
    const float fx = float(u - ix), fz = float(v - iz);
    const float inv = float(m_invTex);
    // la celda de 2x2 texeles: diferencias a lo largo de x y de z, interpoladas
    const float h00 = heightTexel(ix, iz), h10 = heightTexel(ix + 1, iz), h01 = heightTexel(ix, iz + 1), h11 = heightTexel(ix + 1, iz + 1);
    return vec2(glm::mix(h10 - h00, h11 - h01, fz), glm::mix(h01 - h00, h11 - h10, fx)) * inv;
}

float WorldMap::waterLevel(double x, double z) const {
    if (!m_n || !inside(x, z)) return 0.0f;
    const u32 ix = std::min(u32((x - m_minX) * m_invTex), m_n - 1), iz = std::min(u32((z - m_minZ) * m_invTex), m_n - 1);
    return m_hmin + float(m_water[size_t(iz) * m_n + ix]) * ((m_hmax - m_hmin) / 65535.0f);
}

Biome WorldMap::biome(double x, double z) const {
    if (!m_n || !inside(x, z)) return Biome::Ocean;
    const u32 ix = std::min(u32((x - m_minX) * m_invTex), m_n - 1), iz = std::min(u32((z - m_minZ) * m_invTex), m_n - 1);
    const u8 b = u8(m_rgba[size_t(iz) * m_n + ix] >> 24);
    return b < u8(Biome::Count) ? Biome(b) : Biome::Temperate;
}

float WorldMap::roughness(double x, double z) const {
    if (!m_n) return 0.0f;
    const double u = std::clamp((x - m_minX) * m_invTex - 0.5, 0.0, double(m_n) - 1.001);
    const double v = std::clamp((z - m_minZ) * m_invTex - 0.5, 0.0, double(m_n) - 1.001);
    const u32 ix = u32(u), iz = u32(v);
    const float fx = float(u - ix), fz = float(v - iz);
    auto at = [&](u32 a, u32 b) { return float(m_rough[size_t(b) * m_n + a]) / 255.0f; };
    return glm::mix(glm::mix(at(ix, iz), at(ix + 1, iz), fx), glm::mix(at(ix, iz + 1), at(ix + 1, iz + 1), fx), fz);
}

vec3 WorldMap::color(double x, double z) const {
    if (!m_n || !inside(x, z)) return vec3(0.5f);
    const u32 ix = std::min(u32((x - m_minX) * m_invTex), m_n - 1), iz = std::min(u32((z - m_minZ) * m_invTex), m_n - 1);
    const u32 c = m_rgba[size_t(iz) * m_n + ix];
    return vec3(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u)) / 255.0f;
}

dvec3 WorldMap::fromLonLat(double lon, double lat) const {
    const double x = (lon - m_lon0) * m_mLon, z = -(lat - m_lat0) * m_mLat;
    return dvec3(x, height(x, z), z);
}

void WorldMap::toLonLat(double x, double z, double& lon, double& lat) const {
    lon = m_lon0 + x / m_mLon;
    lat = m_lat0 - z / m_mLat;
}
} // namespace hz
