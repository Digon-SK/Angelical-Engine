#pragma once
#include "WorldMap.h"
#include <vector>

namespace hz {

// ---------------------------------------------------------------------------------------
// Rios del mapa horneado a pleno detalle. El mapa (texeles de ~19 m) ya trae el valle tallado y el
// nivel del agua en la franja del cauce; aqui se talla el cauce fino con sus orillas:
//   - lecho bajo el agua dentro del semiancho;
//   - orilla que sube a nivel + margen en unos metros;
//   - las orillas cercanas no quedan por debajo del agua (relleno), para que el agua no se derrame
//     por donde la macro bicubica se hunde.
// Todos los cauces se combinan a la vez: el lecho de un afluente corta la orilla del principal.
// Los tramos con el nivel a cota de mar (<= kSeaFilled) los llena el mar: lecho bajo 0.
// Sin estado mutable tras construirse: seguro desde cualquier hilo.
// ---------------------------------------------------------------------------------------
class RiverNet {
public:
    static constexpr float kSeaFilled = 0.55f;
    explicit RiverNet(const std::vector<RiverInfo>& rivers);
    bool empty() const { return m_chunks.empty(); }
    // Altura con los cauces tallados
    float apply(double x, double z, float h) const;
    // Rio mas cercano a (x, z) dentro de 'maxDist' (indice en WorldMap::rivers()), o -1
    int nearest(double x, double z, float maxDist, float* dist = nullptr) const;
    // Hay algun cauce a menos de 'radius' del punto (para dibujar el agua solo cuando hace falta)
    bool anyWithin(vec2 p, float radius) const;

private:
    struct Chunk {
        vec2 min, max;      // caja con el alcance del tallado
        u32 river, first;   // segmentos [first, first + count)
        u32 count;
    };
    std::vector<vec4> m_pts;
    std::vector<u32> m_riverOf;  // rio de cada muestra
    std::vector<Chunk> m_chunks;
    // rejilla uniforme: celdas con los trozos que las tocan (CSR)
    vec2 m_gridMin{0.0f};
    float m_cell = 128.0f;
    i32 m_gw = 0, m_gh = 0;
    std::vector<u32> m_cellStart, m_cellItems;
    template <class F> void forChunks(vec2 p, F&& f) const;
};
} // namespace hz
