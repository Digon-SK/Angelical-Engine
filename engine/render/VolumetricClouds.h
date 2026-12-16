#pragma once
#include "core/MathUtil.h"

#include <functional>
#include <random>
#include <vector>

namespace hz {

// Nubes "volumetricas" de los sandbox de PS2 (2004): no hay volumen de verdad. Cada nube es un
// asterisco de tres planos perpendiculares con la textura de las nubes del cielo; cada plano se
// vuelve transparente cuando se mira de canto, asi que desde cualquier angulo se ve una bola de
// algodon y nunca una lamina. Solo aparecen cuando la camara sube por encima de una altura: al
// volar (camara libre) o en las cumbres se atraviesan bancos de bruma.
// Tecnica estudiada en gta-reversed (CClouds::VolumetricClouds*) como referencia; el codigo y la
// textura son propios (la textura es el atlas de nubes del cielo, tools/bake_sky.py).
struct VolumetricCloudSettings {
    bool enabled = true;
    float density = 1.0f;         // x 180 huecos de nube (cada racimo ocupa 5)
    float maxDistance = 600.0f;   // m: mas lejos se borran; los ultimos 100 m se funden
    float minAltitude = 300.0f;   // m sobre el mar: por debajo se desvanecen
    float wind = 3.0f;            // m/s de deriva con el viento
};

class VolumetricClouds {
public:
    struct Puff {
        vec3 rel;      // centro relativo a la camara
        vec3 size;     // ancho x, alto y, fondo z (m)
        float alpha;   // opacidad final (con fundidos)
        float seed;    // eleccion de nube del atlas y giro
    };
    using GroundFn = std::function<float(double x, double z)>;

    // Avanza la simulacion: deriva, borra las lejanas y siembra racimos delante de la camara.
    void update(const dvec3& cam, const vec3& forward, float dt, const VolumetricCloudSettings& s, const GroundFn& ground);
    // Nubes visibles, de lejos a cerca (mezcla alfa sin escribir profundidad).
    const std::vector<Puff>& visible() const { return m_visible; }

private:
    struct Slot {
        bool used = false;
        bool justCreated = false;  // nace fuera del radio: no se borra hasta que entra o se aleja mas
        dvec3 pos{0.0};
        vec3 size{0.0f};
        float alpha = 0.0f;
        float seed = 0.0f;
    };
    void spawnCluster(dvec3 at, const VolumetricCloudSettings& s, const GroundFn& ground);
    void spawnPuff(Slot& slot, const dvec3& at, float scale, const GroundFn& ground);
    void fillAround(const dvec3& cam, const VolumetricCloudSettings& s, const GroundFn& ground);
    float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(m_rng); }

    std::vector<Slot> m_slots;
    std::vector<Puff> m_visible;
    std::mt19937 m_rng{0x51A0u};
    dvec3 m_lastCam{0.0};
    bool m_hasLast = false;
    float m_fader = 1.0f;       // 0 = visibles, 1 = ocultas (camara baja)
    float m_spawnAcc = 0.0f;    // racimos pendientes (30 por segundo mientras la camara se mueve)
};

}  // namespace hz
