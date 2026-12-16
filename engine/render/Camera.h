#pragma once
#include "core/MathUtil.h"

namespace hz {
// Camara con posicion en double (mundos enormes). El render usa coordenadas relativas a la
// camara, asi la precision float se mantiene cerca del jugador a cualquier distancia del origen.
struct Camera {
    dvec3 position{0.0, 200.0, 0.0};
    float yaw = 0.0f;    // radianes, 0 = mirando a -Z
    float pitch = -0.1f;
    float fovY = glm::radians(70.0f);
    float nearPlane = 0.1f;
    float aspect = 16.0f / 9.0f;

    vec3 forward() const {
        return vec3(-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
    }
    vec3 right() const { return glm::normalize(glm::cross(forward(), vec3(0, 1, 0))); }
    vec3 up() const { return glm::cross(right(), forward()); }

    // Vista sin traslacion (relativa a la camara)
    mat4 viewRotation() const { return glm::lookAt(vec3(0.0f), forward(), vec3(0, 1, 0)); }
    mat4 projection() const { return perspectiveReversedInfinite(fovY, aspect, nearPlane); }
};
} // namespace hz
