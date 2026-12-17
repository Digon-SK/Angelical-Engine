#pragma once
#include "physics/PhysicsWorld.h"

namespace hz {
class TerrainGenerator;

// Oleaje del agua movido por Box3D.
//
// La superficie es una rejilla de columnas de agua: cada columna es un cuerpo dinamico de Box3D que solo puede
// moverse en vertical. Sobre cada una actuan su peso (la devuelve al nivel), la presion de las vecinas (propaga
// la onda), el viento, y los cuerpos que se meten en el agua: personajes, ragdolls, cajas. Box3D integra el
// movimiento; las columnas en tierra no existen, asi que las ondas rebotan en las orillas y los muros.
//
//  - Rejilla cercana (64 x 64 a 0,5 m): la celda del estanque del molino de ICO. Las constantes del medio
//    (frente a 1,8 m/s, 1,406 Hz, ondas de 1,28 m, amplitud que cae con 1/t) son las de ese estanque.
//  - Mar de fondo (64 x 64 a 4 m): solo mar abierto; lo levanta el viento.
//
// Las dos siguen al jugador con direccionamiento circular: al moverse solo cambian de sitio las columnas
// que salen por un lado y entran por el otro.
//
// La fisica solo corre cerca del jugador: las columnas a mas de setRadii() de el (y las de tierra) estan
// desactivadas en Box3D y se mueven solas con el mismo temblor y mar de fondo, sin ondas ni rebotes. Un
// margen amortiguado dentro del radio se come las ondas que llegan al borde.
class WaterSim : NonCopyable {
public:
    static constexpr int kN = 64;               // columnas por lado (potencia de 2: el shader usa & 63)
    static constexpr float kNearCell = 0.5f;    // 50 unidades de ICO
    static constexpr float kSwellCell = 4.0f;
    static constexpr float kHeightScale = 0.3f; // metros de desplazamiento por unidad de altura de ICO (h * 30 u)
    static constexpr float kAmbientH = 0.05f;   // amplitud del temblor continuo, en unidades de ICO
    static constexpr float kAmbientHz = 1.8311f;// 120000 / 65536 vueltas por segundo
    static constexpr u32 kMaxFx = 256;
    // bloque que lee la GPU (shaders/water_sim.slang), en vec4
    static constexpr u32 kGpuHeader = 4, kGpuNear = kN * kN / 2, kGpuSwell = kN * kN / 4, kGpuFx = kMaxFx * 2;
    static constexpr u32 kGpuVec4 = kGpuHeader + kGpuNear + kGpuSwell + kGpuFx;

    bool init(std::shared_ptr<const TerrainGenerator> terrain);
    // Radio (m) alrededor del jugador en el que el agua tiene fisica: rejilla cercana y mar de fondo
    void setRadii(float nearRadius, float swellRadius);
    void shutdown();

    // Un paso fijo (dentro de PhysicsWorld::update, antes del paso del mundo principal)
    void step(float dt, const dvec3& focus);
    // Cada fotograma: efectos de la superficie y bloque para la GPU
    void frame(float dt, float alpha);
    const vec4* gpuData() const { return m_gpu.data(); }

    // Desplazamiento de la superficie respecto a su nivel en (x, z), en metros (0 fuera de las rejillas)
    float offset(double x, double z) const;
    // Nivel del agua en reposo (-1000 si no hay) segun el mapa y los parajes; el mar donde el suelo queda debajo
    float restLevel(double x, double z) const;
    // Superficie del agua en (x, z) tal como se dibuja este fotograma (la ola interpolada como en la GPU, triangulos de
    // la malla cercana, mar de fondo suavizado como wsSwell); -1000 si el suelo queda por encima. Para saber si la
    // camara esta bajo el agua: con otra cuenta, a ras de la superficie, la imagen y el efecto no coincidian
    float surfaceAt(double x, double z) const;

    // Una parte de un cuerpo (esfera) que se mueve por el agua: empuja las columnas que toca
    void push(const dvec3& p, float radius, const vec3& velocity);
    // Caida al agua: reparte el impulso (kg m/s, hacia abajo) entre las columnas bajo el cuerpo y saca la salpicadura
    void impact(const dvec3& p, float radius, float impulse, bool splash);
    // Flotacion de una caja de Box3D: empuje de Arquimedes y freno en sus esquinas; el agua recibe la reaccion
    void floatBox(BodyId body, const vec3& halfExtents);

    // Estela de una brazada: arcos concentricos detras de la mano (dir = hacia donde se abren)
    void strokeArcs(const dvec3& p, const vec2& dir, float strength);
    void droplets(const dvec3& p, const vec3& velocity, int count, float spread);

    struct Stats {
        float stepMs = 0.0f;
        u32 columns = 0;      // columnas con fisica
        u32 wetColumns = 0;   // columnas con agua en las dos ventanas
    };
    const Stats& stats() const { return m_stats; }

private:
    struct Train {  // tren de ondas del viento
        float amp, kx, kz, omega;
        float drive;  // aceleracion que hay que dar por metro de ola para que se mantenga
    };
    struct Grid {
        std::vector<float> acc;  // aceleracion de cada columna en este paso
        float cell = 0.5f, k = 0.0f, w0sq = 0.0f, gamma = 0.0f, mass = 1.0f;
        b3WorldId world = b3_nullWorldId;
        std::vector<b3BodyId> body;
        std::vector<float> y, prevY, push, level, ground;
        std::vector<u8> wet;
        std::vector<u8> sim;     // cuerpo activo en Box3D (con agua y dentro del radio)
        std::vector<float> tgt;  // movimiento sin fisica (temblor o mar de fondo) de cada columna
        float radius = 1e9f;
        u32 simCount = 0;
        i64 oi = 0, oj = 0;  // indice de mundo de la primera columna
        bool placed = false, active = false, probed = false;
        i64 probeI = 0, probeJ = 0;
        u32 wetCount = 0;
        vec3 nearest{0.0f, -1000.0f, 0.0f};  // columna con agua mas cercana al jugador: x, nivel, z
    };
    static int slotOf(i64 i, i64 j) { return int(j & (kN - 1)) * kN + int(i & (kN - 1)); }
    void createGrid(Grid& g);
    void recenter(Grid& g, const dvec3& focus, bool sea);
    void sampleColumn(Grid& g, i64 i, i64 j, bool sea);
    void stepNear(float dt);
    void stepSwell(float dt);
    void integrate(Grid& g, float dt);
    void updateSim(Grid& g, float dt);
    // distancia, en celdas, de la columna al borde del radio con fisica (negativa fuera)
    float radiusMargin(const Grid& g, i64 i, i64 j) const;
    float ambient(i64 i, i64 j, double time) const;
    float swellAt(double x, double z, double time, float* velocity = nullptr) const;
    float bilinear(const Grid& g, double x, double z) const;

    std::shared_ptr<const TerrainGenerator> m_terrain;
    template <class F> void spread(const dvec3& p, float reach, F&& f);

    Grid m_near, m_swell;
    struct Source {  // caida al agua: su hueco sigue latiendo un rato (ICO guarda 5, en rueda)
        dvec3 p{0.0};
        float reach = 0.0f, force = 0.0f, age = -1.0f;
    };
    Source m_sources[5];
    int m_nextSource = 0;
    std::vector<Train> m_trains;
    bool m_swellOdd = false;  // el mar de fondo avanza un paso si y otro no
    float m_drawAlpha = 1.0f, m_drawSwellAlpha = 1.0f;  // interpolacion del ultimo frame() (surfaceAt)
    std::vector<float> m_target, m_targetPrev;
    double m_time = 0.0;
    dvec3 m_focus{0.0};
    float m_dt = 1.0f / 60.0f;

    struct Fx {
        int type;  // 0 arcos, 1 corona, 2 penacho, 3 gota
        dvec3 p;
        vec3 v;
        float angle, size, age, life, alpha, seed;
    };
    std::vector<Fx> m_fx;
    u32 m_rand = 1u;
    float rnd();
    std::vector<vec4> m_gpu;
    Stats m_stats;
};
} // namespace hz
