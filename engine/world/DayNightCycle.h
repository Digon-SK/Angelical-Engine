#pragma once
#include "core/MathUtil.h"
#include "TimeCycle.h"

namespace hz {

struct SkyState {
    vec3 sunDir{0, 1, 0};
    vec3 moonDir{0, -1, 0};
    vec3 sunRadiance{1};      // color/intensidad del sol que llega al suelo
    vec3 moonRadiance{0};
    vec3 lightDir{0, 1, 0};   // luz principal (sol o luna) que proyecta sombras
    vec3 lightColor{1};
    vec3 ambientSky{0.3f};
    vec3 ambientGround{0.1f};
    vec3 fogColor{0.6f, 0.7f, 0.8f};
    float sunElevation = 0.0f;   // seno de la elevacion
    float starVisibility = 0.0f;
    float moonPhase = 0.5f;      // 0 nueva, 0.5 llena
    float exposure = 1.0f;
    float sunIntensity = 20.0f;
    // del ciclo de tiempo (timecyc) o, sin el, del cielo fisico
    PaintedSky painted;                 // cielo pintado (sRGB)
    vec3 filterTint{1.0f};              // multiplica post.vc_tint
    float filterAmount = 1.0f;          // multiplica post.vc_glow
    float trailsAmount = 1.0f;          // multiplica post.trail_persistence
    float fogDensity = 1.0f;            // multiplica render.fog_density
    WaterColors water;                  // color del agua
    float sunSize = 1.0f;               // tamano del disco del sol (x el de fabrica)
    vec3 volCloudLit{1.0f};             // nubes volumetricas: x luz del sol / x relleno del cielo
    vec3 volCloudShade{1.0f};
};

// Ciclo dia/noche con posicion solar astronomica (latitud + dia del ano), luna con fases
// y colores derivados de una aproximacion fisica de la atmosfera (Rayleigh + Mie).
class DayNightCycle {
public:
    void update(float dt);

    float timeOfDay = 9.0f;        // horas [0, 24)
    float timeScale = 60.0f;       // segundos de juego por segundo real (60 = 1 dia en 24 min)
    bool paused = false;
    float latitudeDeg = 35.0f;
    int dayOfYear = 172;           // solsticio de verano
    int dayCount = 0;

    // Si hay timecyc activo, sus franjas sustituyen los colores fisicos (la posicion del sol y la
    // luna sigue siendo astronomica)
    const TimeCycle* timeCycle = nullptr;

    const SkyState& state() const { return m_state; }
    void recompute();
    // Franja del timecyc con los valores del cielo fisico a esa hora (para generar la tabla)
    TimeCycleKey physicalKey(float hour) const;

private:
    SkyState m_state;
};
} // namespace hz
