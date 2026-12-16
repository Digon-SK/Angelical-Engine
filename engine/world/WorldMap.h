#pragma once
#include "core/MathUtil.h"
#include <string>
#include <vector>

namespace hz {

// Biomas del mapa horneado (deben coincidir con tools/japan_map.py)
enum class Biome : u8 {
    Ocean = 0, Temperate, Cedar, Beech, Boreal, Alpine, Volcanic, Bamboo, Subtropical, Mangrove, AncientCedar,
    SeaOfTrees, Dunes, Karst, Wetland, Rime, Flowers, Autumn, CoastalPine, Susuki, Hells, Blossom, City,
    Meadow, Mixed, Laurel, Count
};
const char* biomeName(Biome b);

// Rio horneado (tools/japan_rivers.py): muestras del cauce cada ~6 m de la fuente a la desembocadura
struct RiverInfo {
    std::string name;
    std::vector<vec4> pts;  // x, z (mundo), nivel del agua, semiancho del cauce
};

struct LakeInfo {
    vec2 min, max;   // caja en el mundo (x, z)
    float level;     // nivel del agua (m)
};

// ---------------------------------------------------------------------------
// Mapa del mundo horneado offline (tools/japan_map.py): altura macro, nivel del agua,
// color de suelo pintado + bioma por texel, rugosidad (cuanto detalle procedural anadir).
// Solo lectura tras load(): seguro desde cualquier hilo.
// ---------------------------------------------------------------------------
class WorldMap {
public:
    bool load(const std::string& path);
    bool loaded() const { return m_n > 0; }

    float height(double x, double z) const;        // bicubica (Catmull-Rom)
    vec2 gradient(double x, double z) const;       // pendiente de la macro (diferencias de texel, bilineal): barata
    float waterLevel(double x, double z) const;    // -1000 = tierra sin agua; 0 = mar; >0 lago o rio
    bool isRiver(double x, double z) const;        // el texel es de la franja de un rio (bit bajo del nivel)
    Biome biome(double x, double z) const;         // texel mas cercano
    float roughness(double x, double z) const;     // 0..1 bilineal
    vec3 color(double x, double z) const;          // rgb de pantalla bilineal
    bool inside(double x, double z) const;

    dvec3 fromLonLat(double lon, double lat) const;  // a coordenadas del mundo (y = altura)
    void toLonLat(double x, double z, double& lon, double& lat) const;

    u32 resolution() const { return m_n; }
    double minX() const { return m_minX; }
    double minZ() const { return m_minZ; }
    double worldSize() const { return m_size; }
    float heightMin() const { return m_hmin; }
    float heightMax() const { return m_hmax; }
    const std::vector<LakeInfo>& lakes() const { return m_lakes; }
    const std::vector<RiverInfo>& rivers() const { return m_rivers; }
    // Datos crudos para subir a la GPU
    const std::vector<u16>& heightData() const { return m_height; }
    const std::vector<u16>& waterData() const { return m_water; }
    const std::vector<u32>& colorData() const { return m_rgba; }

private:
    float heightTexel(i32 x, i32 z) const;
    u32 m_n = 0;
    double m_minX = 0, m_minZ = 0, m_size = 1, m_invTex = 1;
    float m_hmin = 0, m_hmax = 1;
    double m_lon0 = 0, m_lat0 = 0, m_mLon = 1, m_mLat = 1;
    std::vector<u16> m_height, m_water;
    std::vector<u32> m_rgba;
    std::vector<u8> m_rough;
    std::vector<LakeInfo> m_lakes;
    std::vector<RiverInfo> m_rivers;
    void loadRivers(const std::string& path);
};
} // namespace hz
