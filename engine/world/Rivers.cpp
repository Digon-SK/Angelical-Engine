#include "Rivers.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace hz {
namespace {
constexpr u32 kChunk = 24;        // segmentos por trozo (~144 m)
constexpr float kReach = 60.0f;   // alcance del tallado fino mas alla del semiancho
}

RiverNet::RiverNet(const std::vector<RiverInfo>& rivers) {
    vec2 lo(1e30f), hi(-1e30f);
    for (u32 r = 0; r < rivers.size(); ++r) {
        const auto& pts = rivers[r].pts;
        if (pts.size() < 2) continue;
        const u32 base = u32(m_pts.size());
        m_pts.insert(m_pts.end(), pts.begin(), pts.end());
        m_riverOf.insert(m_riverOf.end(), pts.size(), r);
        const u32 segs = u32(pts.size()) - 1;
        for (u32 s = 0; s < segs; s += kChunk) {
            Chunk c;
            c.river = r;
            c.first = base + s;
            c.count = std::min(kChunk, segs - s);
            c.min = vec2(1e30f);
            c.max = vec2(-1e30f);
            float wmax = 0.0f;
            for (u32 k = c.first; k <= c.first + c.count; ++k) {
                c.min = glm::min(c.min, vec2(m_pts[k].x, m_pts[k].y));
                c.max = glm::max(c.max, vec2(m_pts[k].x, m_pts[k].y));
                wmax = std::max(wmax, m_pts[k].w);
            }
            c.min -= vec2(wmax + kReach);
            c.max += vec2(wmax + kReach);
            lo = glm::min(lo, c.min);
            hi = glm::max(hi, c.max);
            m_chunks.push_back(c);
        }
    }
    if (m_chunks.empty()) return;
    m_gridMin = lo;
    m_gw = i32(std::ceil((hi.x - lo.x) / m_cell)) + 1;
    m_gh = i32(std::ceil((hi.y - lo.y) / m_cell)) + 1;
    std::vector<std::vector<u32>> cells(size_t(m_gw) * size_t(m_gh));
    for (u32 i = 0; i < m_chunks.size(); ++i) {
        const Chunk& c = m_chunks[i];
        const i32 x0 = i32((c.min.x - lo.x) / m_cell), x1 = i32((c.max.x - lo.x) / m_cell);
        const i32 z0 = i32((c.min.y - lo.y) / m_cell), z1 = i32((c.max.y - lo.y) / m_cell);
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = x0; x <= x1; ++x) cells[size_t(z) * size_t(m_gw) + size_t(x)].push_back(i);
    }
    m_cellStart.resize(cells.size() + 1);
    for (size_t i = 0; i < cells.size(); ++i) {
        m_cellStart[i] = u32(m_cellItems.size());
        m_cellItems.insert(m_cellItems.end(), cells[i].begin(), cells[i].end());
    }
    m_cellStart.back() = u32(m_cellItems.size());
}

template <class F> void RiverNet::forChunks(vec2 p, F&& f) const {
    if (m_chunks.empty()) return;
    const i32 cx = i32(std::floor((p.x - m_gridMin.x) / m_cell)), cz = i32(std::floor((p.y - m_gridMin.y) / m_cell));
    if (cx < 0 || cz < 0 || cx >= m_gw || cz >= m_gh) return;
    const size_t cell = size_t(cz) * size_t(m_gw) + size_t(cx);
    for (u32 i = m_cellStart[cell]; i < m_cellStart[cell + 1]; ++i) {
        const Chunk& c = m_chunks[m_cellItems[i]];
        if (p.x < c.min.x || p.y < c.min.y || p.x > c.max.x || p.y > c.max.y) continue;
        f(c);
    }
}

float RiverNet::apply(double x, double z, float h) const {
    const vec2 p{float(x), float(z)};
    float carve = std::numeric_limits<float>::max();
    float fill = -std::numeric_limits<float>::max(), fillLevel = 0.0f;
    bool any = false;
    forChunks(p, [&](const Chunk& c) {
        // segmento mas cercano del trozo
        float best = 1e30f, L = 0.0f, w = 0.0f, slope = 0.0f;
        for (u32 k = c.first; k < c.first + c.count; ++k) {
            const vec4 a = m_pts[k], b = m_pts[k + 1];
            const vec2 ab(b.x - a.x, b.y - a.y);
            const float len2 = glm::dot(ab, ab);
            const float t = len2 > 0.0f ? glm::clamp(glm::dot(p - vec2(a.x, a.y), ab) / len2, 0.0f, 1.0f) : 0.0f;
            const float d = glm::length(p - (vec2(a.x, a.y) + ab * t));
            if (d < best) {
                best = d;
                L = glm::mix(a.z, b.z, t);
                w = glm::mix(a.w, b.w, t);
                slope = len2 > 0.0f ? std::abs(a.z - b.z) / std::sqrt(len2) : 0.0f;
            }
        }
        if (best > w + kReach) return;
        any = true;
        const float d = best;
        const float Ls = L > kSeaFilled ? L : 0.0f;
        // en los tramos empinados el agua (texeles bilineales del mapa) puede quedar algo mas alta o
        // baja que el nivel exacto: orillas y lecho con margen
        const float margin = 0.5f + 8.0f * slope;
        const float depth = 1.0f + 0.035f * w + 6.0f * slope;
        float ct;
        if (d < w) {
            const float u = d / w;
            ct = Ls - depth * (1.0f - 0.85f * u * u);
        } else if (d < w + 5.0f) {
            ct = glm::mix(Ls - 0.15f * depth, Ls + margin, (d - w) / 5.0f);
        } else {
            ct = Ls + margin + (d - w - 5.0f) * 0.9f;
        }
        carve = std::min(carve, ct);
        if (d >= w + 4.0f && d < w + 30.0f) {
            const float ft = d < w + 14.0f ? Ls + margin : Ls + margin - (d - w - 14.0f) * 3.0f;
            if (ft > fill) fill = ft, fillLevel = Ls;
        }
    });
    if (!any) return h;
    // rellena la vega hasta la orilla (el cauce horneado del mapa es mas ancho que el fino), pero no
    // levanta el fondo del mar ni de los lagos
    const float reach = fillLevel > 0.0f ? 3.0f : 1.5f;
    if (fill > h && h > fillLevel - reach) h = fill;
    return std::min(h, carve);
}

int RiverNet::nearest(double x, double z, float maxDist, float* dist) const {
    const vec2 p{float(x), float(z)};
    int best = -1;
    float bd = maxDist;
    forChunks(p, [&](const Chunk& c) {
        for (u32 k = c.first; k < c.first + c.count; ++k) {
            const vec4 a = m_pts[k], b = m_pts[k + 1];
            const vec2 ab(b.x - a.x, b.y - a.y);
            const float len2 = glm::dot(ab, ab);
            const float t = len2 > 0.0f ? glm::clamp(glm::dot(p - vec2(a.x, a.y), ab) / len2, 0.0f, 1.0f) : 0.0f;
            const float d = glm::length(p - (vec2(a.x, a.y) + ab * t)) - glm::mix(a.w, b.w, t);
            if (d < bd) bd = d, best = int(c.river);
        }
    });
    if (dist) *dist = bd;
    return best;
}

bool RiverNet::anyWithin(vec2 p, float radius) const {
    for (const Chunk& c : m_chunks)
        if (p.x > c.min.x - radius && p.y > c.min.y - radius && p.x < c.max.x + radius && p.y < c.max.y + radius) return true;
    return false;
}
} // namespace hz
