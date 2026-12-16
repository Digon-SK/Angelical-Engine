#include "Landmarks.h"
#include <algorithm>
#include <cmath>

namespace hz {

namespace {
enum Kind { kFlat = 0, kBowl, kChannel, kBasin, kDunes, kRect, kCustom };

// distancia a una polilinea y posicion a lo largo de ella (m desde el inicio)
float polyDist(const std::vector<vec2>& pts, vec2 p, float& along, float& total) {
    float best = 1e30f, acc = 0.0f;
    along = 0.0f;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        vec2 a = pts[i], b = pts[i + 1], ab = b - a;
        float len2 = glm::dot(ab, ab), len = std::sqrt(len2);
        float t = len2 > 0.0f ? glm::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
        float d = glm::length(p - (a + ab * t));
        if (d < best) {
            best = d;
            along = acc + t * len;
        }
        acc += len;
    }
    total = acc;
    return best;
}
} // namespace

LandmarkSet::LandmarkSet() : m_noise(0x51A7u) {}

void LandmarkSet::addBox(vec2 mn, vec2 mx, int kind, int index) {
    m_boxes.push_back({mn, mx, kind, index});
    m_min = glm::min(m_min, mn);
    m_max = glm::max(m_max, mx);
}

void LandmarkSet::add(LmCustom c) {
    const vec2 mn = c.min, mx = c.max;
    m_custom.push_back(std::move(c));
    addBox(mn, mx, kCustom, int(m_custom.size()) - 1);
}

void LandmarkSet::add(const LmRect& r) {
    m_rects.push_back(r);
    const float c = std::abs(std::cos(r.rotation)), s = std::abs(std::sin(r.rotation));
    const vec2 ext(r.half.x * c + r.half.y * s + r.falloff, r.half.x * s + r.half.y * c + r.falloff);
    addBox(r.center - ext, r.center + ext, kRect, int(m_rects.size()) - 1);
}

float LandmarkSet::applyRect(const LmRect& r, vec2 p, float base, float detail, float h) const {
    const vec2 q = p - r.center;
    const float c = std::cos(r.rotation), s = std::sin(r.rotation);
    const float lx = q.x * c + q.y * s;
    const vec2 l(std::abs(lx), std::abs(-q.x * s + q.y * c));
    const vec2 o = glm::max(l - r.half, vec2(0.0f));
    const float d = glm::length(o);
    float w = 1.0f - smoothstep(0.0f, std::max(r.falloff, 0.01f), d);
    if (w <= 0.0f) return h;
    if (r.landOnly) w *= smoothstep(-1.5f, 0.5f, base);
    const float target = r.level < -999.0f ? base + detail * r.keepDetail : r.level + lx * r.grade + detail * r.keepDetail;
    return glm::mix(h, target, w);
}

void LandmarkSet::add(const LmFlatten& f) {
    m_flat.push_back(f);
    const float r = f.radius + f.falloff;
    addBox(f.center - vec2(r), f.center + vec2(r), kFlat, int(m_flat.size()) - 1);
}
void LandmarkSet::add(const LmBowl& b) {
    m_bowls.push_back(b);
    m_bowls.back().openDir = glm::normalize(b.openDir);
    const float r = b.radius + b.falloff + 400.0f;  // la salida se prolonga
    addBox(b.center - vec2(r), b.center + vec2(r), kBowl, int(m_bowls.size()) - 1);
}
void LandmarkSet::add(const LmChannel& c) {
    m_channels.push_back(c);
    vec2 mn(1e30f), mx(-1e30f);
    for (vec2 p : c.points) {
        mn = glm::min(mn, p);
        mx = glm::max(mx, p);
    }
    const float pad = c.halfTop + c.wallNoise + 4.0f;
    addBox(mn - vec2(pad), mx + vec2(pad), kChannel, int(m_channels.size()) - 1);
}
void LandmarkSet::add(const LmBasin& b) {
    m_basins.push_back(b);
    const float r = std::max(b.radii.x, b.radii.y) * 1.7f + 6.0f;
    addBox(b.center - vec2(r), b.center + vec2(r), kBasin, int(m_basins.size()) - 1);
}
void LandmarkSet::add(const LmDunes& d) {
    m_dunes.push_back(d);
    m_dunes.back().axis = glm::normalize(d.axis);
    const float r = std::max(d.halfLength, d.inland) + 60.0f;
    addBox(d.center - vec2(r), d.center + vec2(r), kDunes, int(m_dunes.size()) - 1);
}

bool LandmarkSet::apply(double x, double z, float base, float detail, float& h) const {
    const vec2 p{float(x), float(z)};
    if (p.x < m_min.x || p.y < m_min.y || p.x > m_max.x || p.y > m_max.y) return false;
    bool touched = false;
    h = base + detail;
    for (const Box& b : m_boxes) {
        if (p.x < b.min.x || p.y < b.min.y || p.x > b.max.x || p.y > b.max.y) continue;
        touched = true;
        switch (b.kind) {
        case kFlat: h = applyFlatten(m_flat[size_t(b.index)], p, detail, h); break;
        case kBowl: h = applyBowl(m_bowls[size_t(b.index)], p, h, detail); break;
        case kChannel: h = applyChannel(m_channels[size_t(b.index)], p, h); break;
        case kBasin: h = applyBasin(m_basins[size_t(b.index)], p, h); break;
        case kDunes: h = applyDunes(m_dunes[size_t(b.index)], p, h, detail); break;
        case kRect: h = applyRect(m_rects[size_t(b.index)], p, base, detail, h); break;
        case kCustom: h = m_custom[size_t(b.index)].fn(p, base + detail, h); break;
        }
    }
    return touched;
}

float LandmarkSet::applyFlatten(const LmFlatten& f, vec2 p, float detail, float h) const {
    const float d = glm::length(p - f.center);
    const float w = 1.0f - smoothstep(f.radius, f.radius + f.falloff, d);
    if (w <= 0.0f) return h;
    return glm::mix(h, f.level + detail * f.keepDetail, w);
}

// Circo: dentro, suelo + pared (r/R)^k hasta el borde (con aristas de ruido ridged); fuera, el
// borde se funde con el terreno natural; en el sector de salida el suelo sigue cuesta abajo.
float LandmarkSet::applyBowl(const LmBowl& b, vec2 p, float natural, float detail) const {
    const vec2 q = p - b.center;
    const float r = glm::length(q);
    const float R = b.radius;
    const float ang = r > 1e-3f ? std::acos(glm::clamp(glm::dot(q / r, b.openDir), -1.0f, 1.0f)) : kPi;
    const float s = smoothstep(b.openHalfAngle, b.openHalfAngle + 0.55f, ang);  // 0 en la salida, 1 en la pared
    const float drop = b.rim - b.floor;
    // aristas: crestas ridged a lo largo de la pared (canchales y espolones)
    const float a = std::atan2(q.y, q.x);
    const float jag = m_noise.ridged(double(a) * 5.0 + 11.0, double(r) / 55.0, 3) - 0.5f;
    // picos y collados: el borde sube y baja a gran escala (no un anillo de dientes iguales)
    const float rimH = b.rim + drop * b.rimVar * (m_noise.simplex(double(a) * 1.7 + 3.0, 7.7) + 0.5f * m_noise.simplex(double(a) * 4.1 - 2.0, 1.3));
    if (r <= R) {
        const float u = r / R;
        const float wall = std::pow(u, b.wallExp);
        const float rimEff = glm::mix(b.floor, rimH, s);
        const float floorTilt = (1.0f - s) * 0.0f + u * drop * 0.04f;  // el suelo sube un poco hacia la pared
        return b.floor + floorTilt + (rimEff - b.floor) * wall + jag * drop * b.jag * wall * s + detail * (0.35f + 0.4f * wall);
    }
    const float t = smoothstep(R, R + b.falloff, r);
    const float rimSide = glm::mix(rimH + jag * drop * b.jag * 0.6f, natural, t);
    const float outlet = std::min(natural, b.floor + (r - R) * b.outletSlope + detail * 0.4f);
    return glm::mix(outlet, rimSide, s);
}

// Garganta: dentro del semiancho del lecho, la cota del lecho; la pared sube en ~1.5 m
// horizontales (casi vertical) con un borde irregular (columnas de basalto, entrantes).
float LandmarkSet::applyChannel(const LmChannel& c, vec2 p, float h) const {
    float along = 0.0f, total = 0.0f;
    const float d = polyDist(c.points, p, along, total);
    // wallNoise <= 0: canal de obra (fosos, canales con muro de piedra): paredes rectas
    const float wn = c.wallNoise <= 0.0f ? 0.0f : m_noise.fbm(double(along) / 9.0, 3.7, 3) * c.wallNoise + m_noise.simplex(double(along) / 2.3, 8.1) * 0.6f;
    float taper = smoothstep(0.0f, c.taper, along) * smoothstep(0.0f, c.taper, total - along);
    taper = 0.25f + 0.75f * taper;
    const float halfTop = (c.halfTop + wn) * taper;
    const float halfFloor = std::max(0.5f, (c.halfFloor + wn * 0.5f) * taper);
    if (d >= halfTop + 0.5f) return h;
    // lecho: algo mas hondo en el centro
    const float bed = c.floor - (c.wallNoise <= 0.0f ? 0.4f : 1.2f) * (1.0f - smoothstep(0.0f, halfFloor, d));
    // pared: escalonada (columnas) y casi vertical
    const float tw = smoothstep(halfFloor, halfTop, d);
    const float steep = std::pow(tw, 3.5f);
    const float target = glm::mix(bed, h, steep);
    return std::min(h, target);
}

float LandmarkSet::applyBasin(const LmBasin& b, vec2 p, float h) const {
    const vec2 q = p - b.center;
    const float cs = std::cos(b.rotation), sn = std::sin(b.rotation);
    const vec2 l(q.x * cs + q.y * sn, -q.x * sn + q.y * cs);
    const vec2 nrm = l / b.radii;
    const float e = glm::length(nrm);
    const float rr = std::min(b.radii.x, b.radii.y);
    if (e < 1.0f) {
        const float bed = b.level - 0.4f - b.depth * (1.0f - e * e);
        return std::min(h, bed);
    }
    // orilla: sube desde el nivel; ademas nunca por debajo del agua cerca (sin agua flotando)
    const float bank = b.level + 0.25f + (e - 1.0f) * rr * b.bankSlope;
    float out = std::min(h, bank);
    const float keep = 1.0f - smoothstep(1.35f, 1.65f, e);
    out = glm::mix(out, std::max(out, b.level + 0.3f), keep);
    return out;
}

// Dunas: cordon principal asimetrico (barlovento suave del lado del mar, cara de avalancha
// empinada tierra adentro), dunas transversales menores y el borde fundido con el terreno.
float LandmarkSet::applyDunes(const LmDunes& d, vec2 p, float natural, float detail) const {
    const vec2 q = p - d.center;
    const vec2 perp(-d.axis.y, d.axis.x);
    const float u = glm::dot(q, d.axis), v = glm::dot(q, perp);
    const float mU = 1.0f - smoothstep(d.halfLength * 0.7f, d.halfLength, std::abs(u));
    const float mV = smoothstep(-20.0f, 35.0f, v) * (1.0f - smoothstep(d.inland * 0.75f, d.inland, v));
    const float m = mU * mV;
    if (m <= 0.0f) return natural;
    const float ridgeV = d.ridgeOffset + 28.0f * m_noise.simplex(double(u) / 170.0, 3.3);
    const float hk = 0.75f + 0.35f * (0.5f + 0.5f * m_noise.simplex(double(u) / 260.0, 9.1));
    const float dv = v - ridgeV;
    const float ridge = d.ridgeHeight * hk * std::exp(-(dv * dv) / (dv < 0.0f ? 85.0f * 85.0f : 26.0f * 26.0f));
    // dunas transversales en el barlovento (crestas perpendiculares al viento del mar)
    const float wav = std::sin((v + 12.0f * m_noise.simplex(double(u) / 60.0, 1.7)) / 38.0f * 6.2832f);
    const float trans = 2.6f * std::max(wav, -0.3f) * smoothstep(10.0f, 60.0f, v) * (1.0f - smoothstep(ridgeV - 40.0f, ridgeV, v));
    const float sand = d.base + ridge + trans + detail * 0.15f;
    return glm::mix(natural, std::max(sand, natural * 0.4f + sand * 0.6f), m);
}

float LandmarkSet::snowShift(double x, double z) const {
    float s = 0.0f;
    for (const LmSnowStreaks& st : m_snow) {
        const vec2 q = vec2(float(x), float(z)) - st.center;
        const float r = glm::length(q);
        if (r > st.radius) continue;
        const float a = std::atan2(q.y, q.x);
        // barrancos radiales: ruido estirado en el angulo (lenguas de nieve que bajan)
        const float g = m_noise.ridged(double(a) * 14.0, double(r) / 260.0, 3);
        const float fine = m_noise.simplex(double(a) * 40.0, double(r) / 90.0);
        s += -(g - 0.45f) * st.amount * 1.6f - fine * st.amount * 0.35f;
        s -= st.lower * (1.0f - smoothstep(st.radius * 0.7f, st.radius, r));
    }
    return s;
}

float LandmarkSet::waterLevel(double x, double z) const {
    const vec2 p{float(x), float(z)};
    for (const WaterBody& w : m_waters)
        if (p.x >= w.min.x && p.y >= w.min.y && p.x <= w.max.x && p.y <= w.max.y) return w.level;
    return -1000.0f;
}
int LandmarkSet::zone(double x, double z) const {
    const vec2 p{float(x), float(z)};
    int tag = 0;
    float best = 1e30f;
    for (const LmZone& zn : m_zones) {
        const float d = glm::length(p - zn.center);
        if (d < zn.radius && zn.radius < best) {
            best = zn.radius;
            tag = zn.tag;
        }
    }
    return tag;
}

float LandmarkSet::sand(double x, double z) const {
    float s = 0.0f;
    for (const LmDunes& d : m_dunes) {
        const vec2 q = vec2{float(x), float(z)} - d.center;
        const vec2 perp(-d.axis.y, d.axis.x);
        const float u = glm::dot(q, d.axis), v = glm::dot(q, perp);
        // algo mas de arena que de relieve: la playa y el pie del cordon tambien son arena
        const float mU = 1.0f - smoothstep(d.halfLength * 0.8f, d.halfLength * 1.05f, std::abs(u));
        const float mV = 1.0f - smoothstep(d.inland * 0.85f, d.inland * 1.05f, v);
        const float edge = m_noise.simplex(double(u) / 45.0, double(v) / 45.0) * 0.25f;
        s = std::max(s, glm::clamp(mU * mV * (v > -60.0f ? 1.0f : 0.0f) + edge * mU * mV, 0.0f, 1.0f));
    }
    return s;
}
} // namespace hz
