#pragma once
#include "physics/PhysicsWorld.h"

namespace hz {
class TerrainGenerator;

// ---------------------------------------------------------------------------
// Controlador cinematico de personaje (como los peatones de GTA SA): no es un cuerpo
// dinamico. La animacion decide la velocidad; el controlador la aplica con:
//   - gravedad y salto, pegado al suelo en bajadas, escalones de hasta stepHeight
//   - deslizamiento contra paredes, troncos, rocas y edificios (rayos contra el mundo)
//   - empuje de objetos dinamicos (cajas) al caminar contra ellos
// Los rayos ignoran la categoria 0x2 (ragdolls).
// ---------------------------------------------------------------------------
class CharacterController {
public:
    dvec3 position{0.0};     // pies
    float heading = 0.0f;    // 0 = mirando a -Z
    vec3 velocity{0.0f};     // velocidad real del ultimo paso (m/s)
    bool grounded = true;
    float radius = 0.32f;
    float stepHeight = 0.38f;
    float gravity = 16.0f;   // algo mas que 9.8: saltos cortos y secos, como en los juegos de la epoca
    float pushStrength = 900.0f;
    // Agua honda: nivel al que quedan los pies al flotar (nivel del agua - profundidad de nado). Donde el fondo
    // queda por debajo no se hace pie: el personaje flota (empuje + frenado del agua) en vez de caer.
    // -1e30 = sin agua. 'floating' = nadando; para salir, el fondo tiene que subir 'floatExit' por encima.
    float floatLevel = -1e30f;
    float floatExit = 0.06f;
    bool floating = false;

    void teleport(const dvec3& p) { position = p; m_vy = 0.0f; velocity = vec3(0.0f); }
    void jump(float speed) { if (grounded) { m_vy = speed; grounded = false; } }
    void setVerticalSpeed(float v) { m_vy = v; }
    float verticalSpeed() const { return m_vy; }

    // desiredXZ: velocidad horizontal deseada en m/s (mundo)
    void move(PhysicsWorld& physics, const TerrainGenerator& terrain, const vec2& desiredXZ, float dt);

private:
    float m_vy = 0.0f;
};
} // namespace hz
