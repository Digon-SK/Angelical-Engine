#pragma once
#include "core/MathUtil.h"
#include <string>
#include <vector>

namespace hz {

// Cielo pintado (colores de pantalla sRGB 0..1): degradado de 4 tramos y luz/sombra de las nubes
struct PaintedSky {
    vec3 top{0.0f}, mid{0.0f}, horizon{0.0f}, band{0.0f}, cloudLit{0.0f}, cloudShade{0.0f};
};
// Paleta del cielo pintado segun la elevacion del sol (seno): la que usa el ciclo fisico
PaintedSky paintedSkyForElevation(float sunElevation);

// Una franja horaria del ciclo de tiempo (como una fila del timecyc de los sandbox de la epoca)
struct TimeCycleKey {
    float hour = 12.0f;
    vec3 sun{1.0f};          // luz directa (sol o luna), lineal HDR
    vec3 ambientSky{0.3f};   // ambiente desde arriba, lineal HDR
    vec3 ambientGround{0.1f};
    vec3 fog{0.6f};          // color de la niebla, lineal
    float exposure = 1.0f;
    float fogDensity = 1.0f; // multiplicador de render.fog_density
    PaintedSky sky;
    vec3 filterTint{1.0f};                 // filtro de color PS2 (bloom VC): multiplica post.vc_tint
    float filterAmount = 1.0f;             // multiplicador de post.vc_glow
    float trails = 1.0f;                   // multiplicador de post.trail_persistence
};

// Ciclo de tiempo editable: N franjas horarias con todos los colores de la escena; entre franjas
// se interpola linealmente (con vuelta de 24 h). Se guarda en JSON (glaze, campos con nombre:
// {"enabled": true, "keys": [{"hour": 6, "sun": [r, g, b], ...}]}). Si no existe se genera
// muestreando el cielo fisico (DayNightCycle).
class TimeCycle {
public:
    static constexpr int kFloatsPerKey = 38;

    bool enabled = true;
    std::vector<TimeCycleKey> keys;  // ordenadas por hora

    // .json con glaze; cualquier otra extension se lee con el formato anterior (timecyc.dat, una
    // linea de kFloatsPerKey numeros por franja) para poder migrarlo
    bool load(const std::string& path);
    bool save(const std::string& path) const;  // siempre JSON
    TimeCycleKey sample(float hour) const;
    void sort();

private:
    bool loadLegacyDat(const std::string& path);
};
} // namespace hz
