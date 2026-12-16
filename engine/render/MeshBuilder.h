#pragma once
#include "MeshLibrary.h"
#include <algorithm>

namespace hz {

// Constructor de mallas procedurales low-poly con color por vertice.
//  - Sombreado plano (facetado) por defecto: look estilizado de la era PS2 sin texturas.
//  - Pila de transformaciones: se compone un objeto (arbol, torii, katana...) a partir de
//    primitivas colocadas en espacio local.
//  - El canal alfa del color es el peso de viento (0 = rigido, 1 = se mece del todo).
//  - El winding se corrige solo: cada triangulo queda orientado hacia su normal "exterior".
class MeshBuilder {
public:
    MeshBuilder& color(const vec3& rgb, float wind = 0.0f);
    MeshBuilder& wind(float w);
    // Textura de las primitivas siguientes (capa de assets/textures/surfaces.hztex, -1 = ninguna)
    // repetida cada 'tile' metros en espacio local (triplanar). 'own' (0..1) = cuanto sustituye
    // el color propio de la textura al tono del vertice (0 = solo detalle sobre el color dado).
    MeshBuilder& surface(int layer, float tile = 1.0f, float own = 0.0f) {
        m_surface = layer < 0 ? 0u
                              : (u32(layer + 1) & 255u) | (u32(std::clamp(tile * 16.0f, 1.0f, 255.0f)) << 8) |
                                    (u32(std::clamp(own, 0.0f, 1.0f) * 255.0f + 0.5f) << 16);
        m_fx = layerMatFX(layer);
        return *this;
    }
    // Tarjeta de follaje: textura con transparencia mapeada por UV (0..1 en el quad) y alpha test
    MeshBuilder& cardSurface(int layer, float own = 0.0f) {
        m_surface = (u32(layer + 1) & 255u) | (16u << 8) | (u32(std::clamp(own, 0.0f, 1.0f) * 255.0f + 0.5f) << 16) | (1u << 24);
        m_fx = layerMatFX(layer);
        return *this;
    }
    u32 surfaceBits() const { return m_surface; }
    // Efecto de material de las primitivas siguientes (Renderer::registerMatFX; 0 = ninguno).
    // surface() pone el efecto por defecto de la capa: llamar despues para cambiarlo.
    MeshBuilder& matFX(u32 id) { m_fx = id; return *this; }
    // Efecto por defecto de cada capa de textura (el MatFX va con el material, como en la epoca)
    static void setLayerMatFX(int layer, u32 id) { if (layer >= 0 && layer < 256) s_layerFx[layer] = id; }
    static u32 layerMatFX(int layer) { return layer >= 0 && layer < 256 ? s_layerFx[layer] : 0u; }
    u32 currentMatFX() const { return m_fx; }
    const vec3& currentColor() const { return m_color; }
    float currentWind() const { return m_wind; }
    bool isCardSurface() const { return (m_surface >> 24) & 1u; }
    MeshBuilder& surfaceBits(u32 bits) { m_surface = bits; return *this; }
    MeshBuilder& flat(bool f) { m_flat = f; return *this; }
    // Variacion aleatoria de brillo por cara (0..1): rompe la uniformidad del color plano
    MeshBuilder& jitter(float amount, u32 seed = 1) { m_jitter = amount; m_seed = seed; return *this; }

    MeshBuilder& push(const mat4& m);  // multiplica sobre la transformada actual
    MeshBuilder& pushTRS(const vec3& t, const quat& r = quat(1, 0, 0, 0), const vec3& s = vec3(1.0f));
    MeshBuilder& pop();

    // Primitivas (espacio local de la transformada actual)
    MeshBuilder& box(const vec3& center, const vec3& halfExtents);
    // Cilindro/cono truncado a lo largo de Y desde y0 a y1 (radios r0, r1)
    MeshBuilder& cylinder(float y0, float y1, float r0, float r1, int segments, bool caps = true);
    MeshBuilder& cone(float y0, float y1, float radius, int segments) { return cylinder(y0, y1, radius, 0.0f, segments, true); }
    // Esfera low-poly (icosaedro subdividido) con deformacion opcional por ruido
    MeshBuilder& sphere(const vec3& center, const vec3& radii, int subdivisions = 1, float noise = 0.0f);
    // Prisma triangular (tejados a dos aguas): base en y=0, cumbrera en y=height, a lo largo de X
    MeshBuilder& gable(const vec3& halfExtents, float height);
    // Cuadrilatero (a doble cara si twoSided): hojas, hierba, papel
    MeshBuilder& quad(const vec3& a, const vec3& b, const vec3& c, const vec3& d, bool twoSided = true);
    MeshBuilder& triangle(const vec3& a, const vec3& b, const vec3& c, const vec3& outwardHint);
    // Triangulo con normal y color (rgb + peso de viento) por vertice: degradados, briznas con
    // normal hacia arriba... Respeta el winding dado; con twoSided emite tambien la cara opuesta
    // con LAS MISMAS normales (para hojas finas que deben iluminarse igual por ambos lados).
    MeshBuilder& triangleEx(const vec3 p[3], const vec3 n[3], const vec4 c[3], bool twoSided = true, const vec2* uv = nullptr);
    // Tarjeta (quad con UV, doble cara): centro y semiejes; la U de la textura va por halfRight
    // (u = 0 en center - halfRight) y la V por halfUp (v = 1 abajo, 0 arriba). Normales "de
    // volumen": mezcla de la normal del plano con la direccion desde volumeCenter, para que un
    // grupo de tarjetas (copa) se ilumine como un volumen y no como laminas sueltas.
    MeshBuilder& card(const vec3& center, const vec3& halfRight, const vec3& halfUp, const vec3& volumeCenter,
                      float volumeNormal = 0.8f, const vec4& uvRect = vec4(0, 0, 1, 1));

    MeshData build() const { return m_data; }
    // Como build(), pero solo con lo que se ve desde fuera. box(), cylinder() con tapas y gable()
    // registran su cuerpo macizo convexo; aqui se quitan los triangulos enterrados por completo en
    // uno de esos cuerpos (un peldano metido en el siguiente, un pilar dentro del muro, dos cajas
    // pegadas cara con cara...) y los que miran abajo apoyados en el suelo (todo y <= groundY).
    // Despues suelda los vertices repetidos. 'culled' devuelve cuantos triangulos se fueron.
    MeshData buildClosed(float groundY = -1e30f, int* culled = nullptr) const;
    // Desactiva el registro de cuerpos para las primitivas siguientes (una caja que no tapa: un
    // hueco oscuro, un panel de papel...). Vuelve con solids(true).
    MeshBuilder& solids(bool on) { m_recordSolids = on; return *this; }
    // Registra un cuerpo macizo (caja) sin dibujar nada: el volumen que encierra una piel hecha a mano con
    // quad(), para que buildClosed sepa que lo que queda dentro no se ve
    MeshBuilder& solidBox(const vec3& center, const vec3& halfExtents);
    const MeshData& data() const { return m_data; }
    void clear() { m_data = {}; }

private:
    void emitTri(vec3 a, vec3 b, vec3 c, const vec3& na, const vec3& nb, const vec3& nc, bool smooth, const vec3& outward);
    // cuerpo convexo: puntos en espacio local actual + una terna de puntos por cara (su plano)
    void addSolid(const vec3* pts, int n, const int (*faces)[3], int nFaces);
    struct Solid {
        std::vector<vec4> planes;  // dot(n, p) + w <= 0 dentro
        vec3 mn, mx;
    };
    std::vector<Solid> m_solids;
    bool m_recordSolids = true;
    u32 packedColor(float faceShade) const;
    float nextRandom();

    MeshData m_data;
    std::vector<mat4> m_stack{mat4(1.0f)};
    vec3 m_color{1.0f};
    float m_wind = 0.0f;
    u32 m_surface = 0;
    u32 m_fx = 0;
    inline static u32 s_layerFx[256]{};
    bool m_flat = true;
    float m_jitter = 0.0f;
    u32 m_seed = 1;
};

u32 packColorRGBA8(const vec4& c);
// Prelight: oclusion ambiental por vertice en los bits 25..31 de MeshVertex::surface
void bakeVertexOcclusion(MeshData& m);
} // namespace hz
