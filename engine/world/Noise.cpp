#include "Noise.h"
#include <cmath>
#include <glm/glm.hpp>
#include <numeric>
#include <random>

namespace hz {

Noise::Noise(u32 seed) { setSeed(seed); }

void Noise::setSeed(u32 seed) {
    m_seed = seed;
    u8 p[256];
    std::iota(p, p + 256, 0);
    std::mt19937 rng(seed);
    for (int i = 255; i > 0; --i) {
        int j = int(rng() % u32(i + 1));
        std::swap(p[i], p[j]);
    }
    for (int i = 0; i < 512; ++i) m_perm[i] = p[i & 255];
}

static inline double fastFloor(double x) { return std::floor(x); }

static const float kGrad2[8][2] = {{1, 1}, {-1, 1}, {1, -1}, {-1, -1}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};

float Noise::simplex(double xin, double yin) const {
    const double F2 = 0.36602540378443864676;  // (sqrt(3)-1)/2
    const double G2 = 0.21132486540518711775;  // (3-sqrt(3))/6
    double s = (xin + yin) * F2;
    double i = fastFloor(xin + s), j = fastFloor(yin + s);
    double t = (i + j) * G2;
    float x0 = float(xin - (i - t)), y0 = float(yin - (j - t));
    int i1 = x0 > y0 ? 1 : 0, j1 = x0 > y0 ? 0 : 1;
    float x1 = x0 - i1 + float(G2), y1 = y0 - j1 + float(G2);
    float x2 = x0 - 1.0f + 2.0f * float(G2), y2 = y0 - 1.0f + 2.0f * float(G2);
    int ii = int(i64(i) & 255), jj = int(i64(j) & 255);
    int g0 = m_perm[ii + m_perm[jj]] & 7;
    int g1 = m_perm[ii + i1 + m_perm[jj + j1]] & 7;
    int g2 = m_perm[ii + 1 + m_perm[jj + 1]] & 7;
    float n = 0.0f;
    float t0 = 0.5f - x0 * x0 - y0 * y0;
    if (t0 > 0) { t0 *= t0; n += t0 * t0 * (kGrad2[g0][0] * x0 + kGrad2[g0][1] * y0); }
    float t1 = 0.5f - x1 * x1 - y1 * y1;
    if (t1 > 0) { t1 *= t1; n += t1 * t1 * (kGrad2[g1][0] * x1 + kGrad2[g1][1] * y1); }
    float t2 = 0.5f - x2 * x2 - y2 * y2;
    if (t2 > 0) { t2 *= t2; n += t2 * t2 * (kGrad2[g2][0] * x2 + kGrad2[g2][1] * y2); }
    return 70.0f * n;
}

glm::vec3 Noise::gradientD(double x, double y) const {
    // Ruido de valor con interpolacion quintica y derivadas analiticas (estilo I. Quilez)
    double fx = fastFloor(x), fy = fastFloor(y);
    float ux = float(x - fx), uy = float(y - fy);
    int ix = int(i64(fx) & 255), iy = int(i64(fy) & 255);
    auto h = [&](int a, int b) { return float(m_perm[m_perm[(ix + a) & 255] + ((iy + b) & 255)]) * (2.0f / 255.0f) - 1.0f; };
    float a = h(0, 0), b = h(1, 0), c = h(0, 1), d = h(1, 1);
    float sx = ux * ux * ux * (ux * (ux * 6.0f - 15.0f) + 10.0f);
    float sy = uy * uy * uy * (uy * (uy * 6.0f - 15.0f) + 10.0f);
    float dsx = 30.0f * ux * ux * (ux * (ux - 2.0f) + 1.0f);
    float dsy = 30.0f * uy * uy * (uy * (uy - 2.0f) + 1.0f);
    float k1 = b - a, k2 = c - a, k4 = a - b - c + d;
    return {a + k1 * sx + k2 * sy + k4 * sx * sy, dsx * (k1 + k4 * sy), dsy * (k2 + k4 * sx)};
}

float Noise::fbm(double x, double y, int octaves, float lacunarity, float gain) const {
    float sum = 0.0f, amp = 1.0f, norm = 0.0f;
    double freq = 1.0;
    for (int i = 0; i < octaves; ++i) {
        // desplazamiento por octava para evitar artefactos en el origen
        sum += amp * simplex(x * freq + i * 17.13, y * freq - i * 31.7);
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return sum / norm;
}

float Noise::ridged(double x, double y, int octaves, float lacunarity, float gain) const {
    float sum = 0.0f, amp = 0.5f, weight = 1.0f, norm = 0.0f;
    double freq = 1.0;
    for (int i = 0; i < octaves; ++i) {
        float n = 1.0f - std::abs(simplex(x * freq + i * 11.1, y * freq + i * 7.7));
        n *= n;
        n *= weight;
        weight = glm::clamp(n * 2.0f, 0.0f, 1.0f);
        sum += n * amp;
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return sum / norm;
}

float Noise::erosionFbm(double x, double y, int octaves) const {
    float sum = 0.0f, amp = 1.0f, norm = 0.0f;
    glm::vec2 d(0.0f);
    double px = x, py = y;
    for (int i = 0; i < octaves; ++i) {
        glm::vec3 n = gradientD(px, py);
        d += glm::vec2(n.y, n.z);
        // las pendientes acumuladas atenuan los detalles: imita erosion
        sum += amp * n.x / (1.0f + glm::dot(d, d));
        norm += amp;
        amp *= 0.5f;
        // rotacion + escala entre octavas
        double nx = 1.6 * px - 1.2 * py, ny = 1.2 * px + 1.6 * py;
        px = nx + 3.1;
        py = ny - 1.7;
    }
    return sum / norm;
}
} // namespace hz
