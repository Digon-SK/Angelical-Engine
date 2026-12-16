#pragma once
#include "Types.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace hz {
using glm::dvec2;
using glm::dvec3;
using glm::ivec2;
using glm::ivec3;
using glm::mat3;
using glm::mat4;
using glm::quat;
using glm::uvec2;
using glm::vec2;
using glm::vec3;
using glm::vec4;

constexpr float kPi = 3.14159265358979323846f;

// Proyeccion perspectiva con Z invertida y plano lejano infinito (precision maxima para
// mundos abiertos con depth float32). Mapea near -> 1, infinito -> 0.
inline mat4 perspectiveReversedInfinite(float fovY, float aspect, float zNear) {
    float f = 1.0f / std::tan(fovY * 0.5f);
    mat4 m(0.0f);
    m[0][0] = f / aspect;
    m[1][1] = f;
    m[2][3] = -1.0f;
    m[3][2] = zNear;
    return m;
}

struct Plane {
    vec3 n;
    float d;
    float distance(const vec3& p) const { return glm::dot(n, p) + d; }
};

struct Frustum {
    Plane planes[6];
    // Extrae planos de una matriz viewProj (convencion Vulkan, z en [0,1]).
    // Con Z invertida/infinita el plano lejano es degenerado: se ignora (d=+inf).
    static Frustum fromMatrix(const mat4& m, bool infiniteFar) {
        Frustum f;
        auto row = [&](int r) { return vec4(m[0][r], m[1][r], m[2][r], m[3][r]); };
        vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
        vec4 p[6] = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2};
        for (int i = 0; i < 6; ++i) {
            float len = glm::length(vec3(p[i]));
            if (len < 1e-8f) {
                f.planes[i] = {vec3(0), 1e30f};
                continue;
            }
            f.planes[i] = {vec3(p[i]) / len, p[i].w / len};
        }
        if (infiniteFar) {
            // En reversed-Z, "r2" es el plano lejano (z>=0) y "r3-r2" el cercano. El lejano
            // con far infinito es inestable, asi que lo desactivamos.
            f.planes[4] = {vec3(0), 1e30f};
        }
        return f;
    }
    bool testAABB(const vec3& mn, const vec3& mx) const {
        for (const Plane& p : planes) {
            vec3 v(p.n.x >= 0 ? mx.x : mn.x, p.n.y >= 0 ? mx.y : mn.y, p.n.z >= 0 ? mx.z : mn.z);
            if (p.distance(v) < 0.0f) return false;
        }
        return true;
    }
    bool testSphere(const vec3& c, float r) const {
        for (const Plane& p : planes)
            if (p.distance(c) < -r) return false;
        return true;
    }
};

// Codificacion octaedrica de normales en 2x16 bits (snorm)
inline u32 packNormalOct16(vec3 n) {
    n /= (std::abs(n.x) + std::abs(n.y) + std::abs(n.z));
    vec2 o = n.y >= 0.0f ? vec2(n.x, n.z)
                         : (vec2(1.0f) - glm::abs(vec2(n.z, n.x))) *
                               vec2(n.x >= 0.0f ? 1.0f : -1.0f, n.z >= 0.0f ? 1.0f : -1.0f);
    auto q = [](float v) { return u32(i32(std::round(std::clamp(v, -1.0f, 1.0f) * 32767.0f)) & 0xFFFF); };
    return q(o.x) | (q(o.y) << 16);
}

inline u32 packUnorm4x8(vec4 v) {
    auto q = [](float x) { return u32(std::round(std::clamp(x, 0.0f, 1.0f) * 255.0f)); };
    return q(v.x) | (q(v.y) << 8) | (q(v.z) << 16) | (q(v.w) << 24);
}

inline float saturate(float x) { return std::clamp(x, 0.0f, 1.0f); }
inline float smoothstep(float a, float b, float x) {
    float t = saturate((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
} // namespace hz
