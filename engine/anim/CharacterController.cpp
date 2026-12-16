#include "CharacterController.h"
#include "world/TerrainGenerator.h"

namespace hz {

namespace {
constexpr u64 kWorldMask = ~u64(0x2);  // todo menos ragdolls
constexpr float kWallHeights[2] = {0.5f, 1.25f};
} // namespace

void CharacterController::move(PhysicsWorld& physics, const TerrainGenerator& terrain, const vec2& desired, float dt) {
    if (dt <= 0.0f) return;
    const dvec3 start = position;
    vec2 disp = desired * dt;

    // --- Paredes: hasta dos iteraciones de "avanzar y deslizar"
    for (int iter = 0; iter < 2 && glm::length(disp) > 1e-5f; ++iter) {
        const float len = glm::length(disp);
        const vec3 dir(disp.x / len, 0.0f, disp.y / len);
        float allowed = len;
        vec3 wallN(0.0f);
        bool blocked = false;
        for (float h : kWallHeights) {
            RayHit hit;
            if (!physics.raycast(position + dvec3(0.0, h, 0.0), dir, len + radius, hit, kWorldMask)) continue;
            if (hit.normal.y > 0.7f) continue;  // rampa/suelo: lo resuelve el suelo
            float a = std::max(0.0f, hit.distance - radius);
            if (a < allowed) {
                allowed = a;
                wallN = glm::normalize(vec3(hit.normal.x, 0.0f, hit.normal.z) + vec3(1e-6f));
                blocked = true;
            }
            // empujar cajas y otros cuerpos dinamicos
            if (B3_IS_NON_NULL(hit.body) && b3Body_GetType(hit.body) == b3_dynamicBody)
                physics.applyImpulse(hit.body, dir * (pushStrength * dt * std::min(1.0f, glm::length(desired) / 3.0f)), hit.point);
        }
        position += dvec3(dir * allowed);
        if (!blocked) break;
        vec2 rest = disp * (1.0f - allowed / len);
        vec2 n(wallN.x, wallN.z);
        rest -= n * glm::dot(rest, n);  // deslizamiento a lo largo de la pared
        disp = rest;
    }

    // --- Cortados del terreno: no se sube por pendientes de mas de ~55 grados (paredes de roca).
    // Se desliza a lo largo del cortado quitando la parte del paso que va cuesta arriba.
    {
        auto tooSteep = [&](const dvec3& p) {
            const double hd = std::hypot(p.x - start.x, p.z - start.z);
            return hd > 1e-5 && double(terrain.height(p.x, p.z)) > start.y + double(stepHeight) + hd * 1.4;
        };
        if (tooSteep(position)) {
            const vec3 n = terrain.normal(position.x, position.z, 1.0f);
            const vec2 up = -glm::normalize(vec2(n.x, n.z) + vec2(1e-6f));
            vec2 mv(float(position.x - start.x), float(position.z - start.z));
            mv -= up * std::max(0.0f, glm::dot(mv, up));
            position.x = start.x + mv.x;
            position.z = start.z + mv.y;
            if (tooSteep(position)) position.x = start.x, position.z = start.z;
        }
    }

    // --- Separacion: si algo se ha quedado dentro del radio, sacar al personaje
    for (int k = 0; k < 6; ++k) {
        float a = float(k) * (kPi / 3.0f);
        vec3 dir(std::cos(a), 0.0f, std::sin(a));
        RayHit hit;
        if (physics.raycast(position + dvec3(0.0, 0.8, 0.0), dir, radius, hit, kWorldMask) && hit.normal.y < 0.7f)
            position -= dvec3(dir * (radius - hit.distance));
    }

    // --- Suelo: terreno procedural + rayo (props, plataformas, colision de terreno cercana)
    float ground = terrain.height(position.x, position.z);
    {
        RayHit hit;
        const float up = stepHeight + 0.4f;
        const float reach = up + (grounded ? 0.45f : 0.05f) + std::max(0.0f, -m_vy * dt);
        if (physics.raycast(position + dvec3(0.0, up, 0.0), vec3(0, -1, 0), reach, hit, kWorldMask) && hit.normal.y > 0.45f)
            ground = std::max(ground, float(hit.point.y));
    }
    // agua honda: el fondo queda por debajo de donde flotan los pies (con histeresis para salir)
    const bool swimZone = floatLevel > float(ground) + (floating ? -floatExit : 0.0f);
    m_vy -= gravity * dt;
    if (swimZone && position.y < double(floatLevel) + 0.05) {
        // empuje: anula la gravedad a la altura de flotacion y crece al hundirse (una zambullida baja y vuelve);
        // el agua frena el movimiento vertical
        const float sub = float(double(floatLevel) - position.y);
        m_vy += gravity * glm::clamp(1.0f + sub * 1.8f, 0.0f, 4.0f) * dt;
        m_vy *= std::exp(-dt * 4.5f);
    }
    double y = position.y + double(m_vy * dt);
    const bool canSnap = !swimZone && grounded && m_vy <= 0.0f && double(ground) > position.y - 0.45;
    if (y <= double(ground) || canSnap) {
        position.y = ground;
        m_vy = 0.0f;
        grounded = true;
        floating = false;
    } else {
        position.y = y;
        grounded = false;
        floating = swimZone && y < double(floatLevel) + 0.25;
    }
    velocity = vec3(position - start) / dt;
}
} // namespace hz
