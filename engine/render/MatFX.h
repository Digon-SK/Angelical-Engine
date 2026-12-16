#pragma once
#include "core/MathUtil.h"
#include "rhi/Resources.h"
#include <vector>

namespace hz {
class Device;

// Efectos de material al estilo de los motores de PS2 (la idea del "MatFX" de la epoca:
// pasadas extra por material), reescritos para este motor y evaluados en un solo fragment shader:
//  - Reflejo (env map): un mapa esferico de 64 px se busca con la normal en espacio de camara (el
//    brillo resbala por la pieza al girar la camara, como en los coches de 2002) o con el vector
//    reflejado. Se suma encima de la luz.
//  - Relieve (bump "emboss"): la luminancia de la textura se compara con ella misma desplazada
//    hacia el sol; la diferencia aclara las caras que miran a la luz y oscurece las otras.
//  - Doble pasada (dual): una segunda textura encima de la primera, con su propia baldosa y modo
//    de mezcla (modular x2, mezclar, parches por ruido del mundo o sumar).
//  - Animacion de UV: desplazamiento continuo y vaiven (agua que corre, telas, humo).
// Cada malla elige su efecto con MeshBuilder::matFX(id); el id viaja en el vertice.
enum class DualBlend : i32 { Modulate2x = 0, Blend = 1, Patches = 2, Add = 3 };
enum class EnvMap : i32 { Sheen = 0, Chrome = 1, Gloss = 2, Count };

struct MatFX {
    // reflejo
    float envCoeff = 0.0f;          // 0 = sin reflejo
    EnvMap envMap = EnvMap::Sheen;  // capa del mapa de entorno
    float envFresnel = 0.0f;        // 0 = igual en toda la pieza, 1 = solo en los bordes rasantes
    bool envReflect = false;        // false = normal en espacio de camara (como la epoca), true = vector reflejado
    // relieve
    float bumpCoeff = 0.0f;         // 0 = sin relieve
    int bumpLayer = -1;             // capa de textura del relieve (-1 = la de la superficie)
    float bumpTile = 0.0f;          // baldosa en metros (0 = la de la superficie)
    // doble pasada
    int dualLayer = -1;             // -1 = sin segunda textura
    DualBlend dualBlend = DualBlend::Modulate2x;
    float dualTile = 1.0f;
    float dualStrength = 1.0f;
    // animacion de UV (m/s en el espacio de la malla) y vaiven (amplitud en m, frecuencia en rad/s)
    vec2 uvScroll{0.0f};
    float uvWobble = 0.0f;
    float uvWobbleFreq = 0.0f;
};

class MatFXLibrary : NonCopyable {
public:
    static constexpr u32 kMaxEffects = 64;  // el id 0 es "sin efecto"
    static constexpr u32 kEnvSize = 64;

    void init(Device& device);
    void shutdown();
    u32 add(const MatFX& fx);  // devuelve el id (1..kMaxEffects-1); 0 si la tabla esta llena
    // Escalas globales (menu de depuracion / engine.ini): multiplican el reflejo, el relieve y la
    // fuerza de la doble pasada de todos los efectos
    void setScale(float env, float bump, float dual);
    vec3 scale() const { return m_scale; }

    VkBuffer table() const { return m_table.buffer; }
    const Image& envTexture() const { return m_env; }
    VkSampler envSampler() const { return m_sampler; }

private:
    void createEnvMaps();
    void write(u32 id);
    Device* m_device = nullptr;
    std::vector<MatFX> m_src{1};  // definiciones sin escalar (id 0 = sin efecto)
    vec3 m_scale{1.0f};
    Buffer m_table;  // kMaxEffects x 4 vec4
    Image m_env;
    VkSampler m_sampler = VK_NULL_HANDLE;
    u32 m_count = 1;
};
} // namespace hz
