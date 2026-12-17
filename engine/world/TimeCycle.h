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

// Color del agua (pantalla, sRGB). Los valores de fabrica son los del estanque del molino de ICO
struct WaterColors {
    vec3 deep{0.115f, 0.122f, 0.105f};  // color del agua honda (x la luz de la hora)
    vec3 tint{0.75f, 0.8125f, 0.9375f}; // multiplica lo que se ve a traves: el fondo, un cuerpo sumergido
    vec3 reflection{0.5f};              // multiplica el reflejo
};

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
    WaterColors water;
    float sunSize = 1.0f;  // tamano del disco del sol (x el de fabrica); tambien el de su reflejo en el agua
    vec3 volCloudLit{1.0f};    // nubes volumetricas: multiplica la luz del sol que reciben (su cara al sol)
    vec3 volCloudShade{1.0f};  // y la del cielo que rellena su sombra (su panza)
};

// Ciclo de tiempo editable: N franjas horarias con todos los colores de la escena; entre franjas
// se interpola linealmente (con vuelta de 24 h). Se guarda en JSON (glaze, campos con nombre:
// {"enabled": true, "keys": [{"hour": 6, "sun": [r, g, b], ...}]}). Si no existe se genera
// muestreando el cielo fisico (DayNightCycle).
class TimeCycle {
public:
    static constexpr int kFloatsPerKey = 47;
    static constexpr int kFloatsWithoutWater = 38;  // archivos de antes del color del agua: toman el de fabrica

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
