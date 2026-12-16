#pragma once
#include "Noise.h"
#include "core/MathUtil.h"
#include <functional>
#include <vector>

namespace hz {

// Masa de agua definida en tiempo de ejecucion (estanques, rio de una garganta): se dibuja como
// un lago (rejilla a su nivel dentro de la caja) con profundidad y color propios.
struct WaterBody {
    vec2 min, max;              // caja en el mundo (x, z)
    float level = 0.0f;         // nivel del agua (m)
    float depth = 3.0f;         // profundidad aparente (color y transparencia)
    vec3 tint{0.05f, 0.16f, 0.12f};  // color en lo somero (lineal); lo hondo es mas oscuro
};

// ---------------------------------------------------------------------------------------
// Parajes: modificaciones analiticas del relieve por encima del mapa horneado (que tiene
// texeles de ~18 m). Sirven para lo que el mapa no puede resolver: gargantas de paredes
// verticales, circos glaciares, estanques, cascadas talladas en un acantilado o campos de dunas.
// Todo es determinista y sin estado mutable: seguro desde cualquier hilo (terreno, fisica,
// vegetacion). Cada primitiva tiene su caja para descartar rapido.
// ---------------------------------------------------------------------------------------
struct LmFlatten {   // explanada: lleva el suelo a 'level' (con algo del detalle original)
    vec2 center;
    float radius, falloff, level;
    float keepDetail = 0.25f;
};
struct LmRect {     // explanada rectangular (girada): plataformas, ciudades. level < -999 = solo suaviza
    vec2 center, half;
    float rotation = 0.0f;       // radianes (eje X local -> (cos, sin) en xz)
    float level = -1000.0f;
    float falloff = 30.0f;       // transicion fuera del rectangulo
    float keepDetail = 0.1f;     // fraccion del ruido de detalle que se conserva
    bool landOnly = true;        // no levanta el fondo marino (la costa queda como muelle)
    float grade = 0.0f;          // rampa: pendiente a lo largo del eje X local (m por m)
};
struct LmBowl {      // circo / anfiteatro: suelo, pared en curva hasta el borde y una salida
    vec2 center;
    float radius, falloff;
    float floor, rim;
    vec2 openDir{0.0f, 1.0f};    // hacia donde se abre (normalizado)
    float openHalfAngle = 0.6f;  // radianes
    float wallExp = 3.0f;        // >1: suelo ancho y pared que se empina al final
    float jag = 0.12f;           // aristas y canchales en la pared (fraccion del desnivel)
    float outletSlope = 0.12f; float rimVar = 0.0f;  // rimVar: picos y collados a lo largo del borde (fraccion del desnivel)   // pendiente de la salida (m por m)
};
struct LmChannel {   // garganta: canal de paredes casi verticales siguiendo una polilinea
    std::vector<vec2> points;
    float halfTop = 10.0f;       // semiancho arriba
    float halfFloor = 7.0f;      // semiancho del lecho
    float floor = 0.0f;          // cota del lecho (absoluta)
    float wallNoise = 2.5f;      // irregularidad de las paredes (m)
    float taper = 40.0f;         // los extremos se cierran en esta longitud
};
struct LmBasin {     // estanque / poza: cubeta elipitica bajo 'level' con orilla
    vec2 center, radii;
    float rotation = 0.0f;
    float level, depth = 2.0f;
    float bankSlope = 0.2f;      // subida de la orilla (m por m)
};
struct LmDunes {     // campo de dunas costero (gran cordon + dunas transversales)
    vec2 center;
    vec2 axis{1.0f, 0.0f};       // a lo largo de la costa (normalizado); +perp = tierra adentro
    float halfLength = 600.0f, inland = 220.0f;
    float ridgeOffset = 120.0f, ridgeHeight = 22.0f;  // cordon principal (lomo de caballo)
    float base = 2.5f;
};
struct LmSnowStreaks {  // lenguas de nieve radiales en un cono volcanico (Fuji)
    vec2 center;
    float radius;
    float amount = 110.0f;       // cuanto baja/sube la cota de nieve en barrancos/crestas
    float lower = 0.0f;          // baja ademas la cota de nieve en todo el circulo (cumbres alpinas)
};

struct LmCustom {    // relieve definido por el juego (ciudades disenadas a mano): funcion pura y sin estado
    vec2 min, max;               // caja de influencia (mundo)
    // (punto del mundo, altura natural sin parajes, altura actual) -> nueva altura. Se llama desde
    // varios hilos a la vez: no debe modificar nada.
    std::function<float(vec2 p, float natural, float h)> fn;
};

struct LmZone {      // zona etiquetada (la usa el juego para su vegetacion y props propios)
    vec2 center;
    float radius;
    int tag;
};

class LandmarkSet {
public:
    LandmarkSet();
    void add(const LmFlatten& f);
    void add(const LmRect& r);
    void add(const LmBowl& b);
    void add(const LmChannel& c);
    void add(const LmBasin& b);
    void add(const LmDunes& d);
    void add(LmCustom c);
    void add(const LmSnowStreaks& s) { m_snow.push_back(s); }
    void addWater(const WaterBody& w) { m_waters.push_back(w); }
    void addZone(const LmZone& z) { m_zones.push_back(z); }

    // Aplica los parajes a la altura natural (base macro + detail del ruido). false = no afecta.
    bool apply(double x, double z, float base, float detail, float& h) const;
    // Desplazamiento de la cota de nieve (m, negativo = mas nieve)
    float snowShift(double x, double z) const;
    // Nivel de agua de los parajes en (x, z), o -1000 si no hay
    float waterLevel(double x, double z) const;
    const std::vector<WaterBody>& waters() const { return m_waters; }
    // Etiqueta de la zona mas interior que contiene (x, z), o 0
    int zone(double x, double z) const;
    // Arena de las dunas [0,1] (material del terreno)
    float sand(double x, double z) const;
    bool empty() const { return m_boxes.empty(); }

private:
    struct Box {
        vec2 min, max;
        int kind, index;
    };
    void addBox(vec2 mn, vec2 mx, int kind, int index);
    float applyFlatten(const LmFlatten& f, vec2 p, float detail, float h) const;
    float applyRect(const LmRect& r, vec2 p, float base, float detail, float h) const;
    float applyBowl(const LmBowl& b, vec2 p, float natural, float detail) const;
    float applyChannel(const LmChannel& c, vec2 p, float h) const;
    float applyBasin(const LmBasin& b, vec2 p, float h) const;
    float applyDunes(const LmDunes& d, vec2 p, float natural, float detail) const;

    Noise m_noise;
    std::vector<Box> m_boxes;  // en orden de aplicacion
    std::vector<LmFlatten> m_flat;
    std::vector<LmRect> m_rects;
    std::vector<LmBowl> m_bowls;
    std::vector<LmChannel> m_channels;
    std::vector<LmBasin> m_basins;
    std::vector<LmDunes> m_dunes;
    std::vector<LmCustom> m_custom;
    std::vector<LmSnowStreaks> m_snow;
    std::vector<WaterBody> m_waters;
    std::vector<LmZone> m_zones;
    vec2 m_min{1e30f}, m_max{-1e30f};
};
} // namespace hz
