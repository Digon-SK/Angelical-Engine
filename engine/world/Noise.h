#pragma once
#include "core/Types.h"
#include <glm/vec3.hpp>

namespace hz {
// Ruido procedural determinista con semilla. Las coordenadas son double para que el
// mundo pueda ser enorme sin perder precision en la red de ruido.
class Noise {
public:
    explicit Noise(u32 seed = 1337);
    void setSeed(u32 seed);

    // Simplex 2D en [-1, 1]
    float simplex(double x, double y) const;
    // Ruido de gradiente con derivadas analiticas: (valor, d/dx, d/dy), valor en [-1,1]
    glm::vec3 gradientD(double x, double y) const;

    // Fractal browniano clasico
    float fbm(double x, double y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const;
    // Multifractal "ridged" (crestas de montana) en [0, 1]
    float ridged(double x, double y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const;
    // fbm con amortiguacion por derivadas: imita erosion (valles suaves, crestas marcadas)
    float erosionFbm(double x, double y, int octaves) const;

private:
    u8 m_perm[512];
    u32 m_seed;
};
} // namespace hz
