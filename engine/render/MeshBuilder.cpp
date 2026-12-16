#include "MeshBuilder.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>

namespace hz {

u32 packColorRGBA8(const vec4& c) {
    vec4 v = glm::clamp(c, vec4(0.0f), vec4(1.0f)) * 255.0f + 0.5f;
    return u32(v.r) | (u32(v.g) << 8) | (u32(v.b) << 16) | (u32(v.a) << 24);
}

MeshBuilder& MeshBuilder::color(const vec3& rgb, float w) {
    m_color = rgb;
    m_wind = w;
    return *this;
}

MeshBuilder& MeshBuilder::wind(float w) {
    m_wind = w;
    return *this;
}

MeshBuilder& MeshBuilder::push(const mat4& m) {
    m_stack.push_back(m_stack.back() * m);
    return *this;
}

MeshBuilder& MeshBuilder::pushTRS(const vec3& t, const quat& r, const vec3& s) {
    return push(glm::translate(mat4(1.0f), t) * glm::mat4_cast(r) * glm::scale(mat4(1.0f), s));
}

MeshBuilder& MeshBuilder::pop() {
    if (m_stack.size() > 1) m_stack.pop_back();
    return *this;
}

float MeshBuilder::nextRandom() {
    m_seed = m_seed * 1664525u + 1013904223u;
    return float(m_seed >> 8) / float(1u << 24);
}

u32 MeshBuilder::packedColor(float faceShade) const {
    return packColorRGBA8(vec4(m_color * faceShade, m_wind));
}

void MeshBuilder::emitTri(vec3 a, vec3 b, vec3 c, const vec3& na, const vec3& nb, const vec3& nc, bool smooth, const vec3& outward) {
    const mat4& m = m_stack.back();
    const mat3 nm = glm::transpose(glm::inverse(mat3(m)));
    a = vec3(m * vec4(a, 1.0f));
    b = vec3(m * vec4(b, 1.0f));
    c = vec3(m * vec4(c, 1.0f));
    vec3 out = glm::normalize(nm * outward);
    vec3 fn = glm::cross(b - a, c - a);
    float area = glm::length(fn);
    if (area < 1e-12f) return;
    fn /= area;
    vec3 wa = glm::normalize(nm * na), wb = glm::normalize(nm * nb), wc = glm::normalize(nm * nc);
    if (glm::dot(fn, out) < 0.0f) {  // winding CCW visto desde fuera
        std::swap(b, c);
        std::swap(wb, wc);
        fn = -fn;
    }
    float shade = 1.0f;
    if (m_jitter > 0.0f) shade = 1.0f + (nextRandom() * 2.0f - 1.0f) * m_jitter;
    u32 col = packedColor(shade);
    u32 base = u32(m_data.vertices.size());
    if (smooth && !m_flat) {
        m_data.vertices.push_back({a, wa, col, m_surface, 0u, m_fx});
        m_data.vertices.push_back({b, wb, col, m_surface, 0u, m_fx});
        m_data.vertices.push_back({c, wc, col, m_surface, 0u, m_fx});
    } else {
        m_data.vertices.push_back({a, fn, col, m_surface, 0u, m_fx});
        m_data.vertices.push_back({b, fn, col, m_surface, 0u, m_fx});
        m_data.vertices.push_back({c, fn, col, m_surface, 0u, m_fx});
    }
    m_data.indices.insert(m_data.indices.end(), {base, base + 1, base + 2});
}

MeshBuilder& MeshBuilder::triangle(const vec3& a, const vec3& b, const vec3& c, const vec3& outwardHint) {
    vec3 n = glm::normalize(outwardHint);
    emitTri(a, b, c, n, n, n, false, n);
    return *this;
}

static u32 packUV(const vec2& uv) {
    vec2 v = glm::clamp(uv, vec2(0.0f), vec2(1.0f)) * 65535.0f + 0.5f;
    return u32(v.x) | (u32(v.y) << 16);
}

MeshBuilder& MeshBuilder::triangleEx(const vec3 p[3], const vec3 n[3], const vec4 c[3], bool twoSided, const vec2* uv) {
    const mat4& m = m_stack.back();
    const mat3 nm = glm::transpose(glm::inverse(mat3(m)));
    vec3 wp[3], wn[3];
    u32 wc[3];
    for (int i = 0; i < 3; ++i) {
        wp[i] = vec3(m * vec4(p[i], 1.0f));
        wn[i] = glm::normalize(nm * n[i]);
        wc[i] = packColorRGBA8(glm::clamp(c[i], vec4(0.0f), vec4(1.0f)));
    }
    if (glm::length(glm::cross(wp[1] - wp[0], wp[2] - wp[0])) < 1e-12f) return *this;
    u32 base = u32(m_data.vertices.size());
    for (int i = 0; i < 3; ++i) m_data.vertices.push_back({wp[i], wn[i], wc[i], m_surface, uv ? packUV(uv[i]) : 0u, m_fx});
    m_data.indices.insert(m_data.indices.end(), {base, base + 1, base + 2});
    if (twoSided) m_data.indices.insert(m_data.indices.end(), {base, base + 2, base + 1});
    return *this;
}

MeshBuilder& MeshBuilder::card(const vec3& center, const vec3& halfRight, const vec3& halfUp, const vec3& volumeCenter,
                               float volumeNormal, const vec4& uvRect) {
    const vec3 p[4] = {center - halfRight - halfUp, center + halfRight - halfUp, center + halfRight + halfUp, center - halfRight + halfUp};
    const vec2 uv[4] = {{uvRect.x, uvRect.w}, {uvRect.z, uvRect.w}, {uvRect.z, uvRect.y}, {uvRect.x, uvRect.y}};
    vec3 fn = glm::cross(halfRight, halfUp);
    if (glm::length(fn) < 1e-12f) return *this;
    fn = glm::normalize(fn);
    vec3 out = center - volumeCenter;
    if (glm::dot(fn, out) < 0.0f) fn = -fn;
    vec3 n[4];
    for (int i = 0; i < 4; ++i) {
        vec3 d = p[i] - volumeCenter;
        vec3 v = glm::length(d) > 1e-5f ? glm::normalize(d) : fn;
        n[i] = glm::normalize(glm::mix(fn, v, volumeNormal) + vec3(0.0f, 1e-4f, 0.0f));
    }
    const vec4 c(m_color, m_wind);
    const vec4 cc[3] = {c, c, c};
    const vec3 pa[3] = {p[0], p[1], p[2]}, na[3] = {n[0], n[1], n[2]};
    const vec2 ua[3] = {uv[0], uv[1], uv[2]};
    triangleEx(pa, na, cc, true, ua);
    const vec3 pb[3] = {p[0], p[2], p[3]}, nb[3] = {n[0], n[2], n[3]};
    const vec2 ub[3] = {uv[0], uv[2], uv[3]};
    triangleEx(pb, nb, cc, true, ub);
    return *this;
}

MeshBuilder& MeshBuilder::quad(const vec3& a, const vec3& b, const vec3& c, const vec3& d, bool twoSided) {
    vec3 n = glm::cross(b - a, c - a);
    if (glm::length(n) < 1e-12f) return *this;
    n = glm::normalize(n);
    emitTri(a, b, c, n, n, n, false, n);
    emitTri(a, c, d, n, n, n, false, n);
    if (twoSided) {
        emitTri(a, c, b, -n, -n, -n, false, -n);
        emitTri(a, d, c, -n, -n, -n, false, -n);
    }
    return *this;
}

void MeshBuilder::addSolid(const vec3* pts, int n, const int (*faces)[3], int nFaces) {
    if (!m_recordSolids || isCardSurface() || n < 4) return;
    const mat4& m = m_stack.back();
    std::vector<vec3> w(static_cast<size_t>(n));
    vec3 cen(0.0f);
    Solid s{{}, vec3(1e30f), vec3(-1e30f)};
    for (int i = 0; i < n; ++i) {
        w[size_t(i)] = vec3(m * vec4(pts[i], 1.0f));
        cen += w[size_t(i)];
        s.mn = glm::min(s.mn, w[size_t(i)]);
        s.mx = glm::max(s.mx, w[size_t(i)]);
    }
    cen /= float(n);
    for (int f = 0; f < nFaces; ++f) {
        const vec3 a = w[size_t(faces[f][0])], b = w[size_t(faces[f][1])], c = w[size_t(faces[f][2])];
        vec3 nn = glm::cross(b - a, c - a);
        const float l = glm::length(nn);
        if (l < 1e-9f) return;  // cuerpo aplastado: no tapa nada
        nn /= l;
        if (glm::dot(nn, cen - a) > 0.0f) nn = -nn;
        s.planes.push_back(vec4(nn, -glm::dot(nn, a)));
    }
    m_solids.push_back(std::move(s));
}

MeshData MeshBuilder::buildClosed(float groundY, int* culled) const {
    MeshData out;
    out.vertices.reserve(m_data.vertices.size() / 2);
    out.indices.reserve(m_data.indices.size());
    struct Key {
        MeshVertex v;
        bool operator==(const Key& o) const { return std::memcmp(&v, &o.v, sizeof(MeshVertex)) == 0; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            const unsigned char* p = reinterpret_cast<const unsigned char*>(&k.v);
            size_t h = 1469598103934665603ull;
            for (size_t i = 0; i < sizeof(MeshVertex); ++i) h = (h ^ p[i]) * 1099511628211ull;
            return h;
        }
    };
    std::unordered_map<Key, u32, KeyHash> weld;
    using Poly = std::vector<vec3>;
    auto area2 = [](const Poly& p) {
        vec3 s(0.0f);
        for (size_t i = 2; i < p.size(); ++i) s += glm::cross(p[i - 1] - p[0], p[i] - p[0]);
        return glm::length(s);
    };
    // poligono convexo menos cuerpo convexo: trozos de fuera (cada plano corta uno) + resto de dentro
    auto subtract = [&](const Poly& poly, const Solid& s, std::vector<Poly>& outside) {
        Poly rem = poly;
        for (const vec4& pl : s.planes) {
            Poly front, back;
            const size_t n = rem.size();
            for (size_t i = 0; i < n; ++i) {
                const vec3 &p = rem[i], &q = rem[(i + 1) % n];
                const float dp = glm::dot(vec3(pl), p) + pl.w - 1e-3f, dq = glm::dot(vec3(pl), q) + pl.w - 1e-3f;
                (dp > 0.0f ? front : back).push_back(p);
                if ((dp > 0.0f) != (dq > 0.0f)) {
                    const vec3 x = p + (q - p) * (dp / (dp - dq));
                    front.push_back(x);
                    back.push_back(x);
                }
            }
            if (front.size() >= 3 && area2(front) > 1e-6f) outside.push_back(std::move(front));
            rem = std::move(back);
            if (rem.size() < 3 || area2(rem) <= 1e-6f) return false;  // nada dentro del cuerpo
        }
        return true;  // 'rem' queda dentro: se descarta
    };
    auto push = [&](const MeshVertex& v) {
        const auto [it, fresh] = weld.try_emplace(Key{v}, u32(out.vertices.size()));
        if (fresh) out.vertices.push_back(v);
        out.indices.push_back(it->second);
    };
    int gone = 0;
    for (size_t t = 0; t + 2 < m_data.indices.size(); t += 3) {
        const u32 ia = m_data.indices[t], ib = m_data.indices[t + 1], ic = m_data.indices[t + 2];
        const MeshVertex &va = m_data.vertices[ia], &vb = m_data.vertices[ib], &vc = m_data.vertices[ic];
        const vec3 a = va.position, b = vb.position, c = vc.position;
        vec3 n = glm::cross(b - a, c - a);
        const float l = glm::length(n);
        if (l < 1e-12f) { ++gone; continue; }
        n /= l;
        if (n.y < -0.7f && std::max({a.y, b.y, c.y}) <= groundY + 0.02f) { ++gone; continue; }  // apoyado en el suelo
        // Se trabaja con la cara desplazada 2 cm hacia fuera: asi una cara pegada a otro cuerpo (dos
        // cajas cara con cara, un peldano contra el siguiente) cuenta como tapada; una enrasada, no.
        const vec3 off = n * 0.02f;
        std::vector<Poly> polys{Poly{a + off, b + off, c + off}};
        const vec3 lo = glm::min(a, glm::min(b, c)) + off - 1e-3f, hi = glm::max(a, glm::max(b, c)) + off + 1e-3f;
        // solo se recorta (en vez de quitar entera) si los tres vertices comparten atributos y el
        // recorte deja un solo triangulo (nunca suma poligonos) y se lleva al menos un 20 % de la cara
        const bool uniform = va.color == vb.color && va.color == vc.color && va.surface == vb.surface && va.surface == vc.surface &&
                             va.uv == vb.uv && va.uv == vc.uv && va.fx == vb.fx && va.fx == vc.fx;
        const float full = l;
        for (const Solid& s : m_solids) {
            if (polys.empty()) break;
            if (hi.x < s.mn.x || hi.y < s.mn.y || hi.z < s.mn.z || lo.x > s.mx.x || lo.y > s.mx.y || lo.z > s.mx.z) continue;
            std::vector<Poly> next;
            bool cut = false;
            for (const Poly& p : polys) {
                std::vector<Poly> pieces;
                if (subtract(p, s, pieces)) {
                    cut = true;
                    for (Poly& q : pieces) next.push_back(std::move(q));
                } else {
                    next.push_back(p);
                }
            }
            if (!cut) continue;
            size_t tris = 0;
            float kept = 0.0f;
            for (const Poly& p : next) tris += p.size() - 2, kept += area2(p);
            if (next.empty() || (uniform && tris <= 1 && kept <= 0.8f * full)) polys.swap(next);
        }
        if (polys.empty()) { ++gone; continue; }
        if (polys.size() == 1 && polys[0].size() == 3 && polys[0][0] == a + off && polys[0][1] == b + off && polys[0][2] == c + off) {
            push(va), push(vb), push(vc);  // intacto
            continue;
        }
        // recortado: abanicos sobre los trozos (convexos), normales interpoladas en el triangulo original
        auto vertexAt = [&](vec3 p) {
            p -= off;
            const vec3 v0 = b - a, v1 = c - a, v2 = p - a;
            const float d00 = glm::dot(v0, v0), d01 = glm::dot(v0, v1), d11 = glm::dot(v1, v1), d20 = glm::dot(v2, v0), d21 = glm::dot(v2, v1);
            const float den = d00 * d11 - d01 * d01;
            const float w1 = den != 0.0f ? (d11 * d20 - d01 * d21) / den : 0.0f, w2 = den != 0.0f ? (d00 * d21 - d01 * d20) / den : 0.0f;
            MeshVertex v = va;
            v.position = p;
            v.normal = glm::normalize(va.normal * (1.0f - w1 - w2) + vb.normal * w1 + vc.normal * w2);
            return v;
        };
        for (const Poly& p : polys)
            for (size_t i = 2; i < p.size(); ++i) {
                // mismo sentido de giro que el original
                vec3 p0 = p[0], p1 = p[i - 1], p2 = p[i];
                if (glm::dot(glm::cross(p1 - p0, p2 - p0), n) < 0.0f) std::swap(p1, p2);
                push(vertexAt(p0)), push(vertexAt(p1)), push(vertexAt(p2));
            }
    }
    if (culled) *culled = gone;
    return out;
}

MeshBuilder& MeshBuilder::solidBox(const vec3& c, const vec3& h) {
    vec3 p[8];
    for (int i = 0; i < 8; ++i) p[i] = c + h * vec3(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f);
    static const int f[6][3] = {{0, 2, 4}, {1, 3, 5}, {0, 1, 4}, {2, 3, 6}, {0, 1, 2}, {4, 5, 6}};
    const bool card = isCardSurface(), rec = m_recordSolids;
    m_recordSolids = true;
    if (!card) addSolid(p, 8, f, 6);
    m_recordSolids = rec;
    return *this;
}

MeshBuilder& MeshBuilder::box(const vec3& c, const vec3& h) {
    {
        vec3 p[8];
        for (int i = 0; i < 8; ++i) p[i] = c + h * vec3(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f);
        static const int f[6][3] = {{0, 2, 4}, {1, 3, 5}, {0, 1, 4}, {2, 3, 6}, {0, 1, 2}, {4, 5, 6}};
        addSolid(p, 8, f, 6);
    }
    const vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int a = 0; a < 3; ++a) {
        for (float s : {-1.0f, 1.0f}) {
            vec3 n = axes[a] * s;
            vec3 u = axes[(a + 1) % 3], v = axes[(a + 2) % 3];
            vec3 fc = c + n * h[a];
            vec3 du = u * h[(a + 1) % 3], dv = v * h[(a + 2) % 3];
            vec3 p0 = fc - du - dv, p1 = fc + du - dv, p2 = fc + du + dv, p3 = fc - du + dv;
            emitTri(p0, p1, p2, n, n, n, false, n);
            emitTri(p0, p2, p3, n, n, n, false, n);
        }
    }
    return *this;
}

MeshBuilder& MeshBuilder::cylinder(float y0, float y1, float r0, float r1, int segs, bool caps) {
    segs = std::max(segs, 3);
    if (caps && r0 > 1e-5f && segs <= 32) {  // cuerpo macizo: prisma/tronco de piramide de 'segs' lados
        vec3 p[66];
        int f[34][3], nf = 0;
        const bool apex = r1 <= 1e-5f;
        for (int i = 0; i < segs; ++i) {
            const float a = 2.0f * kPi * float(i) / float(segs);
            p[i] = vec3(std::cos(a) * r0, y0, std::sin(a) * r0);
            p[segs + i] = apex ? vec3(0, y1, 0) : vec3(std::cos(a) * r1, y1, std::sin(a) * r1);
        }
        for (int i = 0; i < segs; ++i) {
            const int j = (i + 1) % segs;
            f[nf][0] = i, f[nf][1] = j, f[nf][2] = segs + (apex ? 0 : j), ++nf;
        }
        f[nf][0] = 0, f[nf][1] = 1, f[nf][2] = 2, ++nf;
        if (!apex) f[nf][0] = segs, f[nf][1] = segs + 1, f[nf][2] = segs + 2, ++nf;
        addSolid(p, 2 * segs, f, nf);
    }
    const float slope = (r0 - r1) / std::max(std::abs(y1 - y0), 1e-4f);
    for (int i = 0; i < segs; ++i) {
        float a0 = 2.0f * kPi * float(i) / float(segs), a1 = 2.0f * kPi * float(i + 1) / float(segs);
        vec3 d0(std::cos(a0), 0, std::sin(a0)), d1(std::cos(a1), 0, std::sin(a1));
        vec3 n0 = glm::normalize(d0 + vec3(0, slope, 0)), n1 = glm::normalize(d1 + vec3(0, slope, 0));
        vec3 out = glm::normalize(d0 + d1);
        vec3 b0 = d0 * r0 + vec3(0, y0, 0), b1 = d1 * r0 + vec3(0, y0, 0);
        vec3 t0 = d0 * r1 + vec3(0, y1, 0), t1 = d1 * r1 + vec3(0, y1, 0);
        emitTri(b0, b1, t1, n0, n1, n1, true, out);
        if (r1 > 1e-5f) emitTri(b0, t1, t0, n0, n1, n0, true, out);
        if (caps) {
            vec3 up(0, 1, 0);
            if (r0 > 1e-5f) emitTri(vec3(0, y0, 0), b0, b1, -up, -up, -up, false, -up);
            if (r1 > 1e-5f) emitTri(vec3(0, y1, 0), t0, t1, up, up, up, false, up);
        }
    }
    return *this;
}

MeshBuilder& MeshBuilder::sphere(const vec3& center, const vec3& radii, int subdivisions, float noise) {
    // Icosaedro
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::vector<vec3> v = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                           {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (auto& p : v) p = glm::normalize(p);
    std::vector<glm::uvec3> f = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
                                 {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
                                 {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    for (int s = 0; s < subdivisions; ++s) {
        std::map<std::pair<u32, u32>, u32> mid;
        auto midpoint = [&](u32 a, u32 b) {
            auto key = std::minmax(a, b);
            auto it = mid.find(key);
            if (it != mid.end()) return it->second;
            v.push_back(glm::normalize(v[a] + v[b]));
            u32 id = u32(v.size() - 1);
            mid[key] = id;
            return id;
        };
        std::vector<glm::uvec3> nf;
        for (auto& tri : f) {
            u32 a = midpoint(tri.x, tri.y), b = midpoint(tri.y, tri.z), c = midpoint(tri.z, tri.x);
            nf.push_back({tri.x, a, c});
            nf.push_back({tri.y, b, a});
            nf.push_back({tri.z, c, b});
            nf.push_back({a, b, c});
        }
        f.swap(nf);
    }
    // Deformacion determinista por vertice (rocas, copas de arbol irregulares)
    std::vector<vec3> pos(v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        float d = 1.0f;
        if (noise > 0.0f) {
            vec3 p = v[i] * 3.1f + vec3(float(m_seed % 97));
            float h = std::sin(p.x * 1.7f + p.y * 3.1f) * std::cos(p.z * 2.3f - p.x * 1.3f) + 0.5f * std::sin(p.y * 4.7f + p.z * 3.9f);
            d = 1.0f + noise * h * 0.6f;
        }
        pos[i] = center + v[i] * radii * d;
    }
    for (auto& tri : f) {
        vec3 a = pos[tri.x], b = pos[tri.y], c = pos[tri.z];
        vec3 out = (a + b + c) / 3.0f - center;
        emitTri(a, b, c, v[tri.x], v[tri.y], v[tri.z], true, out);
    }
    return *this;
}

MeshBuilder& MeshBuilder::gable(const vec3& h, float height) {
    // Seccion triangular en el plano YZ, extruida en X
    vec3 l0(-h.x, 0, -h.z), l1(-h.x, 0, h.z), lt(-h.x, height, 0);
    vec3 r0(h.x, 0, -h.z), r1(h.x, 0, h.z), rt(h.x, height, 0);
    {
        const vec3 p[6] = {l0, l1, lt, r0, r1, rt};
        static const int f[5][3] = {{1, 4, 5}, {0, 3, 5}, {0, 1, 2}, {3, 4, 5}, {0, 1, 4}};
        addSolid(p, 6, f, 5);
    }
    vec3 nFront = glm::normalize(vec3(0, h.z, height));    // faldon +Z
    vec3 nBack = glm::normalize(vec3(0, h.z, -height));    // faldon -Z
    emitTri(l1, r1, rt, nFront, nFront, nFront, false, nFront);
    emitTri(l1, rt, lt, nFront, nFront, nFront, false, nFront);
    emitTri(l0, rt, r0, nBack, nBack, nBack, false, nBack);
    emitTri(l0, lt, rt, nBack, nBack, nBack, false, nBack);
    emitTri(l0, l1, lt, vec3(-1, 0, 0), vec3(-1, 0, 0), vec3(-1, 0, 0), false, vec3(-1, 0, 0));
    emitTri(r0, rt, r1, vec3(1, 0, 0), vec3(1, 0, 0), vec3(1, 0, 0), false, vec3(1, 0, 0));
    emitTri(l0, r0, r1, vec3(0, -1, 0), vec3(0, -1, 0), vec3(0, -1, 0), false, vec3(0, -1, 0));
    emitTri(l0, r1, l1, vec3(0, -1, 0), vec3(0, -1, 0), vec3(0, -1, 0), false, vec3(0, -1, 0));
    return *this;
}

// ---------------------------------------------------------------------------------------------
// Prelight de mallas: oclusion ambiental horneada por vertice (como la luz precalculada de los
// juegos de PS2, guardada en el color de vertice). La malla se rasteriza vista desde arriba en una
// rejilla de columnas [minY, maxY] (macizo y follaje por separado) y desde cada vertice se lanzan
// rayos por su hemisferio: aleros, interiores de copa, rincones y la base de muros y troncos (el
// suelo, y = 0) quedan oscuros. El resultado va en los bits 25..31 de MeshVertex::surface.
void bakeVertexOcclusion(MeshData& m) {
    if (m.vertices.empty() || m.indices.size() < 3) return;
    vec3 mn(1e30f), mx(-1e30f);
    for (const MeshVertex& v : m.vertices) {
        mn = glm::min(mn, v.position);
        mx = glm::max(mx, v.position);
    }
    const float ext = std::max(mx.x - mn.x, mx.z - mn.z);
    const float cell = std::max(0.35f, ext / 160.0f);
    const int W = std::max(1, int(std::ceil((mx.x - mn.x) / cell)) + 1), D = std::max(1, int(std::ceil((mx.z - mn.z) / cell)) + 1);
    struct Col { float lo = 1e30f, hi = -1e30f; };
    std::vector<Col> solid(size_t(W) * D), leaf(size_t(W) * D);
    auto cellOf = [&](float x, float z, int& cx, int& cz) {
        cx = int((x - mn.x) / cell);
        cz = int((z - mn.z) / cell);
        return cx >= 0 && cz >= 0 && cx < W && cz < D;
    };
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const MeshVertex& A = m.vertices[m.indices[t]];
        const MeshVertex& Bv = m.vertices[m.indices[t + 1]];
        const MeshVertex& C = m.vertices[m.indices[t + 2]];
        const bool card = (A.surface >> 24) & 1u;
        std::vector<Col>& g = card ? leaf : solid;
        const float e = std::max({glm::length(Bv.position - A.position), glm::length(C.position - A.position),
                                  glm::length(C.position - Bv.position)});
        const int n = std::clamp(int(std::ceil(e / (cell * 0.6f))), 1, 400);
        for (int i = 0; i <= n; ++i)
            for (int j = 0; i + j <= n; ++j) {
                const float u = float(i) / float(n), w = float(j) / float(n);
                const vec3 p = A.position + (Bv.position - A.position) * u + (C.position - A.position) * w;
                int cx, cz;
                if (!cellOf(p.x, p.z, cx, cz)) continue;
                Col& c = g[size_t(cz) * W + cx];
                c.lo = std::min(c.lo, p.y);
                c.hi = std::max(c.hi, p.y);
            }
    }
    // direcciones fijas repartidas por la esfera (espiral de Fibonacci)
    constexpr int kDirs = 24;
    vec3 dirs[kDirs];
    for (int i = 0; i < kDirs; ++i) {
        const float y = 1.0f - (float(i) + 0.5f) * (2.0f / float(kDirs));
        const float r = std::sqrt(std::max(0.0f, 1.0f - y * y)), a = float(i) * 2.39996323f;
        dirs[i] = vec3(std::cos(a) * r, y, std::sin(a) * r);
    }
    const float steps[] = {0.45f, 0.9f, 1.5f, 2.3f, 3.4f, 5.0f, 7.5f, 11.0f};
    const float pad = cell * 0.5f;
    for (MeshVertex& v : m.vertices) {
        const vec3 N = glm::normalize(v.normal);
        const vec3 o = v.position + N * (cell * 0.45f);
        float occ = 0.0f, wsum = 0.0f;
        for (const vec3& d : dirs) {
            const float c = glm::dot(d, N);
            if (c < 0.25f) continue;
            float hit = 0.0f;
            for (float s : steps) {
                const vec3 p = o + d * s;
                if (p.y < mn.y - 0.02f) {  // el suelo (base de la malla): solo cuenta cerca
                    if (s < 1.6f) hit = 1.0f;
                    break;
                }
                int cx, cz;
                if (!cellOf(p.x, p.z, cx, cz)) break;  // fuera de la malla: cielo libre
                const Col& a = solid[size_t(cz) * W + cx];
                if (p.y >= a.lo - pad && p.y <= a.hi + pad) { hit = 1.0f; break; }
                const Col& b = leaf[size_t(cz) * W + cx];
                if (p.y >= b.lo - pad && p.y <= b.hi + pad) hit = std::max(hit, 0.45f);  // follaje: deja pasar algo
            }
            occ += hit * c;
            wsum += c;
        }
        occ = wsum > 0.0f ? occ / wsum : 0.0f;
        occ = std::clamp((occ - 0.08f) / 0.92f, 0.0f, 1.0f);
        v.surface = (v.surface & 0x01FFFFFFu) | (u32(occ * 127.0f + 0.5f) << 25);
    }
}
} // namespace hz
