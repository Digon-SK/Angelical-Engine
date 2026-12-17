#pragma once
#include "Camera.h"
#include "GroundCache.h"
#include "MatFX.h"
#include "MeshBuilder.h"
#include "MeshLibrary.h"
#include "PostProcess.h"
#include "PrelightShadows.h"
#include "UiRenderer.h"
#include "RenderSettings.h"
#include "rhi/Device.h"
#include "rhi/Pipeline.h"
#include "rhi/Swapchain.h"
#include "world/DayNightCycle.h"
#include "world/TerrainSystem.h"
#include <memory>
#include <vector>

namespace hz {
class Window;

// Debe coincidir con FrameUBO en shaders/common.slang (std140)
struct FrameUniforms {
    mat4 viewProj, view, proj, invViewProj;
    mat4 shadowMatrix[4];
    vec4 cascadeSplits;
    vec4 cameraWorld;
    vec4 sunDir, moonDir, lightDir, lightColor, sunColor;
    vec4 ambientSky, ambientGround, fogColor, fogParams, screen;
    glm::ivec4 lighting;
    vec4 lightingParams;
    // Estilo grafico: paleta por hora del dia (lineal)
    vec4 worldMap;    // mapa del mundo: x,z minimos, 1/lado, altura minima
    vec4 worldMap2;   // x rango de altura, y = 1 si hay mapa
    vec4 calmWater;   // puerto en calma: x,z minimos, x,z maximos (el mar no hace espuma de orilla dentro)
    // Cielo pintado (colores de pantalla, lineales): degradado de 4 tonos + capa de nubes que gira
    vec4 skyTop;      // rgb cenit
    vec4 skyMid;      // rgb, w = -
    vec4 skyHorizon;  // rgb, w = exposicion total (automatica x sesgo)
    vec4 skyBand;     // rgb franja blanquecina del horizonte (= color de la niebla), w = nubes encendidas
    vec4 cloudLit;    // rgb nube al sol
    vec4 cloudShade;  // rgb panza de la nube
    vec4 volCloudLit;    // nubes volumetricas (timecyc): rgb x la luz del sol
    vec4 volCloudShade;  // rgb x el relleno del cielo en su sombra
    vec4 underwater;     // x = camara bajo el agua, y = superficie sobre la camara (m), z = densidad del agua (1/m)
    // Sombras prelight horneadas contra la luz del momento (PrelightShadows): capa = nivel*2 + hueco
    vec4 prelight[4];  // xz esquina de la textura relativa a la camara, z = 1/lado, w = referencia - camara.y
    vec4 prelightMix;  // x,y peso del hueco 1 de cada nivel, z = activo, w = sombras de mancha
    vec4 blobs[8];     // sombras de mancha de los personajes: xyz pies (relativo a la camara), w radio
    vec4 prelitParams; // prelight de vertice: x = fuerza de la oclusion ambiental, y = parte que apaga al sol
    vec4 groundMask;   // mascara de suelo de un paraje: xz minimos, 1/ancho, 1/alto (0 = sin mascara)
    vec4 lightInfo;    // luces puntuales: x = cuantas, y = noche (0..1); z = distancia del detalle lejano del suelo
    vec4 lights[2 * 16];  // por luz: xyz relativa a la camara + radio, rgb color * intensidad
    vec4 waterDeep;       // color del agua (timecyc, pantalla): honda
    vec4 waterTint;       //   multiplica lo que se ve a traves
    vec4 waterReflect;    //   multiplica el reflejo
    vec4 reflectInfo;     // reflejo plano del agua: x = pasada del reflejo, y = nivel del plano, z = hay imagen de reflejo
    vec4 groundCache;     // cache del suelo (GroundCache.h): 1 / lado del nivel 0, niveles, 1 / semilado cubierto, 1 / texel
    vec4 groundCacheOff[8];  // uv de la camara en cada nivel (xy nivel 2k, zw 2k + 1)
};
constexpr u32 kMaxPointLights = 16;

// Instancia compacta para dibujo masivo (vegetacion, rocas, props): 32 bytes por instancia.
// La posicion es relativa a un origen en double (p.ej. la esquina de una celda del mundo).
struct InstanceData {
    vec3 offset;
    float yaw;      // giro sobre Y (radianes)
    float scale;
    u32 tint;       // RGBA8: rgb multiplica el color de vertice, a = rugosidad
    float wind;     // amplitud de viento (se multiplica por el peso de viento del vertice)
    float lean;     // inclinacion aleatoria (radianes, eje X local)
};

struct RenderStats {
    float cpuFrameMs = 0.0f;
    u32 terrainNodesDrawn = 0;
    u32 terrainTriangles = 0;  // vista principal, faldones incluidos
    u32 shadowNodesDrawn = 0;
    u32 instances = 0;
    u32 drawCalls = 0;
    u32 internalWidth = 0, internalHeight = 0;
};

class Renderer : NonCopyable {
public:
    // Zona de agua en calma (puertos con muelles, canales): el mapa del mundo no conoce sus fondos
    // excavados en tiempo de carga, asi que alli el mar se trata como hondo y sin rompiente
    void setCalmWater(const vec2& minXZ, const vec2& maxXZ) { m_calmWater = vec4(minXZ, maxXZ); }
    bool init(Window& window, RenderSettings& settings, std::shared_ptr<const TerrainGenerator> terrain, bool validation);
    void shutdown();

    // Encola una malla para este frame (posicion en double: mundo enorme)
    void drawMesh(MeshId mesh, const dvec3& position, const quat& rotation, const vec3& scale, const vec4& albedoRoughness,
                  const vec3& emissive = vec3(0));
    void drawCapsule(const dvec3& a, const dvec3& b, float radius, const vec4& albedoRoughness, const vec3& emissive = vec3(0));
    // Malla con skinning (personajes: una sola malla deformada por sus huesos). 'bones' lleva cada hueso de
    // la pose de enlace al mundo, con la traslacion relativa a 'origin' (se copian). Cada vertice lleva en su
    // UV dos huesos y el peso del segundo (packSkin). Se ilumina con la luz de personaje (shading.slang).
    void drawSkinned(MeshId mesh, const dvec3& origin, const mat4* bones, u32 boneCount, const vec4& albedoRoughness,
                     const vec3& emissive = vec3(0));
    static constexpr u32 kMaxSkinBones = 64;
    static u32 packSkin(u32 boneA, u32 boneB, float weightB) {
        const u32 w = u32(std::clamp(weightB, 0.0f, 1.0f) * 65535.0f + 0.5f);
        return ((boneA & 255u) | ((boneB & 255u) << 8)) | (w << 16);
    }
    // UV de una malla con skinning: unorm16 sobre [-0.5, 1.5] (admite algo de repeticion fuera de 0..1)
    static u32 packSkinUV(vec2 uv) {
        uv = glm::clamp((uv + 0.5f) * 0.5f, vec2(0.0f), vec2(1.0f));
        return u32(uv.x * 65535.0f + 0.5f) | (u32(uv.y * 65535.0f + 0.5f) << 16);
    }
    // Capas extra de los arrays de texturas (privado/textures/*_extra.ktx2, solo en local): la
    // primera es extraLayerBase() (0 = no hay)
    u32 extraLayerBase() const { return m_extraLayerBase; }
    u32 extraLayerCount() const { return m_extraLayerCount; }
    static std::string privateDir();
    // Dibujo masivo: los datos deben seguir vivos hasta render() de este frame (no se copian)
    void drawInstances(MeshId mesh, const dvec3& origin, const InstanceData* data, u32 count, bool castShadows = true);

    // Mallas del juego: registrar en carga (re-sube la libreria)
    MeshId registerMesh(const MeshData& data, const std::string& name = {});
    // Registrar muchas mallas seguidas: una sola subida al cerrar el lote (endMeshBatch)
    void beginMeshBatch();
    void endMeshBatch();
    // Las mallas del mundo hornean su oclusion ambiental al registrarse (prelight); los personajes no
    void setBakeOcclusion(bool on) { m_bakeOcclusion = on; }
    bool bakeOcclusion() const { return m_bakeOcclusion; }
    // Efecto de material (reflejo, relieve, doble pasada, UV animada): id para MeshBuilder::matFX
    u32 registerMatFX(const MatFX& fx) { return m_matfx.add(fx); }
    MatFXLibrary& matFX() { return m_matfx; }
    // Sombras horneadas por hora (volumenes de edificios, arboles y rocas: proveedores del juego)
    PrelightShadows& prelight() { return m_prelight; }
    // Sombra de mancha bajo un personaje este frame (se proyecta segun la luz): pies y radio
    // Mascara de suelo de un paraje (Edo) en RGBA8 sobre un rectangulo del mundo (texel en m): r = perfil del
    // camino pisado (0 en el borde, 1 en el eje), g = hierba, b = humedad, a = semiancho del camino / 16 m
    void setGroundMask(double minX, double minZ, float texel, u32 w, u32 h, const std::vector<u32>& rgba);
    // Luz puntual de este fotograma (faroles). Se encienden de noche; el renderer se queda con las mas cercanas
    void addLight(const dvec3& position, float radius, const vec3& color) { m_lights.push_back({position, radius, color}); }
    float nightFactor() const { return m_night; }  // 0 de dia, 1 de noche (fotograma anterior)
    void addBlobShadow(const dvec3& feet, float radius) {
        if (m_blobs.size() < 8) m_blobs.push_back({feet, radius});
    }
    const MeshLibrary& meshes() const { return m_meshes; }
    // Agua de los parajes (estanques, rios de gargantas): se dibuja como los lagos
    void setExtraWaters(const std::vector<WaterBody>& w) { m_extraWaters = w; }
    // Superficie del agua de este fotograma (WaterSim::gpuData, kGpuVec4 vec4). Debe seguir viva hasta render()
    void setWaterData(const void* data) { m_waterData = data; }
    // Altura de la superficie del agua (con la ola) en la vertical de la camara; -1000 si alli no hay agua
    void setCameraWaterSurface(float y) { m_camWaterSurface = y; }
    UiRenderer& ui() { return m_ui; }
    float aspect() const { return m_internalH ? float(m_internalW) / float(m_internalH) : 1.0f; }

    // Dibuja y presenta. Devuelve false si la ventana esta minimizada.
    bool render(const Camera& camera, const SkyState& sky, float time);

    // Recrea los recursos dependientes de la configuracion (sombras, escala, vsync...)
    void applySettings();

    Device& device() { return m_device; }
    TerrainSystem& terrain() { return m_terrain; }
    const RenderStats& stats() const { return m_stats; }
    // HZ_SCREENSHOT=<ruta.ppm> (+ HZ_SCREENSHOT_FRAME, por defecto 300): captura ese frame y lo indica
    bool screenshotDone() const { return m_screenshotDone; }
    const DeviceCaps& caps() const { return m_device.caps(); }
    VkExtent2D outputExtent() const { return m_swapchain.extent(); }

private:
    struct FrameData {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        Buffer ubo, nodes, indirect, instances;
        Buffer water;  // columnas de agua y efectos (WaterSim)
        VkDescriptorSet set = VK_NULL_HANDLE;
        Buffer reflUbo;                              // FrameUBO de la pasada del reflejo del agua
        VkDescriptorSet reflSet = VK_NULL_HANDLE;    // igual que 'set' con reflUbo (y sin la imagen del reflejo)
        VkQueryPool timestamps = VK_NULL_HANDLE;  // perfil de GPU por pasada (HZ_GPU_PROF=1)
        u32 timestampCount = 0;
    };
    // Perfil de GPU: marcas de tiempo por pasada, medias al log cada 2 s
    static constexpr u32 kGpuMarks = 12;
    bool m_gpuProf = false;
    bool m_screenshotDone = false;
    void captureSwapchain(u32 imageIndex, const char* path);
    float m_timestampPeriod = 1.0f;
    double m_gpuAccum[kGpuMarks] = {};
    double m_cpuAccum[8] = {};
    double m_gpuMin[kGpuMarks] = {1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9, 1e9};
    u32 m_gpuFrames = 0;
    double m_gpuLastLog = 0.0;
    struct GpuInstance {
        mat4 model;
        vec4 color;
        vec4 params;
    };
    struct QueuedMesh {
        MeshId mesh;
        dvec3 position;
        quat rotation;
        vec3 scale;
        vec4 color;
        vec3 emissive;
        i32 skinFirst = -1;  // primer hueso en m_skinBones (mallas con skinning)
        u32 skinCount = 0;
    };
    std::vector<mat4> m_skinBones;  // huesos de las mallas con skinning de este fotograma

    void createSceneTargets();
    void destroySceneTargets();
    void createShadowMaps();
    void destroyShadowMaps();
    void createPipelines();
    void createGroundCache();
    void destroyPipelines();
    void createSwapchainFramebuffers();
    void destroySwapchainFramebuffers();
    void recreateSwapchain();
    void updateFrameData(FrameData& f, const Camera& cam, const SkyState& sky, float time, FrameUniforms& u, u32& viewCount,
                         std::vector<Frustum>& frusta, std::vector<u32>& drawCounts);
    void savePipelineCache();

    Window* m_window = nullptr;
    RenderSettings* m_settings = nullptr;
    Device m_device;
    Swapchain m_swapchain;
    RenderPassCache m_passes;
    PostProcess m_post;
    // trails: reproyeccion de la imagen anterior (Renderer::updateFrameData)
    mat4 m_prevViewProj{1.0f}, m_postReproject{1.0f};
    dvec3 m_prevCamPos{0.0};
    bool m_prevVpValid = false, m_postReprojectValid = false;
    bool m_bakeOcclusion = true;
    MeshLibrary m_meshes;
    UiRenderer m_ui;
    TerrainSystem m_terrain;
    PrelightShadows m_prelight;
    GroundCache m_groundCache;  // suelo de biomas horneado alrededor de la camara
    MatFXLibrary m_matfx;
    struct Blob { dvec3 feet; float radius; };
    std::vector<Blob> m_blobs;
    struct PointLight {
        dvec3 p;
        float r;
        vec3 c;
    };
    std::vector<PointLight> m_lights;
    std::vector<std::pair<float, u32>> m_lightScratch;
    float m_night = 0.0f;
    Image m_groundMask;
    Image m_noiseTex;  // ruido de valor precalculado (binding 13)
    VkSampler m_noiseSampler = VK_NULL_HANDLE;
    vec4 m_groundMaskParams{0.0f};
    VkPipelineCache m_pipelineCache = VK_NULL_HANDLE;

    std::vector<FrameData> m_frames;
    u32 m_frameIndex = 0;
    u64 m_frameNumber = 0;
    u32 m_maxInstances = 65536;

    // Escena
    Image m_hdr, m_depth;
    VkFramebuffer m_sceneFb = VK_NULL_HANDLE;
    // Reflejo plano del agua: la escena reflejada en el plano del agua mas cercana (binding 14)
    Image m_reflColor, m_reflDepth;
    Image m_refrColor;  // escena sin agua a media resolucion (binding 16)
    Image m_refrDepth;  // y su profundidad (binding 17)
    u32 m_refrW = 1, m_refrH = 1;
    const void* m_waterData = nullptr;
    float m_camWaterSurface = -1000.0f;
    bool m_underwater = false;
    mat4 m_underwaterInvVp{1.0f};
    float m_underwaterAbove = 0.0f;
    VkFramebuffer m_reflFb = VK_NULL_HANDLE;
    VkSampler m_reflSampler = VK_NULL_HANDLE;
    u32 m_reflW = 1, m_reflH = 1;
    bool m_reflOn = false;     // este fotograma hay pasada de reflejo
    float m_reflPlane = 0.0f;  // nivel del agua reflejada
    void chooseReflectionPlane(const dvec3& cam);
    void writeReflectionDescriptors();
    VkRenderPass m_scenePass = VK_NULL_HANDLE, m_sceneLoadPass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> m_swapchainFbs;
    u32 m_internalW = 0, m_internalH = 0;

    // Sombras
    Image m_shadowMap;
    // Mapa del mundo en la GPU: color de suelo + bioma (RGBA8) y altura + nivel del agua (RG16)
    Image m_mapColor, m_mapHeight;
    VkSampler m_mapSampler = VK_NULL_HANDLE;
    vec4 m_mapParams[2]{};
    vec4 m_calmWater{0.0f};
    void createSurfaceTextures();
    void logShaderStats();
    void createSkyTexture();
    Image m_skyTex;
    VkSampler m_skySampler = VK_NULL_HANDLE;
    Image m_surfaceTex;
    Image m_cardTex;  // tarjetas de alta resolucion (ultimas capas de m_surfaceTex)
    VkSampler m_surfaceSampler = VK_NULL_HANDLE;
    u32 m_surfaceLayers = 1;
    u32 m_extraLayerBase = 0, m_extraLayerCount = 0;
    std::vector<LakeInfo> m_lakes;
    std::vector<WaterBody> m_extraWaters;
    void createWorldMapTextures(const WorldMap* map);
    std::vector<VkImageView> m_shadowViews;
    std::vector<VkFramebuffer> m_shadowFbs;
    VkRenderPass m_shadowPass = VK_NULL_HANDLE;
    VkSampler m_shadowSampler = VK_NULL_HANDLE;
    int m_shadowRes = 0, m_shadowLayers = 0;

    // Pipelines
    VkDescriptorSetLayout m_sceneSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_sceneLayout = VK_NULL_HANDLE;
    DescriptorPool m_scenePool;
    // variantes sin 'discard' (early-Z): terreno fuera de fundido y mallas sin tarjetas
    VkPipeline m_terrainSolidPipe = VK_NULL_HANDLE, m_terrainEmulSolidPipe = VK_NULL_HANDLE;
    VkPipeline m_meshSolidPipe = VK_NULL_HANDLE, m_meshEmulSolidPipe = VK_NULL_HANDLE;
    VkPipeline m_terrainFarPipe = VK_NULL_HANDLE, m_terrainEmulFarPipe = VK_NULL_HANDLE;  // nodos lejanos sin muestreo
    float m_terrainFarDist = 0.0f;  // distancia donde el suelo empieza a usar las medias (0 = nunca)
    u32 m_terrainFarFirst = 0;      // en la vista principal: [0, far) cercanos, [far, solid) lejanos, resto en fundido
    u32 m_terrainSolidCount = 0;  // nodos de la vista principal sin fundido (van primero en la lista)
    u32 m_reflFarFirst = 0;       // lo mismo para la vista del reflejo del agua
    u32 m_reflSolidCount = 0;
    VkPipeline m_terrainPipe = VK_NULL_HANDLE, m_terrainEmulPipe = VK_NULL_HANDLE, m_terrainWire = VK_NULL_HANDLE,
               m_terrainShadow = VK_NULL_HANDLE;
    VkPipeline m_meshPipe = VK_NULL_HANDLE, m_meshEmulPipe = VK_NULL_HANDLE, m_meshShadow = VK_NULL_HANDLE;
    VkPipeline m_meshEdgePipe = VK_NULL_HANDLE, m_meshEmulEdgePipe = VK_NULL_HANDLE;  // bordes suaves del follaje
    VkPipeline m_skyPipe = VK_NULL_HANDLE, m_waterPipe = VK_NULL_HANDLE, m_waterFxPipe = VK_NULL_HANDLE;
    VkPipeline m_cloudPipe = VK_NULL_HANDLE;
    static constexpr u32 kCloudCount = 46;  // nubes en la capa que rodea a la camara (shaders/clouds.slang)
    // nubes volumetricas (render/VolumetricClouds.h): pasada propia tras la escena opaca
    VolumetricClouds m_volClouds;
    VkImageView m_volHdrView = VK_NULL_HANDLE, m_volDepthView = VK_NULL_HANDLE;

    std::vector<QueuedMesh> m_queued;
    std::vector<GpuInstance> m_instanceScratch;
    struct BulkBatch {
        MeshId mesh;
        dvec3 origin;
        const InstanceData* data;
        u32 count;
        bool shadow;
        u32 firstOut;
    };
    std::vector<BulkBatch> m_bulk;
    struct MeshBatch {
        MeshId mesh;
        u32 first, count;
        bool shadow;
    };
    std::vector<MeshBatch> m_batches;
    std::vector<Frustum> m_frustaScratch;
    std::vector<u32> m_drawCountScratch;
    // draws indirectos del terreno por vista, en memoria normal: el buffer indirecto mapeado puede estar en
    // VRAM (Smart Access Memory), donde leer desde la CPU es lentisimo; se ordena aqui y se copia de una vez
    std::vector<std::vector<VkDrawIndexedIndirectCommand>> m_cullScratch;
    mat4 m_shadowViewProj[4];
    RenderStats m_stats;
    bool m_swapchainDirty = false;
    PresentMode m_presentMode = PresentMode::VSync;
};
} // namespace hz
