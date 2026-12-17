#pragma once
#include "core/MathUtil.h"
#include <array>
#include "rhi/Pipeline.h"
#include "rhi/Resources.h"

namespace hz {
class Device;

// Nubes volumetricas por raymarching, portadas del ejemplo "realtime_volumetric_clouds" de CGL
// (Jaysmito Mukherjee, licencia MIT; a su vez sobre el metodo de Sebastian Lague):
//   - dos texturas 3D de ruido generadas al arrancar: forma (128^3, Perlin + fbm de Worley) y
//     detalle (64^3, fbm de Worley), las mismas que el compute shader del ejemplo;
//   - densidad = ruido de forma x gradiente de altura - umbral, erosionada por el detalle;
//   - marcha de luz hacia el sol (transmitancia) y funcion de fase Henyey-Greenstein doble.
// Adaptado al motor: la caja del ejemplo (6 unidades de alto) es aqui una capa infinita entre
// 'base' y 'top' metros, asi que una unidad del ejemplo = (top - base) / 6 m y todos los
// parametros del ejemplo se usan en esas unidades. Luz y ambiente salen del frame (sol/luna y
// cielo); se calculan a baja resolucion con la profundidad de la escena y se funden sobre la
// imagen HDR con un reescalado que respeta los bordes (shaders/vol_clouds.slang).
struct VolumetricCloudSettings {
    bool enabled = true;
    float base = 520.0f;            // m sobre el mar: suelo de la capa
    float top = 1350.0f;            // m: techo de la capa
    // parametros del ejemplo (mismos nombres y valores por defecto)
    float scale = 0.3f;             // u_scale: escala del ruido de forma (el ejemplo: 1, para una caja
                                    // vista de cerca; en el cielo 1 da copos de ~500 m, 0,3 cumulos de km)
    float threshold = 0.65f;        // u_threshold: se resta a la densidad (mas = menos nubes)
    float density = 64.0f;          // u_densityFactor
    float heightFactor = 2.0f;      // u_heightFactor: exponente del gradiente de altura
    float detailScale = 1.0f;       // u_detailScale
    float absorbCloud = 1.0f;       // u_lightAbsorptionThroughCloud
    float absorbSun = 1.0f;         // u_lightAbsorptionTowardsSun
    float steps = 48.0f;            // u_numSteps (el ejemplo: 100)
    float lightSteps = 6.0f;        // u_numLightSteps (el ejemplo: 20)
    // del motor
    // Luz por vertices, como el prelight de los modelos: la transmitancia hacia el sol se calcula
    // solo en una red de puntos fijos en la nube (cada 'lightGrid' m en horizontal, 9 niveles en
    // vertical) y en cada muestra se interpola por tetraedros (baricentricas entre 4 vertices, como
    // los 3 de un triangulo): sombra facetada y angulosa. false = la marcha de luz en cada muestra
    bool vertexLight = true;
    float lightGrid = 280.0f;       // m entre vertices de la red en horizontal
    float brightness = 0.45f;       // albedo de la nube: x la luz del sol y del cielo (1 = pared blanca al sol)
    float ambient = 0.5f;           // luz del cielo en la sombra (x ambiente del frame); el ejemplo no tiene
    float maxDistance = 22000.0f;   // m: mas lejos no se calcula
    float wind = 6.0f;              // m/s de deriva (el ejemplo: u_animationSpeed en unidades/s)
    bool halfResolution = false;    // false = un cuarto de la resolucion interna
};

class VolumetricClouds : NonCopyable {
public:
    // sceneSetLayout: el set 0 de la escena (UBO del frame, ruido...); se reutiliza tal cual
    void init(Device& device, RenderPassCache& passes, VkFormat hdrFormat, VkDescriptorSetLayout sceneSetLayout, VkPipelineCache cache);
    void shutdown();
    void resize(u32 w, u32 h, int divisor, VkImageView hdrView, VkImageView depthView);
    // la imagen del reflejo del agua (sale boca abajo: viewport sin invertir) y su profundidad
    void resizeReflection(u32 w, u32 h, VkImageView colorView, VkImageView depthView);
    void destroyTargets();
    // Una vez por fotograma, fuera de toda pasada y antes de dibujar: deriva del viento y red de luz
    void prepare(VkCommandBuffer cmd, VkDescriptorSet sceneSet, const VolumetricCloudSettings& s, float time, dvec3 cameraPos,
                 vec3 lightDir);
    // marcha (baja resolucion) + fundido sobre la imagen: la escena y el reflejo del agua (con su set de escena,
    // el de la camara reflejada). Las dos usan la misma nube, la misma red de luz y el mismo viento.
    void record(VkCommandBuffer cmd, VkDescriptorSet sceneSet);
    void recordReflection(VkCommandBuffer cmd, VkDescriptorSet reflSceneSet);
    int divisor() const { return m_divisor; }

private:
    struct Target {
        Image low;
        VkFramebuffer lowFb = VK_NULL_HANDLE, hdrFb = VK_NULL_HANDLE;
        DescriptorPool pool;
        VkDescriptorSet set = VK_NULL_HANDLE;
        u32 w = 0, h = 0, lowW = 0, lowH = 0;
        bool flipped = false;  // imagen boca abajo (reflejo)
    };
    void createNoiseTextures();
    void createLightGrid(RenderPassCache& passes);
    void destroyTarget(Target& t);
    void buildTarget(Target& t, u32 w, u32 h, int divisor, VkImageView colorView, VkImageView depthView);
    void draw(VkCommandBuffer cmd, VkDescriptorSet sceneSet, Target& t);
    void pass(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb, u32 w, u32 h, VkPipeline pipe, VkDescriptorSet sceneSet,
              VkDescriptorSet set);

    Device* m_device = nullptr;
    VkFormat m_hdrFormat = VK_FORMAT_UNDEFINED;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkRenderPass m_lowPass = VK_NULL_HANDLE, m_hdrLoadPass = VK_NULL_HANDLE;
    VkPipeline m_march = VK_NULL_HANDLE, m_composite = VK_NULL_HANDLE, m_gridPipe = VK_NULL_HANDLE;
    VkRenderPass m_gridPass = VK_NULL_HANDLE;
    Image m_grid;  // red de luz: los 9 niveles uno al lado del otro en una textura 2D R16F
    VkFramebuffer m_gridFb = VK_NULL_HANDLE;
    VkSampler m_point = VK_NULL_HANDLE, m_linear = VK_NULL_HANDLE, m_repeat = VK_NULL_HANDLE;
    Target m_main, m_refl;
    Image m_shapeNoise, m_detailNoise;  // 3D: 128^3 y 64^3 RGBA8
    int m_divisor = 4;
    bool m_enabled = false;
    vec4 m_push[8] = {};  // parametros del fotograma (prepare); cada destino pone su tamano y orientacion
    // deriva del viento acumulada (m), en doble para que no pierda precision con las horas
    dvec2 m_windOffset{0.0};
    float m_prevTime = -1.0f;
    // la red solo se rehace si cambia lo que la define (va pegada a la nube: el viento no la toca)
    dvec2 m_gridOrigin{1e30};
    vec3 m_gridLightDir{0.0f};
    std::array<float, 11> m_gridParams{};
};

}  // namespace hz
