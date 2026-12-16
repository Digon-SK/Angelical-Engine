#pragma once
#include "core/JobSystem.h"
#include "core/MathUtil.h"
#include "rhi/Resources.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <vector>

namespace hz {
class Device;
class TerrainGenerator;

// Volumen que hace sombra en el mapa de luz: caja girada (edificios) o cupula (copas, rocas).
// Coordenadas del mundo; half = semiejes locales en XZ; base/top = alturas del mundo.
struct ShadowOccluder {
    dvec2 center;
    vec2 half;
    float cosYaw = 1.0f, sinYaw = 0.0f;  // local -> mundo: x = c*lx + s*lz, z = -s*lx + c*lz
    float base = 0.0f, top = 0.0f;
    bool round = false;
};

// Sombras "prelight" que siguen la hora del dia, sin mapas de sombra dinamicos.
//
// Los juegos de PS2 hornearon la sombra en los colores de vertice (prelight): barata, suave y fija.
// Aqui se hornea igual, pero contra el sol del momento y en segundo plano: para cada punto de una
// rejilla del mundo alrededor de la camara se marcha hacia la luz sobre un campo de alturas
// (terreno + edificios + copas) y se guarda la "altura de luz", la altura a partir de la cual ese
// punto ve el sol. En el shader una superficie esta en sombra si queda por debajo: una muestra de
// textura, sin pasadas de profundidad. Dos niveles: 2 m/texel cerca (edificios, arboles, rocas) y
// 24 m/texel hasta ~9 km (montanas y valles). Un segundo canal guarda la oclusion del cielo a ras
// de suelo (pie de muros, bajo aleros y copas, fondos de valle) para el prelight de vertice. Cuando el sol avanza (o la camara se aleja) se
// recalcula en los hilos de baja prioridad y la sombra nueva se funde con la anterior en ~1,5 s:
// las sombras se mueven con la hora como un prelight que se vuelve a hornear.
class PrelightShadows : NonCopyable {
public:
    static constexpr u32 kSize = 384;        // texeles por lado de cada nivel
    static constexpr u32 kLevels = 2;
    static constexpr float kCell[kLevels] = {2.0f, 24.0f};
    static constexpr u32 kMargin[kLevels] = {96, 128};  // texeles de mas alrededor para marchar hacia la luz

    using Provider = std::function<void(double minX, double minZ, double maxX, double maxZ, std::vector<ShadowOccluder>& out)>;

    void init(Device& device, std::shared_ptr<const TerrainGenerator> terrain);
    void shutdown();
    void addProvider(Provider p) { m_providers.push_back(std::move(p)); }

    // Hilo principal, cada frame: lanza recalculos y prepara subidas
    void update(const dvec3& camera, const vec3& lightDir, bool enabled);
    // Copia al array de texturas lo que haya terminado (dentro del command buffer del frame)
    void recordUploads(VkCommandBuffer cmd, u64 frameNumber, u32 framesInFlight);
    // Uniformes: 4 capas (nivel*2 + hueco) y mezcla
    void fillUniforms(const dvec3& camera, vec4 layers[4], vec4& mix) const;

    const Image& texture() const { return m_tex; }
    VkSampler sampler() const { return m_sampler; }

private:
    struct Slot {
        bool valid = false;
        dvec2 origin{0.0};  // esquina minima (mundo)
        double refY = 0.0;  // los texeles guardan altura de luz - refY (half float)
    };
    struct Level {
        // trabajo en curso
        JobCounter jobs;
        bool busy = false;
        bool ready = false;   // resultado listo para subir
        int phase = 0;        // 1 alturas, 2 marcha
        dvec2 origin{0.0};    // esquina minima del nivel (sin margen)
        double refY = 0.0;
        vec3 light{0.0f};
        std::vector<float> heights;          // (kSize + 2*margin)^2: terreno + volumenes
        std::vector<float> ground;           // solo el terreno (para la oclusion del cielo a ras de suelo)
        std::vector<float> lattice;          // nivel 0: alturas del terreno cada 8 m
        std::vector<ShadowOccluder> occluders;
        std::vector<u16> result;             // kSize^2 x 2 half float: altura de luz, oclusion del cielo
        // estado aplicado
        dvec2 lastOrigin{1e30};
        vec3 lastLight{0.0f};
        double lastTime = -1e9;
        Slot slots[2];
        int current = 0;                     // hueco con el resultado mas nuevo
        double blendStart = -1e9;
        u64 lastUploadFrame = 0;
        bool everUploaded = false;
    };

    double now() const;
    void startJob(u32 level, const dvec3& camera, const vec3& light);
    void heightsChunk(u32 level, u32 rowBegin, u32 rowEnd);
    void marchChunk(u32 level, u32 rowBegin, u32 rowEnd);
    float skyOcclusion(u32 level, u32 gx, u32 gz) const;

    Device* m_device = nullptr;
    std::shared_ptr<const TerrainGenerator> m_terrain;
    std::vector<Provider> m_providers;
    Level m_levels[kLevels];
    Image m_tex;
    VkSampler m_sampler = VK_NULL_HANDLE;
    Buffer m_staging[kLevels];
    std::chrono::steady_clock::time_point m_start = std::chrono::steady_clock::now();
    bool m_enabled = false;
};
} // namespace hz
