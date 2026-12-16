#pragma once
#include "Landmarks.h"
#include "Noise.h"
#include "Rivers.h"
#include "WorldMap.h"
#include <memory>
#include "core/MathUtil.h"

namespace hz {

struct TerrainParams {
    u32 seed = 20261213;
    float seaLevel = 0.0f;
    float continentScale = 1.0f / 14000.0f;
    float mountainHeight = 950.0f;
    float mountainScale = 1.0f / 2600.0f;
    float hillHeight = 110.0f;
    float hillScale = 1.0f / 1100.0f;
    float warpStrength = 450.0f;
    float snowLine = 520.0f;
    float beachHeight = 3.5f;
    // limites globales aproximados (para culling de nodos no generados)
    float minHeight = -160.0f;
    float maxHeight = 1250.0f;
};

// Pesos de material empaquetados por vertice: roca, nieve, arena, humedad (pasto = resto)
struct TerrainMaterial {
    float rock, snow, sand, moisture;
};

// Funcion de altura determinista y sin estado mutable: segura para llamarse desde
// cualquier hilo (render, fisica, gameplay) a la vez.
class TerrainGenerator {
public:
    explicit TerrainGenerator(const TerrainParams& params = {});
    const TerrainParams& params() const { return m_params; }

    // Mapa del mundo horneado (Japon): si existe, define costas, montanas, lagos y biomas y el
    // ruido solo anade detalle. Llamar antes de empezar a generar terreno.
    void setWorldMap(std::shared_ptr<const WorldMap> map);
    const WorldMap* worldMap() const { return m_map.get(); }
    // Rios del mapa (cauce fino): nullptr sin mapa o sin rios
    const RiverNet* rivers() const { return m_rivers.get(); }
    // Parajes (gargantas, circos, estanques, dunas) sobre el mapa. Llamar antes de generar terreno.
    void setLandmarks(std::shared_ptr<const LandmarkSet> set) { m_landmarks = std::move(set); }
    const LandmarkSet* landmarks() const { return m_landmarks.get(); }
    // Nivel del agua: lagos del mapa y agua de los parajes (-1000 = sin agua)
    float waterLevel(double x, double z) const;
    // Bioma con fronteras irregulares (consulta desplazada por ruido)
    Biome biome(double x, double z) const;

    // Altura de la superficie dibujada: la rejilla de LOD0 del terreno (un vertice cada kSurfaceSpacing m,
    // diagonales alternas). Personajes, arboles y edificios se apoyan en lo mismo que se ve.
    float height(double x, double z) const;
    // Altura del campo continuo (mapa + detalle) en un punto: solo para generar los vertices.
    float fieldHeight(double x, double z) const;
    static constexpr double kSurfaceSpacing = 8.0;
    TerrainMaterial material(double x, double z, float h, const vec3& normal) const;
    vec3 normal(double x, double z, float eps = 1.0f) const;

private:
    TerrainParams m_params;
    Noise m_noise;
    Noise m_warp;
    Noise m_detail;
    std::shared_ptr<const WorldMap> m_map;
    std::shared_ptr<const LandmarkSet> m_landmarks;
    std::shared_ptr<const RiverNet> m_rivers;
    float mapHeight(double x, double z) const;
};
} // namespace hz
