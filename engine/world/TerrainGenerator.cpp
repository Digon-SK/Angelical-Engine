#include "TerrainGenerator.h"

namespace hz {
namespace {
u32 cellHash(i32 x, i32 z, u32 salt) {
    u32 n = u32(x) * 73856093u ^ u32(z) * 19349663u ^ salt * 83492791u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return n ^ (n >> 16);
}
float hashUnit(u32 h) { return float(h & 0xffffu) / 65535.0f; }

// Laderas de roca en las zonas empinadas: suaves pero irregulares, sin escalones. El macizo se
// deforma (domain warp) y recibe espolones afilados, barrancos en V que bajan por la ladera y
// abultamientos de varias decenas de metros. Escalas de 60-300 m: se leen con la malla de 8 m y de
// lejos, y no dejan repisas planas apiladas como una piramide.
float cliffRock(const Noise& n, const Noise& d, double x, double z, float b, float steep) {
    const double wx = x + 110.0 * n.simplex(x / 340.0 + 11.7, z / 340.0 - 3.1);
    const double wz = z + 110.0 * n.simplex(x / 340.0 - 7.9, z / 340.0 + 5.3);
    const float spur = d.ridged(wx / 210.0, wz / 210.0, 3);              // crestas y espolones
    const float gully = d.ridged(wx / 85.0 + 3.3, wz / 85.0 - 8.1, 2);   // lineas de barranco
    const float lumps = n.fbm(wx / 120.0 - 4.2, wz / 120.0 + 9.6, 3);     // abultamientos y hombros
    const float k = 1.0f + 1.2f * steep;  // las laderas mas empinadas (picos) se rompen mas
    return b + k * ((spur * spur - 0.3f) * 24.0f - gully * gully * gully * 14.0f + lumps * 12.0f);
}
} // namespace

TerrainGenerator::TerrainGenerator(const TerrainParams& params)
    : m_params(params), m_noise(params.seed), m_warp(params.seed * 747796405u + 1u), m_detail(params.seed ^ 0x9E3779B9u) {}

void TerrainGenerator::setWorldMap(std::shared_ptr<const WorldMap> map) {
    m_map = std::move(map);
    m_rivers.reset();
    if (m_map && m_map->loaded()) {
        m_params.minHeight = m_map->heightMin() - 20.0f;
        m_params.maxHeight = m_map->heightMax() + 40.0f;
        if (!m_map->rivers().empty()) m_rivers = std::make_shared<RiverNet>(m_map->rivers());
    }
}

Biome TerrainGenerator::biome(double x, double z) const {
    if (!m_map) return Biome::Temperate;
    const double jx = 22.0 * m_detail.simplex(x / 37.0, z / 37.0), jz = 22.0 * m_detail.simplex(x / 37.0 + 51.3, z / 37.0 - 7.1);
    return m_map->biome(x + jx, z + jz);
}

// Altura con mapa: macro horneada (bicubica) + detalle procedural escalado por la rugosidad.
// El detalle se apaga en la costa y en las orillas para no romper playas ni niveles de agua.
float TerrainGenerator::mapHeight(double x, double z) const {
    const WorldMap& m = *m_map;
    const float base = m.height(x, z);
    const float rough = m.roughness(x, z);
    // crestas y canchales en montana; ondulacion suave en tierras bajas
    float ridge = m_noise.ridged(x / 420.0, z / 420.0, 4);           // 0..1
    float hills = m_noise.fbm(x / 220.0, z / 220.0, 4);              // -1..1
    float micro = m_detail.fbm(x / 23.0, z / 23.0, 3);
    float land = smoothstep(1.0f, 7.0f, base);
    float detail = (ridge - 0.45f) * 20.0f * rough + hills * (2.5f + 6.0f * rough) + micro * (0.35f + 1.0f * rough);
    // orillas de lagos: sin detalle cerca del nivel del agua
    const float wl = m.waterLevel(x, z);
    if (wl > 0.5f) land *= smoothstep(0.5f, 6.0f, std::abs(base - wl));
    float h = base + detail * land;
    if (base < 0.0f) h = base + micro * 0.6f;  // fondo marino
    // zonas empinadas: roca irregular con espolones y barrancos (no en la ciudad ni en las orillas)
    if (land > 0.0f) {
        const vec2 g = m.gradient(x, z);
        float cliff = smoothstep(0.28f, 0.62f, glm::length(g)) * land;
        if (cliff > 0.0f && m.biome(x, z) == Biome::City) cliff = 0.0f;
        if (cliff > 0.0f) {
            const float steep = smoothstep(0.6f, 1.4f, glm::length(g));
            h = glm::mix(h, cliffRock(m_noise, m_detail, x, z, base + detail * 0.5f, steep) + micro * 0.8f, cliff);
        }
    }
    if (m_landmarks) {
        float lh;
        if (m_landmarks->apply(x, z, base, h - base, lh)) h = lh;
    }
    // los rios se tallan los ultimos: cruzan parajes y la llanura de Edo hasta su desembocadura
    if (m_rivers) h = m_rivers->apply(x, z, h);
    return h;
}

float TerrainGenerator::waterLevel(double x, double z) const {
    float w = -1000.0f;
    if (m_map && m_map->loaded()) {
        const float wl = m_map->waterLevel(x, z);
        if (wl > 0.5f) w = wl;
    }
    if (m_landmarks) w = std::max(w, m_landmarks->waterLevel(x, z));
    return w;
}

float TerrainGenerator::height(double x, double z) const {
    const double s = kSurfaceSpacing;
    const double cx = std::floor(x / s), cz = std::floor(z / s);
    const float fx = float(x / s - cx), fz = float(z / s - cz);
    const double x0 = cx * s, z0 = cz * s;
    const float h00 = fieldHeight(x0, z0), h10 = fieldHeight(x0 + s, z0);
    const float h01 = fieldHeight(x0, z0 + s), h11 = fieldHeight(x0 + s, z0 + s);
    // diagonales en tablero (patron 4-8 de la triangulacion RTIN del terreno a pleno detalle)
    if (((i64(cx) + i64(cz)) & 1) != 0) {  // diagonal (1,0)-(0,1)
        if (fx + fz <= 1.0f) return h00 + (h10 - h00) * fx + (h01 - h00) * fz;
        return h11 + (h01 - h11) * (1.0f - fx) + (h10 - h11) * (1.0f - fz);
    }
    if (fx >= fz) return h00 + (h10 - h00) * fx + (h11 - h10) * fz;  // diagonal (0,0)-(1,1)
    return h00 + (h01 - h00) * fz + (h11 - h01) * fx;
}

float TerrainGenerator::fieldHeight(double x, double z) const {
    if (m_map && m_map->loaded()) return mapHeight(x, z);
    const TerrainParams& p = m_params;
    // Deformacion de dominio: rompe la regularidad del ruido (costas y cordilleras organicas)
    double wx = x + p.warpStrength * m_warp.fbm(x / 3200.0, z / 3200.0, 3);
    double wz = z + p.warpStrength * m_warp.fbm(x / 3200.0 + 91.7, z / 3200.0 - 13.3, 3);

    // Continentalidad: oceano -> costa -> interior
    float c = m_noise.fbm(wx * p.continentScale, wz * p.continentScale, 5);
    float land = smoothstep(-0.32f, 0.08f, c);
    float base = glm::mix(-70.0f, 6.0f, land) + 55.0f * land * glm::max(c, 0.0f);

    // Colinas con erosion aproximada
    float hills = m_noise.erosionFbm(wx * p.hillScale, wz * p.hillScale, 7);
    base += hills * p.hillHeight * land;

    // Montanas: crestas ridged moduladas por una mascara de cordillera
    float mask = smoothstep(0.02f, 0.55f, c + 0.35f * m_detail.simplex(x / 7000.0, z / 7000.0));
    if (mask > 0.0f) {
        float r = m_noise.ridged(wx * p.mountainScale, wz * p.mountainScale, 8);
        base += std::pow(r, 1.7f) * p.mountainHeight * mask;
    }

    // Mesetas suaves (terrazas) en zonas secas
    float plateau = smoothstep(0.35f, 0.6f, m_detail.fbm(x / 9000.0, z / 9000.0, 2));
    if (plateau > 0.0f && base > 40.0f) {
        float step = 45.0f;
        float terr = std::floor(base / step) * step + step * smoothstep(0.75f, 1.0f, std::fmod(base, step) / step);
        base = glm::mix(base, terr, plateau * 0.6f);
    }
    return base;
}

vec3 TerrainGenerator::normal(double x, double z, float eps) const {
    float hl = height(x - eps, z), hr = height(x + eps, z);
    float hd = height(x, z - eps), hu = height(x, z + eps);
    return glm::normalize(vec3(hl - hr, 2.0f * eps, hd - hu));
}

TerrainMaterial TerrainGenerator::material(double x, double z, float h, const vec3& n) const {
    const TerrainParams& p = m_params;
    float slope = 1.0f - n.y;  // 0 plano, 1 vertical
    float detail = m_detail.simplex(x / 60.0, z / 60.0);
    float moisture = 0.5f + 0.5f * m_detail.fbm(x / 4000.0 + 7.0, z / 4000.0 - 3.0, 3);

    TerrainMaterial m{};
    m.rock = smoothstep(0.18f + detail * 0.04f, 0.32f, slope);
    float snowLine = p.snowLine + detail * 40.0f - moisture * 60.0f;
    if (m_map && m_map->loaded()) {
        // la nieve baja con la latitud: los Alpes nevados en su mitad alta, Tohoku desde las colinas y
        // Hokkaido casi entero (salvo las llanuras de la costa); Kyushu casi sin nieve
        double lon, lat;
        m_map->toLonLat(x, z, lon, lat);
        snowLine = 390.0f - float(lat - 35.0) * 38.0f + detail * 25.0f;
        if (m_landmarks) snowLine += m_landmarks->snowShift(x, z);
        const Biome b = m_map->biome(x, z);
        moisture = (b == Biome::Wetland || b == Biome::Mangrove || b == Biome::AncientCedar || b == Biome::SeaOfTrees) ? 0.9f
                 : (b == Biome::Laurel) ? 0.75f
                 : (b == Biome::Dunes || b == Biome::Volcanic || b == Biome::Karst) ? 0.15f : moisture;
        // en el norte la nieve se agarra tambien a laderas mas empinadas
        const float grip = 0.1f * glm::clamp(float(lat - 38.0) / 3.0f, 0.0f, 1.0f);
        m.snow = smoothstep(snowLine, snowLine + 60.0f, h) * (1.0f - smoothstep(0.35f + grip, 0.55f + grip, slope));
        if (b == Biome::Rime) m.snow = std::max(m.snow, 0.8f * (1.0f - smoothstep(0.4f, 0.6f, slope)));  // escarcha
        m.sand = 0.0f;  // las playas y dunas vienen pintadas en el mapa de color
        if (m_landmarks) {
            m.sand = m_landmarks->sand(x, z) * (1.0f - smoothstep(0.35f, 0.6f, slope));
            m.rock *= 1.0f - m.sand;
        }
        m.rock *= (1.0f - m.snow);
        m.moisture = moisture;
        return m;
    }
    m.snow = smoothstep(snowLine, snowLine + 60.0f, h) * (1.0f - smoothstep(0.35f, 0.55f, slope));
    m.sand = (1.0f - smoothstep(p.seaLevel + p.beachHeight - 1.0f, p.seaLevel + p.beachHeight + 2.0f + detail * 2.0f, h)) *
             (1.0f - m.rock);
    m.rock *= (1.0f - m.snow);
    m.moisture = moisture;
    return m;
}
} // namespace hz
