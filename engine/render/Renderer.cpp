#include "Renderer.h"
#include "physics/WaterSim.h"
#include "MeshBuilder.h"
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include "core/JobSystem.h"
#include "core/Log.h"
#include "render/TextureFile.h"
#include "core/Timer.h"
#include "platform/Window.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>

namespace hz {

static constexpr const char* kPipelineCacheFile = "pipeline_cache.bin";

// ---------------------------------------------------------------------------
bool Renderer::init(Window& window, RenderSettings& settings, std::shared_ptr<const TerrainGenerator> terrain, bool validation) {
    m_window = &window;
    m_settings = &settings;
    if (!m_device.init(window, validation)) {
        m_device.shutdown();  // instancia y superficie que llegaran a crearse
        return false;
    }
    m_passes.init(m_device);

    // Cache de pipelines en disco: los arranques posteriores son mucho mas rapidos
    {
        std::vector<char> data;
        std::ifstream f(kPipelineCacheFile, std::ios::binary | std::ios::ate);
        if (f) {
            data.resize(size_t(f.tellg()));
            f.seekg(0);
            f.read(data.data(), std::streamsize(data.size()));
        }
        VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        ci.initialDataSize = data.size();
        ci.pInitialData = data.empty() ? nullptr : data.data();
        if (vkCreatePipelineCache(m_device.handle(), &ci, nullptr, &m_pipelineCache) != VK_SUCCESS) {
            ci.initialDataSize = 0;
            ci.pInitialData = nullptr;
            VK_CHECK(vkCreatePipelineCache(m_device.handle(), &ci, nullptr, &m_pipelineCache));
        }
    }

    m_presentMode = settings.vsync ? PresentMode::VSync : PresentMode::Mailbox;
    if (!m_swapchain.create(m_device, window.width(), window.height(), m_presentMode)) return false;

    const DeviceCaps& caps = m_device.caps();
    RenderPassKey sk;
    sk.color = caps.hdrFormat;
    sk.colorLoad = VK_ATTACHMENT_LOAD_OP_CLEAR;
    sk.depth = caps.depthFormat;
    sk.depthLoad = VK_ATTACHMENT_LOAD_OP_CLEAR;
    m_scenePass = m_passes.get(sk);
    sk.colorLoad = sk.depthLoad = VK_ATTACHMENT_LOAD_OP_LOAD;  // segunda parte de la escena: el agua y lo que va tras ella
    m_sceneLoadPass = m_passes.get(sk);
    RenderPassKey shk;
    shk.depth = caps.depthFormat;
    shk.depthLoad = VK_ATTACHMENT_LOAD_OP_CLEAR;
    m_shadowPass = m_passes.get(shk);

    m_sceneSetLayout = DescriptorLayoutBuilder()
                           .add(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_SHADER_STAGE_ALL_GRAPHICS)
                           .add(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                           .add(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_VERTEX_BIT)
                           .add(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_VERTEX_BIT)
                           .add(4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                           .add(5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                           .add(6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
                           .add(7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_ALL_GRAPHICS)
                           .add(8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                           .add(9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_FRAGMENT_BIT)          // tabla de MatFX
                           .add(10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // mapas de entorno
                           .add(11, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // tarjetas de alta resolucion
                           .add(12, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // mascara de suelo
                           .add(13, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_ALL_GRAPHICS) // ruido (rejilla de valores)
                           .add(14, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // reflejo plano del agua
                           .add(15, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)  // columnas de agua (WaterSim)
                           .add(16, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // escena sin agua (refraccion)
                           .add(17, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // su profundidad
                           .add(18, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT) // cache del suelo (GroundCache)
                           .build(m_device);
    m_sceneLayout = createPipelineLayout(m_device, {m_sceneSetLayout}, sizeof(mat4), VK_SHADER_STAGE_VERTEX_BIT);
    m_scenePool.init(m_device, 8);  // por frame en vuelo: el conjunto de la escena y el del reflejo
    m_shadowSampler = createSampler(m_device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, 1.0f, true,
                                    VK_COMPARE_OP_LESS_OR_EQUAL);

    // Recursos por frame en vuelo
    const u32 maxNodes = u32(std::max(256, settings.maxTerrainNodes));
    m_frames.resize(u32(std::clamp(settings.framesInFlight, 1, 3)));
    for (FrameData& f : m_frames) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = m_device.graphicsFamily();
        VK_CHECK(vkCreateCommandPool(m_device.handle(), &pci, nullptr, &f.pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(m_device.handle(), &ai, &f.cmd));
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_CHECK(vkCreateFence(m_device.handle(), &fci, nullptr, &f.fence));
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(m_device.handle(), &sci, nullptr, &f.imageAvailable));
        if (const char* gp = std::getenv("HZ_GPU_PROF"); gp && *gp == '1') {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = kGpuMarks;
            VK_CHECK(vkCreateQueryPool(m_device.handle(), &qi, nullptr, &f.timestamps));
            VkPhysicalDeviceProperties pp;
            vkGetPhysicalDeviceProperties(m_device.physical(), &pp);
            m_timestampPeriod = pp.limits.timestampPeriod;
            m_gpuProf = true;
        }
        f.ubo = createBuffer(m_device, sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, MemoryUsage::CpuToGpu, "FrameUBO");
        f.nodes = createBuffer(m_device, sizeof(vec4) * 2 * maxNodes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUsage::CpuToGpu,
                               "TerrainNodes");
        // vistas: principal + 4 cascadas + reflejo del agua
        f.indirect = createBuffer(m_device, sizeof(VkDrawIndexedIndirectCommand) * maxNodes * 6, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                                  MemoryUsage::CpuToGpu, "TerrainIndirect");
        f.instances = createBuffer(m_device, sizeof(GpuInstance) * m_maxInstances, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                   MemoryUsage::CpuToGpu, "Instances");
        f.water = createBuffer(m_device, sizeof(vec4) * WaterSim::kGpuVec4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUsage::CpuToGpu, "WaterSim");
        std::memset(f.water.mapped, 0, sizeof(vec4) * WaterSim::kGpuVec4);
        f.set = m_scenePool.allocate(m_sceneSetLayout);
        f.reflUbo = createBuffer(m_device, sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, MemoryUsage::CpuToGpu, "FrameUBOReflejo");
        f.reflSet = m_scenePool.allocate(m_sceneSetLayout);
    }

    m_meshes.init(m_device);
    createWorldMapTextures(terrain ? terrain->worldMap() : nullptr);
    createSurfaceTextures();
    createSkyTexture();
    m_matfx.init(m_device);
    m_prelight.init(m_device, terrain);
    m_terrain.init(m_device, std::move(terrain), settings, u32(m_frames.size()));
    m_post.init(m_device, m_passes, caps.hdrFormat, m_swapchain.format(), u32(m_frames.size()), m_pipelineCache);
    m_volClouds.init(m_device, m_passes, caps.hdrFormat, m_sceneSetLayout, m_pipelineCache);
    m_ui.init(m_device, m_post.outputRenderPass(), u32(m_frames.size()), m_pipelineCache);
    createGroundCache();

    createShadowMaps();
    createSceneTargets();
    createSwapchainFramebuffers();
    createPipelines();
    logShaderStats();
    savePipelineCache();
    return true;
}

namespace {
void uploadTexture(Device& device, Image& img, const void* data, VkDeviceSize bytes) {
    Buffer staging = createBuffer(device, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu, "MapStaging");
    std::memcpy(staging.mapped, data, size_t(bytes));
    device.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {img.extent.width, img.extent.height, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    destroyBuffer(device, staging);
}
} // namespace

void Renderer::createWorldMapTextures(const WorldMap* map) {
    const bool has = map && map->loaded();
    const u32 n = has ? map->resolution() : 1;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    m_mapColor = createImage(m_device, {VK_FORMAT_R8G8B8A8_UNORM, n, n, 1, 1, usage}, "MapColor");
    m_mapHeight = createImage(m_device, {VK_FORMAT_R16G16_UNORM, n, n, 1, 1, usage}, "MapHeight");
    m_mapSampler = createSampler(m_device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    if (has) {
        uploadTexture(m_device, m_mapColor, map->colorData().data(), VkDeviceSize(n) * n * 4);
        std::vector<u32> hw(size_t(n) * n);
        const auto& h = map->heightData();
        const auto& w = map->waterData();
        for (size_t i = 0; i < hw.size(); ++i) hw[i] = u32(h[i]) | (u32(w[i]) << 16);
        uploadTexture(m_device, m_mapHeight, hw.data(), VkDeviceSize(n) * n * 4);
        m_mapParams[0] = vec4(float(map->minX()), float(map->minZ()), float(1.0 / map->worldSize()), map->heightMin());
        m_mapParams[1] = vec4(map->heightMax() - map->heightMin(), 1.0f, 0.0f, 0.0f);
        m_lakes = map->lakes();
    } else {
        const u32 c = 0x0080A080u, hw = 0u;
        uploadTexture(m_device, m_mapColor, &c, 4);
        uploadTexture(m_device, m_mapHeight, &hw, 4);
        m_mapParams[0] = vec4(-1e6f, -1e6f, 1e-7f, -100.0f);
        m_mapParams[1] = vec4(1000.0f, 0.0f, 0.0f, 0.0f);
    }
}

// Carpeta de recursos locales que no se distribuyen (placeholders de prueba): HZ_PRIVADO o
// ../../privado desde la carpeta del ejecutable (build*/bin)
std::string Renderer::privateDir() {
    if (const char* d = std::getenv("HZ_PRIVADO")) return d;
    return "../../privado";
}

// Sube una textura leida de un KTX2 a una imagen nueva (todas las capas y mips)
static Image uploadTextureFile(Device& device, const TextureFile& t, bool arrayView, VkPipelineStageFlags dstStages, const char* debugName) {
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Image img = createImage(device, {t.format, t.width, t.height, t.layers, t.mips, usage, arrayView}, debugName);
    Buffer staging = createBuffer(device, t.data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::CpuToGpu, "TexStaging");
    std::memcpy(staging.mapped, t.data.data(), t.data.size());
    device.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, t.mips, t.layers);
        std::vector<VkBufferImageCopy> regions;
        for (u32 m = 0; m < t.mips; ++m) {
            VkBufferImageCopy r{};
            r.bufferOffset = t.mipOffset[m];
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, t.layers};
            r.imageExtent = {std::max(1u, t.width >> m), std::max(1u, t.height >> m), 1};
            regions.push_back(r);
        }
        vkCmdCopyBufferToImage(cmd, staging.buffer, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, u32(regions.size()), regions.data());
        imageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, dstStages, t.mips, t.layers);
    });
    destroyBuffer(device, staging);
    return img;
}

static const char* formatName(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: return "RGBA8";
    case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK: return "BC1";
    case VK_FORMAT_BC3_UNORM_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK: return "BC3";
    case VK_FORMAT_BC7_UNORM_BLOCK: case VK_FORMAT_BC7_SRGB_BLOCK: return "BC7";
    default: return "BC4/BC5";
    }
}

// Carga un array de texturas KTX2 (assets/textures/surfaces.ktx2, tools/bake_textures.py: sRGB con
// mipmaps). Sin archivo: array de 2 capas de 1x1 blancas (vista 2D_ARRAY valida); 'layers' = 1 en ese
// caso. Si existe 'extraPath' con el mismo tamano, mips y formato, sus capas se anaden al final
// ('baseLayers' = capas del archivo principal).
static Image loadTextureArray(Device& device, const std::string& path, const char* debugName, u32& layersOut, bool warnMissing,
                              const std::string& extraPath = {}, u32* baseLayers = nullptr) {
    TextureFile t;
    bool missing = false;
    if (loadKtx2(path, t, &missing)) {
        if (baseLayers) *baseLayers = t.layers;
        TextureFile ex;
        if (!extraPath.empty() && loadKtx2(extraPath, ex)) {
            const u32 n = ex.layers;
            if (t.appendLayers(ex)) HZ_INFO("%s: %u capas extra (%s)", debugName, n, extraPath.c_str());
            else HZ_WARN("%s: %s no coincide en tamano/mips/formato; se ignora", debugName, extraPath.c_str());
        }
        layersOut = t.layers;
        HZ_INFO("%s: %u capas de %ux%u (%u mips, %s, %.2f MB)", debugName, t.layers, t.width, t.height, t.mips, formatName(t.format),
                double(t.data.size()) / (1024.0 * 1024.0));
    } else {
        if (warnMissing && missing) HZ_WARN("Sin texturas (%s)", path.c_str());
        t = {};
        t.format = VK_FORMAT_R8G8B8A8_SRGB;
        t.width = t.height = 1;
        t.layers = 2;
        t.mips = 1;
        t.data.assign(8, 255);
        t.mipOffset = {0};
        t.layerBytes = {4};
        layersOut = 1;
    }
    return uploadTextureFile(device, t, true, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, debugName);
}

void Renderer::createSurfaceTextures() {
    const std::string extra = privateDir() + "/textures/";
    u32 base = 0, hiBase = 0;
    // Sustituto local del array (placeholders de prueba que no se distribuyen): privado/textures/surfaces.ktx2,
    // mismo orden de capas que el de assets
    std::string surfacePath = m_settings->surfaceTextures;
    if (std::ifstream(extra + "surfaces.ktx2").good()) {
        surfacePath = extra + "surfaces.ktx2";
        HZ_INFO("SurfaceTextures: array privado (%s)", surfacePath.c_str());
    }
    m_surfaceTex = loadTextureArray(m_device, surfacePath, "SurfaceTextures", m_surfaceLayers, true,
                                    extra + "surfaces_extra.ktx2", &base);
    if (m_surfaceLayers <= 1) HZ_WARN("Sin texturas de superficie: se usa solo color de vertice");
    m_surfaceSampler = createSampler(m_device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, m_settings->textureAnisotropy);
    // Tarjetas de alta resolucion (las ultimas capas del array principal, a mas resolucion):
    // assets/textures/cards_hi.ktx2, tools/bake_textures.py. Sin archivo, el shader usa el principal.
    u32 hiLayers = 1;
    m_cardTex = loadTextureArray(m_device, m_settings->cardTextures, "CardTexturesHi", hiLayers, false, extra + "cards_hi_extra.ktx2",
                                 &hiBase);
    // las extra solo valen si estan en los dos arrays (cardSample: las ultimas capas del principal)
    if (m_surfaceLayers > base && hiLayers > hiBase && m_surfaceLayers - base == hiLayers - hiBase) {
        m_extraLayerBase = base;
        m_extraLayerCount = m_surfaceLayers - base;
    }
    // mascara de suelo: 1x1 vacia hasta que un paraje ponga la suya (setGroundMask)
    m_groundMask = createImage(m_device, {VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT},
                               "GroundMask");
    const u32 zero = 0;
    uploadTexture(m_device, m_groundMask, &zero, 4);
    // Ruido de valor precalculado (common.slang, tnoise2/vnoise3): rejilla de 256x256 valores al azar
    // en r y, en g, la misma rejilla desplazada (37, 17) = la "capa z + 1" del ruido 3D. Un
    // textureGather lee las 4 esquinas de una celda de una vez: el ruido sale con la misma
    // interpolacion que el calculado (smoothstep), pero con 1 lectura en vez de 4-8 hashes.
    {
        constexpr u32 N = 256;
        std::vector<u8> r(N * N), rg(N * N * 2);
        u32 st = 0x9E3779B9u;
        for (u8& v : r) {
            st ^= st << 13; st ^= st >> 17; st ^= st << 5;
            v = u8(st >> 24);
        }
        for (u32 y = 0; y < N; ++y)
            for (u32 x = 0; x < N; ++x) {
                rg[(y * N + x) * 2 + 0] = r[y * N + x];
                rg[(y * N + x) * 2 + 1] = r[((y + 17) & (N - 1)) * N + ((x + 37) & (N - 1))];
            }
        m_noiseTex = createImage(m_device, {VK_FORMAT_R8G8_UNORM, N, N, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT},
                                 "ValueNoise");
        uploadTexture(m_device, m_noiseTex, rg.data(), rg.size());
        m_noiseSampler = createSampler(m_device, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_REPEAT);
    }
}

void Renderer::setGroundMask(double minX, double minZ, float texel, u32 w, u32 h, const std::vector<u32>& rgba) {
    if (w == 0 || h == 0 || rgba.size() < size_t(w) * h) return;
    vkDeviceWaitIdle(m_device.handle());
    destroyImage(m_device, m_groundMask);
    m_groundMask = createImage(m_device, {VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT},
                               "GroundMask");
    uploadTexture(m_device, m_groundMask, rgba.data(), VkDeviceSize(w) * h * 4);
    m_groundMaskParams = vec4(float(minX), float(minZ), 1.0f / (float(w) * texel), 1.0f / (float(h) * texel));
    for (FrameData& f : m_frames) {
        DescriptorWriter().image(12, m_groundMask.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL).update(m_device, f.set);
        DescriptorWriter().image(12, m_groundMask.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL).update(m_device, f.reflSet);
    }
}

// Atlas de nubes (assets/textures/clouds.ktx2, tools/bake_sky.py): 8 nubes recortadas de una foto,
// RGBA8 lineal con mips. r = densidad, g = luz. Sin archivo: cielo sin nubes (todo a 0).
void Renderer::createSkyTexture() {
    TextureFile t;
    bool missing = false;
    if (!loadKtx2(m_settings->skyTexture, t, &missing) || t.layers != 1) {
        HZ_WARN("Sin capa de nubes (%s): cielo despejado", m_settings->skyTexture.c_str());
        t = {};
        t.format = VK_FORMAT_R8G8B8A8_UNORM;
        t.width = t.height = t.layers = t.mips = 1;
        t.data = {0, 0, 0, 255};
        t.mipOffset = {0};
        t.layerBytes = {4};
    }
    m_skyTex = uploadTextureFile(m_device, t, false, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, "SkyClouds");
    m_skySampler = createSampler(m_device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    HZ_INFO("Capa de nubes: %ux%u (%u mips)", t.width, t.height, t.mips);
}

void Renderer::savePipelineCache() {
    size_t size = 0;
    vkGetPipelineCacheData(m_device.handle(), m_pipelineCache, &size, nullptr);
    std::vector<char> data(size);
    vkGetPipelineCacheData(m_device.handle(), m_pipelineCache, &size, data.data());
    std::ofstream f(kPipelineCacheFile, std::ios::binary);
    f.write(data.data(), std::streamsize(size));
}

// ---------------------------------------------------------------------------
void Renderer::createShadowMaps() {
    const RenderSettings& s = *m_settings;
    m_shadowRes = s.shadows && s.shadowMaps ? s.shadowResolution : 16;  // 16 = placeholder minimo
    m_shadowLayers = 4;  // siempre 4 capas: cambiar el numero de cascadas no reasigna memoria
    m_shadowMap = createImage(m_device,
                              {m_device.caps().depthFormat, u32(m_shadowRes), u32(m_shadowRes), u32(m_shadowLayers), 1,
                               VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, true},
                              "ShadowMap");
    for (int i = 0; i < m_shadowLayers; ++i) {
        VkImageView v = createImageView(m_device, m_shadowMap, u32(i), 1, 0, 1);
        m_shadowViews.push_back(v);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = m_shadowPass;
        fi.attachmentCount = 1;
        fi.pAttachments = &v;
        fi.width = fi.height = u32(m_shadowRes);
        fi.layers = 1;
        VkFramebuffer fb;
        VK_CHECK(vkCreateFramebuffer(m_device.handle(), &fi, nullptr, &fb));
        m_shadowFbs.push_back(fb);
    }
    m_device.immediateSubmit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, m_shadowMap.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, 0, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    for (FrameData& f : m_frames) {
        DescriptorWriter()
            .buffer(0, f.ubo.buffer, 0, sizeof(FrameUniforms), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
            .image(1, m_shadowMap.view, m_shadowSampler, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL)
            .buffer(2, f.nodes.buffer, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .buffer(3, f.instances.buffer, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .image(4, m_mapColor.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(5, m_mapHeight.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(6, m_surfaceTex.view, m_surfaceSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(7, m_skyTex.view, m_skySampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(8, m_prelight.texture().view, m_prelight.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .buffer(9, m_matfx.table(), 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .image(10, m_matfx.envTexture().view, m_matfx.envSampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(11, m_cardTex.view, m_surfaceSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(12, m_groundMask.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(13, m_noiseTex.view, m_noiseSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .buffer(15, f.water.buffer, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .image(18, m_groundCache.texture().view, m_groundCache.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .update(m_device, f.set);
        // la pasada del reflejo: lo mismo con su propio FrameUBO; en el hueco del reflejo, el ruido (no se lee)
        DescriptorWriter()
            .buffer(0, f.reflUbo.buffer, 0, sizeof(FrameUniforms), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
            .image(1, m_shadowMap.view, m_shadowSampler, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL)
            .buffer(2, f.nodes.buffer, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .buffer(3, f.instances.buffer, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .image(4, m_mapColor.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(5, m_mapHeight.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(6, m_surfaceTex.view, m_surfaceSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(7, m_skyTex.view, m_skySampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(8, m_prelight.texture().view, m_prelight.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .buffer(9, m_matfx.table(), 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .image(10, m_matfx.envTexture().view, m_matfx.envSampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(11, m_cardTex.view, m_surfaceSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(12, m_groundMask.view, m_mapSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(13, m_noiseTex.view, m_noiseSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(14, m_noiseTex.view, m_noiseSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .buffer(15, f.water.buffer, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
            .image(16, m_noiseTex.view, m_noiseSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(17, m_noiseTex.view, m_noiseSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(18, m_groundCache.texture().view, m_groundCache.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .update(m_device, f.reflSet);
    }
    writeReflectionDescriptors();
}

// bindings 14, 16 y 17 del conjunto de la escena: reflejo y escena sin agua (se rehacen con la resolucion)
void Renderer::writeReflectionDescriptors() {
    if (!m_reflColor.view) return;
    for (FrameData& f : m_frames)
        DescriptorWriter()
            .image(14, m_reflColor.view, m_reflSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(16, m_refrColor.view, m_reflSampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
            .image(17, m_refrDepth.view, m_noiseSampler, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL)
            .update(m_device, f.set);
}

void Renderer::destroyShadowMaps() {
    for (auto fb : m_shadowFbs) vkDestroyFramebuffer(m_device.handle(), fb, nullptr);
    for (auto v : m_shadowViews) vkDestroyImageView(m_device.handle(), v, nullptr);
    m_shadowFbs.clear();
    m_shadowViews.clear();
    destroyImage(m_device, m_shadowMap);
}

void Renderer::createSceneTargets() {
    VkExtent2D out = m_swapchain.extent();
    float scale = std::clamp(m_settings->renderScale, 0.25f, 2.0f);
    // Resolucion interna fija (p.ej. 448 lineas estilo consola), independiente de la ventana
    if (m_settings->fixedInternalHeight > 0 && out.height > 0)
        scale = std::min(1.0f, float(m_settings->fixedInternalHeight) / float(out.height));
    m_internalW = std::max(1u, u32(float(out.width) * scale));
    m_internalH = std::max(1u, u32(float(out.height) * scale));
    const DeviceCaps& caps = m_device.caps();
    m_hdr = createImage(m_device,
                        {caps.hdrFormat, m_internalW, m_internalH, 1, 1,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT},
                        "SceneHDR");
    m_depth = createImage(
        m_device,
        {caps.depthFormat, m_internalW, m_internalH, 1, 1,
         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT},
        "SceneDepth");
    VkImageView atts[2] = {m_hdr.view, m_depth.view};
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = m_scenePass;
    fi.attachmentCount = 2;
    fi.pAttachments = atts;
    fi.width = m_internalW;
    fi.height = m_internalH;
    fi.layers = 1;
    VK_CHECK(vkCreateFramebuffer(m_device.handle(), &fi, nullptr, &m_sceneFb));
    {   // reflejo del agua: mismos formatos que la escena (mismo render pass y pipelines), menos resolucion
        const float rs = std::clamp(m_settings->waterReflectionScale, 0.125f, 1.0f);
        m_reflW = std::max(1u, u32(float(m_internalW) * rs));
        m_reflH = std::max(1u, u32(float(m_internalH) * rs));
        m_reflColor = createImage(m_device, {caps.hdrFormat, m_reflW, m_reflH, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT},
                                  "WaterReflection");
        m_reflDepth = createImage(m_device, {caps.depthFormat, m_reflW, m_reflH, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT},
                                  "WaterReflectionDepth");
        VkImageView ra[2] = {m_reflColor.view, m_reflDepth.view};
        fi.pAttachments = ra;
        fi.width = m_reflW;
        fi.height = m_reflH;
        VK_CHECK(vkCreateFramebuffer(m_device.handle(), &fi, nullptr, &m_reflFb));
        // escena sin agua a media resolucion, como la copia del framebuffer de ICO (256 de 512)
        m_refrW = std::max(1u, m_internalW / 2), m_refrH = std::max(1u, m_internalH / 2);
        m_refrColor = createImage(m_device, {caps.hdrFormat, m_refrW, m_refrH, 1, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT},
                                  "WaterRefraction");
        m_refrDepth = createImage(m_device, {caps.depthFormat, m_internalW, m_internalH, 1, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT},
                                  "WaterRefractionDepth");
        // hasta la primera pasada de reflejo la imagen ya esta en el layout que lee el agua
        m_device.immediateSubmit([&](VkCommandBuffer cmd) {
            imageBarrier(cmd, m_reflColor.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                         VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            imageBarrier(cmd, m_refrColor.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                         VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        });
        if (!m_reflSampler) m_reflSampler = createSampler(m_device, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
        writeReflectionDescriptors();
    }
    m_post.resize(m_internalW, m_internalH, out.width, out.height, m_hdr.view, m_depth.view);
    m_volHdrView = m_hdr.view;
    m_volDepthView = m_depth.view;
    m_volClouds.resize(m_internalW, m_internalH, m_settings->volClouds.halfResolution ? 2 : 4, m_hdr.view, m_depth.view);
    if (m_reflColor.view) m_volClouds.resizeReflection(m_reflW, m_reflH, m_reflColor.view, m_reflDepth.view);
    m_stats.internalWidth = m_internalW;
    m_stats.internalHeight = m_internalH;
}

void Renderer::destroySceneTargets() {
    if (m_sceneFb) vkDestroyFramebuffer(m_device.handle(), m_sceneFb, nullptr);
    m_sceneFb = VK_NULL_HANDLE;
    if (m_reflFb) vkDestroyFramebuffer(m_device.handle(), m_reflFb, nullptr);
    m_reflFb = VK_NULL_HANDLE;
    destroyImage(m_device, m_reflColor);
    destroyImage(m_device, m_reflDepth);
    destroyImage(m_device, m_refrColor);
    destroyImage(m_device, m_refrDepth);
    m_volClouds.destroyTargets();
    destroyImage(m_device, m_hdr);
    destroyImage(m_device, m_depth);
}

void Renderer::createSwapchainFramebuffers() {
    VkExtent2D e = m_swapchain.extent();
    m_swapchainFbs.resize(m_swapchain.imageCount());
    for (u32 i = 0; i < m_swapchain.imageCount(); ++i) {
        VkImageView v = m_swapchain.view(i);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = m_post.outputRenderPass();
        fi.attachmentCount = 1;
        fi.pAttachments = &v;
        fi.width = e.width;
        fi.height = e.height;
        fi.layers = 1;
        VK_CHECK(vkCreateFramebuffer(m_device.handle(), &fi, nullptr, &m_swapchainFbs[i]));
    }
}

void Renderer::destroySwapchainFramebuffers() {
    for (auto fb : m_swapchainFbs) vkDestroyFramebuffer(m_device.handle(), fb, nullptr);
    m_swapchainFbs.clear();
}

void Renderer::recreateSwapchain() {
    if (m_window->width() == 0 || m_window->height() == 0) return;
    vkDeviceWaitIdle(m_device.handle());
    destroySwapchainFramebuffers();
    destroySceneTargets();
    m_presentMode = m_settings->vsync ? PresentMode::VSync : PresentMode::Mailbox;
    m_swapchain.create(m_device, m_window->width(), m_window->height(), m_presentMode);
    createSceneTargets();
    createSwapchainFramebuffers();
    m_swapchainDirty = false;
}

// Cache del suelo de biomas (GroundCache.h): el texel del nivel 0 es la mitad del de las texturas de
// superficie (baldosa de 5 m): de cerca las texturas se ven ampliadas y con 2 texeles de cache por texel
// la mezcla estocastica no se emborrona. Los niveles llegan a la distancia de vision (la niebla cierra antes).
void Renderer::createGroundCache() {
    const u32 res = std::bit_floor(u32(std::max(256, m_settings->groundCacheRes)));
    const float texel0 = 5.0f / float(2u * std::max(1u, m_surfaceTex.extent.width));
    m_groundCache.init(m_device, m_passes, m_sceneSetLayout, res, texel0, m_settings->viewDistance, m_settings->textureAnisotropy);
}

void Renderer::applySettings() {
    vkDeviceWaitIdle(m_device.handle());
    if (m_settings->viewDistance > m_groundCache.reach()) {  // mas niveles
        m_groundCache.shutdown();
        createGroundCache();
        m_groundCache.createPipeline(m_pipelineCache);
        for (FrameData& f : m_frames)
            for (VkDescriptorSet set : {f.set, f.reflSet})
                DescriptorWriter()
                    .image(18, m_groundCache.texture().view, m_groundCache.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                    .update(m_device, set);
    }
    int wantRes = m_settings->shadows && m_settings->shadowMaps ? m_settings->shadowResolution : 16;
    if (wantRes != m_shadowRes) {
        destroyShadowMaps();
        createShadowMaps();
    }
    m_swapchainDirty = true;  // recrea swapchain (vsync) y objetivos (escala de render)
}

// ---------------------------------------------------------------------------
void Renderer::createPipelines() {
    auto sh = [&](const char* name) { return loadShaderModule(m_device, std::string("shaders/") + name); };
    VkShaderModule terrainVs = sh("terrain.vert.spv"), terrainFs = sh("terrain.frag.spv");
    VkShaderModule terrainShadowVs = sh("terrain_shadow.vert.spv");
    VkShaderModule meshVs = sh("mesh.vert.spv"), meshFs = sh("mesh.frag.spv"), meshShadowVs = sh("mesh_shadow.vert.spv");
    VkShaderModule meshShadowFs = sh("mesh_shadow.frag.spv");  // alpha test de las tarjetas en la sombra
    VkShaderModule fullVs = sh("fullscreen.vert.spv"), skyFs = sh("sky.frag.spv");
    VkShaderModule waterVs = sh("water.vert.spv"), waterFs = sh("water.frag.spv");
    VkShaderModule cloudVs = sh("clouds.vert.spv"), cloudFs = sh("clouds.frag.spv");

    GraphicsPipelineDesc t;
    t.layout = m_sceneLayout;
    t.renderPass = m_scenePass;
    t.bindings = {{0, sizeof(TerrainVertex), VK_VERTEX_INPUT_RATE_VERTEX}};
    t.attributes = {{0, 0, VK_FORMAT_R16G16_UINT, 0},
                    {1, 0, VK_FORMAT_R32_SFLOAT, 4},
                    {2, 0, VK_FORMAT_R16G16_SNORM, 8},
                    {3, 0, VK_FORMAT_R8G8B8A8_UNORM, 12}};
    t.vertex = terrainVs;
    t.fragment = terrainFs;
    m_terrainPipe = createGraphicsPipeline(m_device, t, m_pipelineCache);
    {
        GraphicsPipelineDesc w = t;
        w.polygon = VK_POLYGON_MODE_LINE;
        w.cull = VK_CULL_MODE_NONE;
        m_terrainWire = createGraphicsPipeline(m_device, w, m_pipelineCache);
    }

    GraphicsPipelineDesc shadow = t;
    shadow.vertex = terrainShadowVs;
    shadow.fragment = VK_NULL_HANDLE;
    shadow.renderPass = m_shadowPass;
    shadow.hasColor = false;
    shadow.cull = VK_CULL_MODE_NONE;
    shadow.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
    shadow.depthClamp = true;  // "pancaking": casters fuera del rango no se recortan
    shadow.depthBias = true;
    m_terrainShadow = createGraphicsPipeline(m_device, shadow, m_pipelineCache);

    GraphicsPipelineDesc m = t;
    m.bindings = {{0, sizeof(MeshVertex), VK_VERTEX_INPUT_RATE_VERTEX}};
    m.attributes = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12}, {2, 0, VK_FORMAT_R8G8B8A8_UNORM, 24},
                    {3, 0, VK_FORMAT_R32_UINT, 28}, {4, 0, VK_FORMAT_R16G16_UNORM, 32}, {5, 0, VK_FORMAT_R32_UINT, 36}};
    m.vertex = meshVs;
    m.fragment = meshFs;
    m_meshPipe = createGraphicsPipeline(m_device, m, m_pipelineCache);
    {
        VkShaderModule ts = sh("terrain_solid.frag.spv"), ms = sh("mesh_solid.frag.spv"), tf = sh("terrain_far.frag.spv");
        GraphicsPipelineDesc d = t;
        d.fragment = ts;
        m_terrainSolidPipe = createGraphicsPipeline(m_device, d, m_pipelineCache);
        d.fragment = tf;
        m_terrainFarPipe = createGraphicsPipeline(m_device, d, m_pipelineCache);
        d = m;
        d.fragment = ms;
        m_meshSolidPipe = createGraphicsPipeline(m_device, d, m_pipelineCache);
        for (auto x : {ts, ms, tf}) vkDestroyShaderModule(m_device.handle(), x, nullptr);
    }
    // Bordes suaves del follaje: solo la franja del borde de las tarjetas, mezclada sobre lo ya dibujado
    // (sin escribir profundidad; el nucleo opaco ya la escribio en la pasada normal)
    auto edgeDesc = [&](GraphicsPipelineDesc d, VkShaderModule fs) {
        d.fragment = fs;
        d.blend = BlendMode::Alpha;
        d.depthWrite = false;
        return d;
    };
    {
        VkShaderModule edgeFs = sh("mesh_edge.frag.spv");
        m_meshEdgePipe = createGraphicsPipeline(m_device, edgeDesc(m, edgeFs), m_pipelineCache);
        vkDestroyShaderModule(m_device.handle(), edgeFs, nullptr);
    }
    GraphicsPipelineDesc ms = shadow;
    ms.bindings = m.bindings;
    ms.attributes = m.attributes;
    ms.vertex = meshShadowVs;
    ms.fragment = meshShadowFs;
    m_meshShadow = createGraphicsPipeline(m_device, ms, m_pipelineCache);

    // Variante "per-vertex emulado" (per-pixel que reproduce Gouraud): baricentricas en el fragment
    // shader (VK_KHR_fragment_shader_barycentric, obligatoria), que lee los 3 vertices del triangulo.
    {
        VkShaderModule terrainEmulFs = sh("terrain_emul.frag.spv"), meshEmulFs = sh("mesh_emul.frag.spv");
        GraphicsPipelineDesc te = t;
        te.fragment = terrainEmulFs;
        m_terrainEmulPipe = createGraphicsPipeline(m_device, te, m_pipelineCache);
        GraphicsPipelineDesc me = m;
        me.fragment = meshEmulFs;
        m_meshEmulPipe = createGraphicsPipeline(m_device, me, m_pipelineCache);
        VkShaderModule edgeFs = sh("mesh_emul_edge.frag.spv");
        m_meshEmulEdgePipe = createGraphicsPipeline(m_device, edgeDesc(me, edgeFs), m_pipelineCache);
        VkShaderModule tsFs = sh("terrain_emul_solid.frag.spv"), msFs = sh("mesh_emul_solid.frag.spv"), tfFs = sh("terrain_emul_far.frag.spv");
        te.fragment = tsFs;
        m_terrainEmulSolidPipe = createGraphicsPipeline(m_device, te, m_pipelineCache);
        te.fragment = tfFs;
        m_terrainEmulFarPipe = createGraphicsPipeline(m_device, te, m_pipelineCache);
        me.fragment = msFs;
        m_meshEmulSolidPipe = createGraphicsPipeline(m_device, me, m_pipelineCache);
        for (auto x : {terrainEmulFs, meshEmulFs, edgeFs, tsFs, msFs, tfFs}) vkDestroyShaderModule(m_device.handle(), x, nullptr);
    }

    GraphicsPipelineDesc sky;
    sky.layout = m_sceneLayout;
    sky.renderPass = m_scenePass;
    sky.vertex = fullVs;
    sky.fragment = skyFs;
    sky.cull = VK_CULL_MODE_NONE;
    sky.depthWrite = false;
    sky.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;  // solo donde no hay geometria (depth = 0)
    m_skyPipe = createGraphicsPipeline(m_device, sky, m_pipelineCache);

    // nubes: sprites aparte del cielo, mezclados por encima de el en el plano lejano
    GraphicsPipelineDesc clouds = sky;
    clouds.vertex = cloudVs;
    clouds.fragment = cloudFs;
    clouds.blend = BlendMode::Alpha;
    m_cloudPipe = createGraphicsPipeline(m_device, clouds, m_pipelineCache);

    GraphicsPipelineDesc water = sky;
    water.vertex = waterVs;
    water.fragment = waterFs;
    water.blend = BlendMode::Premultiplied;  // el agua ya trae el fondo dentro (copia de la escena); el alfa solo funde bordes
    water.depthWrite = true;
    // sin recorte por el plano cercano (0,1 m): con la camara a milimetros de la superficie, el agua de delante caia
    // entera dentro de ese plano y por el hueco se veia el cielo desde abajo o el fondo seco desde arriba. Con el
    // recorte apagado, lo que queda mas cerca se pega a la profundidad mas cercana y tapa lo demas, como debe
    water.depthClamp = true;
    m_waterPipe = createGraphicsPipeline(m_device, water, m_pipelineCache);
    {   // estelas, coronas y gotas sobre el agua: sprites que suman
        VkShaderModule fv = sh("water_fx.vert.spv"), ff = sh("water_fx.frag.spv");
        GraphicsPipelineDesc fx = water;
        fx.vertex = fv;
        fx.fragment = ff;
        fx.depthWrite = false;
        m_waterFxPipe = createGraphicsPipeline(m_device, fx, m_pipelineCache);
        for (auto x : {fv, ff}) vkDestroyShaderModule(m_device.handle(), x, nullptr);
    }

    for (auto s : {terrainVs, terrainFs, terrainShadowVs, meshVs, meshFs, meshShadowVs, meshShadowFs, fullVs, skyFs, waterVs, waterFs,
                   cloudVs, cloudFs})
        vkDestroyShaderModule(m_device.handle(), s, nullptr);
    m_groundCache.createPipeline(m_pipelineCache);
}

// HZ_SHADER_STATS=1 en GPUs AMD: registros, memoria de intercambio y ocupacion de los shaders de
// fragmento de la escena (para saber si un shader esta limitado por registros)
void Renderer::logShaderStats() {
    if (!m_device.caps().shaderInfoAMD || !vkGetShaderInfoAMD) return;
    const std::pair<const char*, VkPipeline> list[] = {
        {"terreno", m_terrainPipe},           {"terreno emul", m_terrainEmulPipe},   {"terreno solido", m_terrainSolidPipe},
        {"terreno emul solido", m_terrainEmulSolidPipe}, {"terreno lejano", m_terrainEmulFarPipe}, {"mallas", m_meshPipe},      {"mallas emul", m_meshEmulPipe},
        {"mallas emul solidas", m_meshEmulSolidPipe},    {"agua", m_waterPipe},       {"cielo", m_skyPipe}};
    for (const auto& [name, p] : list) {
        if (!p) continue;
        for (VkShaderStageFlagBits st : {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT}) {
            VkShaderStatisticsInfoAMD info{};
            size_t size = sizeof(info);
            if (vkGetShaderInfoAMD(m_device.handle(), p, st, VK_SHADER_INFO_TYPE_STATISTICS_AMD, &size, &info) != VK_SUCCESS) continue;
            HZ_INFO("Shader %-20s %s: VGPR %u/%u SGPR %u/%u LDS %zu scratch %zu", name, st == VK_SHADER_STAGE_VERTEX_BIT ? "vert" : "frag",
                    info.resourceUsage.numUsedVgprs, info.numAvailableVgprs, info.resourceUsage.numUsedSgprs, info.numAvailableSgprs,
                    info.resourceUsage.ldsUsageSizeInBytes, info.resourceUsage.scratchMemUsageInBytes);
        }
    }
}

void Renderer::destroyPipelines() {
    for (VkPipeline p : {m_terrainPipe, m_terrainEmulPipe, m_terrainWire, m_terrainShadow, m_meshPipe, m_meshEmulPipe, m_meshShadow,
                         m_skyPipe, m_cloudPipe, m_waterPipe, m_waterFxPipe, m_meshEdgePipe, m_meshEmulEdgePipe, m_terrainSolidPipe,
                         m_terrainEmulSolidPipe, m_meshSolidPipe, m_meshEmulSolidPipe, m_terrainFarPipe, m_terrainEmulFarPipe})
        if (p) vkDestroyPipeline(m_device.handle(), p, nullptr);
    m_groundCache.destroyPipeline();
}

// ---------------------------------------------------------------------------
void Renderer::drawMesh(MeshId mesh, const dvec3& position, const quat& rotation, const vec3& scale, const vec4& color,
                        const vec3& emissive) {
    if (m_queued.size() < m_maxInstances) m_queued.push_back({mesh, position, rotation, scale, color, emissive});
}

void Renderer::drawSkinned(MeshId mesh, const dvec3& origin, const mat4* bones, u32 boneCount, const vec4& color,
                           const vec3& emissive) {
    if (m_queued.size() >= m_maxInstances || !bones || boneCount == 0 || boneCount > kMaxSkinBones) return;
    QueuedMesh q{mesh, origin, quat(1, 0, 0, 0), vec3(1.0f), color, emissive};
    q.skinFirst = i32(m_skinBones.size());
    q.skinCount = boneCount;
    m_skinBones.insert(m_skinBones.end(), bones, bones + boneCount);
    m_queued.push_back(q);
}

void Renderer::drawInstances(MeshId mesh, const dvec3& origin, const InstanceData* data, u32 count, bool castShadows) {
    if (count > 0 && data) m_bulk.push_back({mesh, origin, data, count, castShadows, 0});
}

void Renderer::beginMeshBatch() {
    vkDeviceWaitIdle(m_device.handle());
    m_meshes.deferUpload(true);
}

void Renderer::endMeshBatch() {
    vkDeviceWaitIdle(m_device.handle());
    m_meshes.deferUpload(false);
}

MeshId Renderer::registerMesh(const MeshData& src, const std::string& name) {
    vkDeviceWaitIdle(m_device.handle());  // la libreria se re-sube: nada puede estar usandola
    MeshData baked;
    if (m_bakeOcclusion) {
        baked = src;
        bakeVertexOcclusion(baked);
    }
    const MeshData& data = m_bakeOcclusion ? baked : src;
    if (std::getenv("HZ_MESH_STATS")) HZ_INFO("Malla %-22s %6zu triangulos", name.c_str(), data.indices.size() / 3);
    if (const char* dir = std::getenv("HZ_MESH_DUMP")) {  // volcado binario para previsualizar fuera del juego
        if (FILE* f = std::fopen((std::string(dir) + "/" + name + ".hzmesh").c_str(), "wb")) {
            const u32 nv = u32(data.vertices.size()), ni = u32(data.indices.size());
            std::fwrite(&nv, 4, 1, f);
            std::fwrite(&ni, 4, 1, f);
            std::fwrite(data.vertices.data(), sizeof(MeshVertex), nv, f);
            std::fwrite(data.indices.data(), 4, ni, f);
            std::fclose(f);
        }
    }
    return m_meshes.add(data, name);
}

void Renderer::drawCapsule(const dvec3& a, const dvec3& b, float radius, const vec4& color, const vec3& emissive) {
    dvec3 mid = (a + b) * 0.5;
    vec3 axis = vec3(b - a);
    float len = glm::length(axis);
    quat rot = len > 1e-5f ? glm::rotation(vec3(0, 1, 0), axis / len) : quat(1, 0, 0, 0);
    drawMesh(MeshId::Cylinder, mid, rot, vec3(radius, len * 0.5f, radius), color, emissive);
    drawMesh(MeshId::Sphere, a, rot, vec3(radius), color, emissive);
    drawMesh(MeshId::Sphere, b, rot, vec3(radius), color, emissive);
}

// ---------------------------------------------------------------------------
// Agua que se refleja este fotograma: la masa de agua mas cercana por debajo de la camara (lago, agua de un
// paraje) y, si no hay ninguna cerca, el mar. Solo hay un plano: el agua a otro nivel usa el cielo.
static constexpr float kReflectZoom = 0.8f;  // ICO_REFLECT_ZOOM en shaders/water.slang
static constexpr float kUnderwaterDensity = 0.14f;  // 1/m: bajo el agua se ve ~7 m claro y casi nada a 20 m
void Renderer::chooseReflectionPlane(const dvec3& cam) {
    m_reflOn = false;
    if (!m_settings->water || !m_settings->waterReflections) return;
    const vec2 c(float(cam.x), float(cam.z));
    const float camY = float(cam.y);
    float best = 1e30f;
    auto consider = [&](float level, const vec2& mn, const vec2& mx, float reach) {
        // por debajo del agua no hay reflejo que ver. Pero solo por debajo: la camara de tercera persona baja hasta
        // rozar el agua al mirar hacia arriba, y antes (con 0,2 m de margen) el agua del lado se descartaba, se tomaba
        // el mar (a otra altura) y el agua solo enseñaba el cielo
        if (level > camY - 0.02f) return;
        const float d = glm::length(glm::clamp(c, mn, mx) - c) + std::max(camY - level, 0.0f) * 0.25f;
        if (d < reach && d < best) {
            best = d;
            m_reflPlane = level;
            m_reflOn = true;
        }
    };
    // el agua que el jugador tiene al lado manda: es la que se mira de cerca
    if (const vec4* ws = static_cast<const vec4*>(m_waterData); ws && ws[0].w > 0.5f && ws[3].y > -999.0f) {
        const vec2 wc(ws[3].z, ws[3].w);
        consider(ws[3].y, wc, wc, 40.0f);
        if (m_reflOn) return;
    }
    for (const WaterBody& w : m_extraWaters) consider(w.level, w.min, w.max, 350.0f);
    for (const LakeInfo& l : m_lakes) consider(l.level, l.min, l.max, 600.0f);
    if (!m_reflOn) consider(m_terrain.generator().params().seaLevel, c, c, 1500.0f);
}

void Renderer::updateFrameData(FrameData& f, const Camera& camIn, const SkyState& sky, float time, FrameUniforms& u, u32& viewCount,
                               std::vector<Frustum>& frusta, std::vector<u32>& drawCounts) {
    const RenderSettings& s = *m_settings;
    Camera cam = camIn;
    cam.aspect = float(m_internalW) / float(m_internalH);
    const mat4 view = cam.viewRotation();
    const mat4 proj = cam.projection();
    const mat4 vp = proj * view;
    u.viewProj = vp;
    u.view = view;
    u.proj = proj;
    u.invViewProj = glm::inverse(vp);
    {   // Trails: matriz que lleva un pixel (NDC + profundidad) a su sitio en el frame anterior. Las
        // matrices son relativas a la camara de cada frame: se pasa por el desplazamiento de la camara
        // en doble precision. Un salto grande (teletransporte, cambio de vista) reinicia la estela.
        const dvec3 move = cam.position - m_prevCamPos;
        m_postReprojectValid = m_prevVpValid && glm::length(move) < 50.0;
        const glm::dmat4 r = glm::dmat4(m_prevViewProj) * glm::translate(glm::dmat4(1.0), move) * glm::inverse(glm::dmat4(vp));
        m_postReproject = mat4(r);
        m_prevViewProj = vp;
        m_prevCamPos = cam.position;
        m_prevVpValid = true;
    }
    frusta.clear();
    frusta.push_back(Frustum::fromMatrix(vp, true));

    // --- Sombras en cascada: esferas envolventes estables + ajuste a texel en espacio de mundo
    const bool shadows = s.shadows && sky.lightColor.x + sky.lightColor.y + sky.lightColor.z > 0.002f;
    const int cascades = shadows && s.shadowMaps ? std::clamp(s.shadowCascades, 1, 4) : 0;
    float splits[4] = {1e9f, 1e9f, 1e9f, 1e9f};
    const vec3 L = glm::normalize(sky.lightDir);
    if (cascades > 0) {
        const float n = 1.0f, fz = s.shadowDistance, lambda = 0.8f;
        float prev = cam.nearPlane;
        const float tanY = std::tan(cam.fovY * 0.5f), tanX = tanY * cam.aspect;
        const vec3 fwd = cam.forward(), right = cam.right(), up = cam.up();
        const vec3 lightUp = std::abs(L.y) > 0.99f ? vec3(0, 0, 1) : vec3(0, 1, 0);
        const mat4 lightRot = glm::lookAt(vec3(0.0f), -L, lightUp);
        const glm::dmat3 R = glm::dmat3(mat3(lightRot));
        for (int c = 0; c < cascades; ++c) {
            float t = float(c + 1) / float(cascades);
            float split = lambda * n * std::pow(fz / n, t) + (1.0f - lambda) * (n + (fz - n) * t);
            splits[c] = split;
            vec3 corners[8];
            int k = 0;
            for (float d : {prev, split})
                for (int sy = -1; sy <= 1; sy += 2)
                    for (int sx = -1; sx <= 1; sx += 2)
                        corners[k++] = fwd * d + right * (d * tanX * float(sx)) + up * (d * tanY * float(sy));
            vec3 center(0.0f);
            for (auto& p : corners) center += p * 0.125f;
            float radius = 0.0f;
            for (auto& p : corners) radius = std::max(radius, glm::length(p - center));
            radius = std::ceil(radius * 16.0f) / 16.0f;
            double texel = 2.0 * double(radius) / double(m_shadowRes);
            glm::dvec3 ls = R * (cam.position + glm::dvec3(center));
            ls.x = std::floor(ls.x / texel) * texel;
            ls.y = std::floor(ls.y / texel) * texel;
            vec3 centerRel = vec3(ls - R * cam.position);
            mat4 lightView = glm::translate(mat4(1.0f), -centerRel) * lightRot;
            const float extra = 2500.0f;  // casters altos (montanas) entre la luz y la cascada
            mat4 lightProj = glm::orthoRH_ZO(-radius, radius, -radius, radius, -(radius + extra), radius);
            m_shadowViewProj[c] = lightProj * lightView;
            u.shadowMatrix[c] = m_shadowViewProj[c];
            frusta.push_back(Frustum::fromMatrix(m_shadowViewProj[c], false));
            prev = split;
        }
    }
    viewCount = u32(frusta.size());
    // reflejo del agua: la escena reflejada en el plano y = h. En coordenadas relativas a la camara
    // y' = 2 (h - camY) - y; la matriz va delante de viewProj (la luz y la niebla siguen con la camara real)
    chooseReflectionPlane(cam.position);
    mat4 reflVp(1.0f);
    if (m_reflOn) {
        mat4 m(1.0f);
        m[1][1] = -1.0f;
        m[3][1] = 2.0f * float(double(m_reflPlane) - cam.position.y);
        // ICO dibuja el reflejo con mas campo de vision (204 de 255): los desvios del oleaje no se salen de la imagen
        reflVp = glm::scale(mat4(1.0f), vec3(kReflectZoom, kReflectZoom, 1.0f)) * vp * m;
        frusta.push_back(Frustum::fromMatrix(reflVp, true));  // vista viewCount: nodos del terreno del reflejo
    }
    u.cascadeSplits = vec4(splits[0], splits[1], splits[2], splits[3]);
    u.cameraWorld = vec4(vec3(cam.position), time);
    u.sunDir = vec4(sky.sunDir, sky.sunSize);
    u.moonDir = vec4(sky.moonDir, sky.moonPhase);
    u.lightDir = vec4(L, cascades > 0 ? 1.0f : 0.0f);
    u.lightColor = vec4(sky.lightColor * m_settings->sunBoost, float(cascades));
    u.sunColor = vec4(sky.sunRadiance, sky.starVisibility);
    // Prelight: el ambiente de cielo puede perder color (relleno neutro, como la luz horneada de
    // la epoca); el tono frio lo pone despues la gradacion
    auto ambSat = [&](vec3 c) {
        const float l = glm::dot(c, vec3(0.2126f, 0.7152f, 0.0722f));
        return glm::mix(vec3(l), c, m_settings->ambientSaturation);
    };
    u.ambientSky = vec4(ambSat(sky.ambientSky) * m_settings->ambientBoost, sky.exposure);
    u.ambientGround = vec4(ambSat(sky.ambientGround) * m_settings->ambientBoost, m_terrain.generator().params().seaLevel);
    u.fogColor = vec4(sky.fogColor, s.fogDensity * sky.fogDensity);
    u.fogParams = vec4(s.fogHeightFalloff, s.viewDistance, s.clouds ? 1.0f : 0.0f, 0.48f);
    u.screen = vec4(float(m_internalW), float(m_internalH), 1.0f / float(m_internalW), 1.0f / float(m_internalH));
    u.lighting = glm::ivec4(int(s.lighting), 0, s.pcfQuality, s.psxVertexSnap ? 1 : 0);
    u.lightingParams = vec4(s.rimStrength, s.specularStrength, s.psxSnapResolution, 1.0f / float(m_shadowRes));
    {
        u.worldMap = m_mapParams[0];
        u.worldMap2 = m_mapParams[1];
        u.calmWater = m_calmWater;
        u.worldMap2.z = (m_surfaceLayers > 1 && m_settings->textures) ? 1.0f : 0.0f;
        u.worldMap2.w = m_surfaceLayers > 1 ? 1.0f : 0.0f;  // tarjetas: el alpha test va siempre
        // cache del suelo: solo con mapa y texturas (sin ellas se vacia y al volver se hornea entera)
        if (u.worldMap2.z > 0.5f && u.worldMap2.y > 0.5f) m_groundCache.prepare(cam.position, u.groundCache, u.groundCacheOff);
        else m_groundCache.invalidate();
    }
    {
        // Cielo pintado (cielos de N64/PS2): lo da el timecyc o la paleta por elevacion del sol
        const PaintedSky& ps = sky.painted;
        // saturacion algo contenida: azul de cielo pintado, sin llegar a chillon
        constexpr float kSkySaturation = 0.72f;
        auto lin = [&](const vec3& c) {
            const float l = glm::dot(c, vec3(0.2126f, 0.7152f, 0.0722f));
            return glm::pow(glm::max(glm::mix(vec3(l), c, kSkySaturation), vec3(0.0f)), vec3(2.2f));
        };
        u.skyTop = vec4(lin(ps.top), 0.0f);
        u.skyMid = vec4(lin(ps.mid), 0.0f);
        u.skyHorizon = vec4(lin(ps.horizon), sky.exposure * std::exp2(m_settings->post.exposureBias));
        u.skyBand = vec4(lin(ps.band), s.clouds ? 1.0f : 0.0f);
        u.cloudLit = vec4(lin(ps.cloudLit), 0.0f);
        u.cloudShade = vec4(lin(ps.cloudShade), 0.0f);
        u.volCloudLit = vec4(sky.volCloudLit, 0.0f);
        u.volCloudShade = vec4(sky.volCloudShade, 0.0f);
    }
    // Sombras prelight (texturas horneadas en segundo plano) y manchas bajo los personajes
    m_matfx.setScale(m_settings->matfxEnv, m_settings->matfxBump, m_settings->matfxDual);
    m_prelight.fillUniforms(cam.position, u.prelight, u.prelightMix);
    if (!shadows) u.prelightMix.z = 0.0f;
    u.prelightMix.w = float(m_blobs.size());
    u.prelitParams = vec4(m_settings->occlusionStrength, m_settings->occlusionSun, float(m_settings->debugPrelit), m_settings->foliageSoftEdge);
    for (size_t i = 0; i < m_blobs.size(); ++i) u.blobs[i] = vec4(vec3(m_blobs[i].feet - cam.position), m_blobs[i].radius);
    u.groundMask = m_groundMaskParams;
    {   // Luces puntuales (faroles): solo de noche, las mas cercanas a la camara; se apagan suavemente
        // al alejarse para que no salten al entrar y salir de la lista
        m_night = 1.0f - glm::smoothstep(-0.05f, 0.12f, sky.sunElevation);
        u32 count = 0;
        if (m_night > 0.01f && !m_lights.empty()) {
            constexpr float kReach = 120.0f;
            std::vector<std::pair<float, u32>>& order = m_lightScratch;
            order.clear();
            for (u32 i = 0; i < u32(m_lights.size()); ++i) {
                const float d = float(glm::length(m_lights[i].p - cam.position));
                if (d < kReach) order.push_back({d, i});
            }
            const size_t n = std::min<size_t>(order.size(), kMaxPointLights);
            std::partial_sort(order.begin(), order.begin() + ptrdiff_t(n), order.end());
            const float cut = order.size() > n ? order[n].first : kReach;  // la primera que no entra
            for (size_t k = 0; k < n; ++k) {
                const PointLight& l = m_lights[order[k].second];
                const float fade = 1.0f - glm::smoothstep(cut * 0.75f, cut, order[k].first);
                if (fade <= 0.0f) continue;
                u.lights[count * 2] = vec4(vec3(l.p - cam.position), l.r);
                u.lights[count * 2 + 1] = vec4(l.c * (m_night * fade), 0.0f);
                ++count;
            }
        }
        // Detalle lejano del suelo: un pixel que mira de frente cubre 2 d / (P11 H) metros a la distancia
        // d; el suelo pasa a sus medias donde eso vale 'terrain_far_texels' texeles (baldosa de 5 m)
        m_terrainFarDist = 0.0f;
        if (m_settings->terrainFarTexels > 0.01f) {
            const float texel = 5.0f / float(std::max(1u, m_surfaceTex.extent.width));
            m_terrainFarDist = m_settings->terrainFarTexels * texel * std::abs(proj[1][1]) * float(m_internalH) * 0.5f;
        }
        u.lightInfo = vec4(float(count), m_night, m_terrainFarDist, 0.0f);
    }
    u.waterDeep = vec4(sky.water.deep, 0.0f);
    u.waterTint = vec4(sky.water.tint, 0.0f);
    u.waterReflect = vec4(sky.water.reflection, 0.0f);
    u.reflectInfo = vec4(0.0f, m_reflPlane, m_reflOn ? 1.0f : 0.0f, 0.0f);
    {  // bajo el agua: la superficie (con su ola) por encima de la camara
        const float above = m_camWaterSurface - float(cam.position.y);
        const bool under = m_settings->water && m_camWaterSurface > -999.0f && above > 0.0f;
        u.underwater = vec4(under ? 1.0f : 0.0f, std::max(above, 0.0f), kUnderwaterDensity, 0.0f);
        m_underwater = under;
        m_underwaterInvVp = u.invViewProj;
        m_underwaterAbove = u.underwater.y;
    }
    if (m_waterData) {
        std::memcpy(f.water.mapped, m_waterData, sizeof(vec4) * WaterSim::kGpuVec4);
        vmaFlushAllocation(m_device.allocator(), f.water.allocation, 0, VK_WHOLE_SIZE);
    }
    std::memcpy(f.ubo.mapped, &u, sizeof(u));
    if (m_reflOn) {
        FrameUniforms r = u;
        r.viewProj = reflVp;
        r.invViewProj = glm::inverse(reflVp);
        r.reflectInfo = vec4(1.0f, m_reflPlane, 0.0f, 0.0f);
        std::memcpy(f.reflUbo.mapped, &r, sizeof(r));
        vmaFlushAllocation(m_device.allocator(), f.reflUbo.allocation, 0, VK_WHOLE_SIZE);
    }

    // --- Nodos de terreno (relativos a la camara) + culling multinucleo: un trabajo por vista
    const auto& nodes = m_terrain.selected();
    const u32 maxNodes = u32(f.nodes.size / (sizeof(vec4) * 2));
    const u32 nodeCount = std::min<u32>(u32(nodes.size()), maxNodes);
    vec4* gpuNodes = static_cast<vec4*>(f.nodes.mapped);
    for (u32 i = 0; i < nodeCount; ++i) {
        const TerrainDrawNode& nd = nodes[i];
        float spacing = nd.size / float(kTerrainGridN - 1);
        gpuNodes[i * 2 + 0] = vec4(vec3(nd.origin - cam.position), spacing);
        gpuNodes[i * 2 + 1] = vec4(spacing * 3.0f + 2.0f, float(nd.lod), nd.fade, nd.fadeDir);
    }
    drawCounts.assign(frusta.size(), 0);
    auto* cmds = static_cast<VkDrawIndexedIndirectCommand*>(f.indirect.mapped);
    const dvec3 camPos = cam.position;
    if (m_cullScratch.size() < frusta.size()) m_cullScratch.resize(frusta.size());
    JobSystem::get().parallelFor(u32(frusta.size()), 1, [&](u32 begin, u32 end) {
        for (u32 v = begin; v < end; ++v) {
            // se escribe y ordena en memoria de la CPU; al buffer mapeado solo va una copia secuencial
            std::vector<VkDrawIndexedIndirectCommand>& scratch = m_cullScratch[v];
            scratch.resize(nodeCount);
            VkDrawIndexedIndirectCommand* out = scratch.data();
            u32 count = 0;
            const Frustum& fr = frusta[v];
            for (u32 i = 0; i < nodeCount; ++i) {
                const TerrainDrawNode& nd = nodes[i];
                vec3 o = vec3(nd.origin - camPos);
                vec3 mn(o.x, nd.minH - float(camPos.y) - 2.0f, o.z);
                vec3 mx(o.x + nd.size, nd.maxH - float(camPos.y), o.z + nd.size);
                if (!fr.testAABB(mn, mx)) continue;
                if (nd.indexCount == 0) continue;
                out[count++] = {nd.indexCount, 1, nd.slot * kTerrainMaxIndices, i32(nd.slot * kTerrainVertsPerNode), i};
            }
            drawCounts[v] = count;
            // la vista principal y la del reflejo del agua se ordenan igual (las sombras no lo necesitan)
            const bool reflView = m_reflOn && v + 1 == u32(frusta.size()) && v > 0;
            if (v == 0 || reflView) {
                // Vista principal: primero los nodos sin fundido de LOD, de cerca a lejos (la prueba
                // de profundidad temprana descarta el suelo tapado por lomas); despues los que estan
                // enteros mas alla del detalle lejano (variante sin muestreo) y al final los que se
                // estan fundiendo (variante con tramado, que necesita 'discard')
                const float farAll = m_terrainFarDist * 1.6f;  // ahi el suelo ya es solo medias
                auto cls = [&](const TerrainDrawNode& nd) {
                    if (std::abs(nd.fadeDir) > 0.5f) return 2;
                    if (farAll <= 0.0f) return 0;
                    // punto del nodo mas cercano a la camara
                    const vec3 mn(float(nd.origin.x - camPos.x), nd.minH - float(camPos.y), float(nd.origin.z - camPos.z));
                    const vec3 mx(mn.x + nd.size, nd.maxH - float(camPos.y), mn.z + nd.size);
                    const vec3 q = glm::clamp(vec3(0.0f), mn, mx);
                    return glm::dot(q, q) >= farAll * farAll ? 1 : 0;
                };
                auto key = [&](const VkDrawIndexedIndirectCommand& c) {
                    const TerrainDrawNode& nd = nodes[c.firstInstance];
                    const vec3 o = vec3(nd.origin - camPos) + vec3(nd.size * 0.5f, 0.0f, nd.size * 0.5f);
                    return float(cls(nd)) * 1e12f + std::min(o.x * o.x + o.z * o.z, 9e11f);
                };
                std::sort(out, out + count, [&](const auto& a, const auto& b) { return key(a) < key(b); });
                u32 n0 = 0;
                while (n0 < count && cls(nodes[out[n0].firstInstance]) == 0) ++n0;
                u32 n1 = n0;
                while (n1 < count && cls(nodes[out[n1].firstInstance]) == 1) ++n1;
                if (v == 0) {
                    m_terrainFarFirst = n0;
                    m_terrainSolidCount = n1;
                } else {
                    m_reflFarFirst = n0;
                    m_reflSolidCount = n1;
                }
            }
            if (count > 0) std::memcpy(cmds + size_t(v) * maxNodes, out, sizeof(VkDrawIndexedIndirectCommand) * count);
        }
    });
    vmaFlushAllocation(m_device.allocator(), f.nodes.allocation, 0, VK_WHOLE_SIZE);
    vmaFlushAllocation(m_device.allocator(), f.indirect.allocation, 0, VK_WHOLE_SIZE);
    vmaFlushAllocation(m_device.allocator(), f.ubo.allocation, 0, VK_WHOLE_SIZE);

    // --- Instancias de mallas agrupadas por tipo (un draw instanciado por malla)
    std::sort(m_queued.begin(), m_queued.end(), [](const QueuedMesh& a, const QueuedMesh& b) { return a.mesh < b.mesh; });
    m_batches.clear();
    auto* inst = static_cast<GpuInstance*>(f.instances.mapped);
    const u32 queuedCount = std::min<u32>(u32(m_queued.size()), m_maxInstances);
    for (u32 i = 0; i < queuedCount; ++i) {
        const QueuedMesh& q = m_queued[i];
        mat4 model = glm::translate(mat4(1.0f), vec3(q.position - camPos)) * glm::mat4_cast(q.rotation) * glm::scale(mat4(1.0f), q.scale);
        inst[i] = {model, q.color, vec4(q.emissive, 0.0f)};
        if (m_batches.empty() || m_batches.back().mesh != q.mesh) m_batches.push_back({q.mesh, i, 0, true});
        m_batches.back().count++;
    }

    // --- Dibujo masivo: lotes ordenados (con sombra primero, luego por malla) y escritos en paralelo
    std::stable_sort(m_bulk.begin(), m_bulk.end(), [](const BulkBatch& a, const BulkBatch& b) {
        if (a.shadow != b.shadow) return a.shadow > b.shadow;
        return a.mesh < b.mesh;
    });
    u32 cursor = queuedCount;
    for (BulkBatch& b : m_bulk) {
        b.count = std::min(b.count, m_maxInstances - cursor);
        b.firstOut = cursor;
        cursor += b.count;
        if (b.count == 0) continue;
        const bool merge = !m_batches.empty() && m_batches.back().mesh == b.mesh && m_batches.back().shadow == b.shadow &&
                           m_batches.back().first + m_batches.back().count == b.firstOut;
        if (!merge) m_batches.push_back({b.mesh, b.firstOut, 0, b.shadow});
        m_batches.back().count += b.count;
    }
    // Huesos de las mallas con skinning: instancias tras las demas; la instancia de la malla marca en
    // model[0].w (0 en una matriz afin) el indice de su primer hueso + 1 (shaders/mesh.slang)
    for (u32 i = 0; i < queuedCount; ++i) {
        const QueuedMesh& q = m_queued[i];
        if (q.skinFirst < 0) continue;
        if (cursor + q.skinCount > m_maxInstances) {
            inst[i].model = mat4(0.0f);  // sin sitio: no se dibuja (triangulos degenerados)
            continue;
        }
        const mat4 toCam = glm::translate(mat4(1.0f), vec3(q.position - camPos));
        for (u32 k = 0; k < q.skinCount; ++k) inst[cursor + k] = {toCam * m_skinBones[size_t(q.skinFirst) + k], vec4(1.0f), vec4(0.0f)};
        inst[i].model[0].w = float(cursor + 1);
        cursor += q.skinCount;
    }
    JobSystem::get().parallelFor(u32(m_bulk.size()), 4, [&](u32 begin, u32 end) {
        for (u32 bi = begin; bi < end; ++bi) {
            const BulkBatch& b = m_bulk[bi];
            const vec3 base = vec3(b.origin - camPos);
            for (u32 k = 0; k < b.count; ++k) {
                const InstanceData& d = b.data[k];
                const float cy = std::cos(d.yaw), sy = std::sin(d.yaw);
                const float cl = d.lean == 0.0f ? 1.0f : std::cos(d.lean), sl = d.lean == 0.0f ? 0.0f : std::sin(d.lean);
                // R = RotY(yaw) * RotX(lean), escalado uniforme
                mat4 m(1.0f);
                m[0] = vec4(cy, 0.0f, -sy, 0.0f) * d.scale;
                m[1] = vec4(sy * sl, cl, cy * sl, 0.0f) * d.scale;
                m[2] = vec4(sy * cl, -sl, cy * cl, 0.0f) * d.scale;
                m[3] = vec4(base + d.offset, 1.0f);
                vec4 tint(float(d.tint & 0xFF), float((d.tint >> 8) & 0xFF), float((d.tint >> 16) & 0xFF), float(d.tint >> 24));
                inst[b.firstOut + k] = {m, tint * (1.0f / 255.0f), vec4(0.0f, 0.0f, 0.0f, d.wind)};
            }
        }
    });
    vmaFlushAllocation(m_device.allocator(), f.instances.allocation, 0, VK_WHOLE_SIZE);
    m_stats.instances = cursor;
}

bool Renderer::render(const Camera& camera, const SkyState& sky, float time) {
    Timer timer;
    if (m_window->width() == 0 || m_window->height() == 0) return false;
    if (m_window->consumeResized() || m_swapchainDirty) recreateSwapchain();

    FrameData& f = m_frames[m_frameIndex];
    auto cpuLap = [t0 = std::chrono::steady_clock::now()]() mutable {
        const auto now = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(now - t0).count();
        t0 = now;
        return ms;
    };
    cpuLap();
    VK_CHECK(vkWaitForFences(m_device.handle(), 1, &f.fence, VK_TRUE, UINT64_MAX));
    m_cpuAccum[0] += cpuLap();
    u32 imageIndex = 0;
    if (!m_swapchain.acquire(f.imageAvailable, imageIndex)) {
        recreateSwapchain();
        return true;
    }
    m_cpuAccum[1] += cpuLap();
    VK_CHECK(vkResetFences(m_device.handle(), 1, &f.fence));
    // perfil de GPU: lee las marcas del fotograma que uso este FrameData (ya terminado)
    static const char* kMarkNames[kGpuMarks] = {"inicio", "suelo", "sombras", "reflejo", "solidos", "terreno", "follaje", "cielo", "agua", "bordes", "nubes", "post"};
    if (m_gpuProf && f.timestampCount > 1) {
        u64 ts[kGpuMarks] = {};
        if (vkGetQueryPoolResults(m_device.handle(), f.timestamps, 0, f.timestampCount, sizeof(ts), ts, sizeof(u64), VK_QUERY_RESULT_64_BIT) ==
            VK_SUCCESS) {
            for (u32 i = 1; i < f.timestampCount; ++i) {
                const double d = double(ts[i] - ts[i - 1]) * m_timestampPeriod * 1e-6;
                m_gpuAccum[i] += d;
                m_gpuMin[i] = std::min(m_gpuMin[i], d);
            }
            const double tot = double(ts[f.timestampCount - 1] - ts[0]) * m_timestampPeriod * 1e-6;
            m_gpuAccum[0] += tot;
            m_gpuMin[0] = std::min(m_gpuMin[0], tot);
            ++m_gpuFrames;
        }
        if (time - m_gpuLastLog > 2.0 && m_gpuFrames > 0) {
            char line[512];
            int n = std::snprintf(line, sizeof(line), "GPU %.3f ms:", m_gpuAccum[0] / m_gpuFrames);
            for (u32 i = 1; i < f.timestampCount && n < int(sizeof(line)) - 32; ++i)
                n += std::snprintf(line + n, sizeof(line) - size_t(n), " %s %.3f", kMarkNames[i], m_gpuAccum[i] / m_gpuFrames);
            HZ_INFO("%s", line);
            n = std::snprintf(line, sizeof(line), "GPU min %.3f ms:", m_gpuMin[0]);
            for (u32 i = 1; i < f.timestampCount && n < int(sizeof(line)) - 32; ++i)
                n += std::snprintf(line + n, sizeof(line) - size_t(n), " %s %.3f", kMarkNames[i], m_gpuMin[i]);
            HZ_INFO("%s", line);
            {   // triangulos e instancias de mallas por pasada (solidas / con tarjetas)
                double tri[2] = {0.0, 0.0}, inst[2] = {0.0, 0.0};
                for (const MeshBatch& b : m_batches) {
                    const MeshRange& r = m_meshes.range(b.mesh);
                    const int k = r.cardIndexCount > 0 ? 1 : 0;
                    tri[k] += double(r.indexCount / 3) * b.count;
                    inst[k] += b.count;
                }
                HZ_INFO("Mallas: solidas %.0f inst %.2f Mtri, con tarjetas %.0f inst %.2f Mtri", inst[0], tri[0] * 1e-6, inst[1],
                        tri[1] * 1e-6);
                if (std::getenv("HZ_MESH_STATS")) {  // las mallas que mas triangulos ponen
                    std::vector<std::pair<double, size_t>> top;
                    for (size_t i = 0; i < m_batches.size(); ++i)
                        top.push_back({double(m_meshes.range(m_batches[i].mesh).indexCount / 3) * m_batches[i].count, i});
                    std::sort(top.rbegin(), top.rend());
                    for (size_t k = 0; k < std::min<size_t>(top.size(), 14); ++k) {
                        const MeshBatch& b = m_batches[top[k].second];
                        HZ_INFO("  %-28s %6u inst x %5u tri = %.3f Mtri", m_meshes.name(b.mesh).c_str(), b.count, m_meshes.range(b.mesh).indexCount / 3,
                                top[k].first * 1e-6);
                    }
                }
            }
            for (double& a : m_gpuMin) a = 1e9;
            HZ_INFO("CPU render: valla %.3f adquirir %.3f terreno %.3f prelight %.3f datos %.3f grabar %.3f enviar %.3f presentar %.3f",
                    m_cpuAccum[0] / m_gpuFrames, m_cpuAccum[1] / m_gpuFrames, m_cpuAccum[2] / m_gpuFrames, m_cpuAccum[3] / m_gpuFrames,
                    m_cpuAccum[4] / m_gpuFrames, m_cpuAccum[5] / m_gpuFrames, m_cpuAccum[6] / m_gpuFrames, m_cpuAccum[7] / m_gpuFrames);
            for (double& a : m_cpuAccum) a = 0.0;
            for (double& a : m_gpuAccum) a = 0.0;
            m_gpuFrames = 0;
            m_gpuLastLog = time;
        }
    }

    {
        // pixeles por unidad a distancia 1 (resolucion interna): para medir el error del terreno en pantalla
        const float projScale = float(std::max(m_internalH, 1u)) / (2.0f * std::tan(std::max(camera.fovY, 0.05f) * 0.5f));
        cpuLap();
        m_terrain.update(camera.position, m_frameNumber, *m_settings, projScale);
        m_cpuAccum[2] += cpuLap();
    }
    m_prelight.update(camera.position, sky.lightDir, m_settings->shadows && !m_settings->shadowMaps);
    m_cpuAccum[3] += cpuLap();

    FrameUniforms u{};
    u32 viewCount = 0;
    std::vector<Frustum>& frusta = m_frustaScratch;
    std::vector<u32>& drawCounts = m_drawCountScratch;
    updateFrameData(f, camera, sky, time, u, viewCount, frusta, drawCounts);
    m_cpuAccum[4] += cpuLap();

    VK_CHECK(vkResetCommandPool(m_device.handle(), f.pool, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkCommandBuffer cmd = f.cmd;
    vkBeginCommandBuffer(cmd, &bi);
    u32 mark = 0;
    auto stamp = [&]() {
        if (!m_gpuProf || mark >= kGpuMarks) return;
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f.timestamps, mark++);
    };
    if (m_gpuProf) vkCmdResetQueryPool(cmd, f.timestamps, 0, kGpuMarks);
    stamp();  // inicio

    m_terrain.recordUploads(cmd, m_frameIndex);
    m_prelight.recordUploads(cmd, m_frameNumber, u32(m_frames.size()));

    const u32 maxNodes = u32(f.nodes.size / (sizeof(vec4) * 2));
    u32 drawCalls = 0;
    // nodos [first, first + count) de la lista de la vista v: todo el rango en UN draw call (multiDrawIndirect)
    auto drawTerrainRange = [&](u32 v, u32 first, u32 count) {
        if (count == 0) return;
        VkDeviceSize offset = (VkDeviceSize(v) * maxNodes + first) * sizeof(VkDrawIndexedIndirectCommand);
        vkCmdDrawIndexedIndirect(cmd, f.indirect.buffer, offset, count, sizeof(VkDrawIndexedIndirectCommand));
        drawCalls++;
    };
    auto drawTerrainView = [&](u32 v) { drawTerrainRange(v, 0, drawCounts[v]); };
    auto bindTerrain = [&](VkPipeline p) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        VkBuffer vb = m_terrain.vertexBuffer();
        VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
        vkCmdBindIndexBuffer(cmd, m_terrain.indexBuffer(), 0, VK_INDEX_TYPE_UINT16);
    };
    // Lista de la vista v ya ordenada (updateFrameData): [0, farFirst) cercanos sin 'discard' (prueba de
    // profundidad temprana), [farFirst, solid) enteros mas alla del detalle lejano (variante sin muestreo)
    // y el resto en fundido de LOD (variante con tramado). Sin variantes solidas, todo con 'dither'.
    auto drawTerrainSorted = [&](u32 v, u32 solidCount, u32 farFirstIn, bool emulMode, VkPipeline dither) {
        const VkPipeline solidPipe = emulMode ? m_terrainEmulSolidPipe : m_terrainSolidPipe;
        if (!solidPipe) {
            bindTerrain(dither);
            drawTerrainView(v);
            return;
        }
        const u32 solid = std::min(solidCount, drawCounts[v]);
        const u32 farFirst = std::min(farFirstIn, solid);
        const VkPipeline farPipe = emulMode ? m_terrainEmulFarPipe : m_terrainFarPipe;
        bindTerrain(solidPipe);
        drawTerrainRange(v, 0, farPipe ? farFirst : solid);
        if (farPipe && farFirst < solid) {
            bindTerrain(farPipe);
            drawTerrainRange(v, farFirst, solid - farFirst);
        }
        if (solid < drawCounts[v]) {
            bindTerrain(dither);
            drawTerrainRange(v, solid, drawCounts[v] - solid);
        }
    };
    auto bindMeshes = [&](VkPipeline p) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        VkBuffer vb = m_meshes.vertexBuffer();
        VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
        vkCmdBindIndexBuffer(cmd, m_meshes.indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
    };
    // filter: 0 = todas, 1 = solo mallas sin tarjetas (oclusores solidos), 2 = solo con tarjetas (follaje)
    auto drawMeshes = [&](bool shadowPass, int filter = 0) {
        for (const MeshBatch& b : m_batches) {
            if (shadowPass && !b.shadow) continue;
            const MeshRange& r = m_meshes.range(b.mesh);
            if (filter != 0 && (r.cardIndexCount > 0) != (filter == 2)) continue;
            vkCmdDrawIndexed(cmd, r.indexCount, b.count, r.firstIndex, r.vertexOffset, b.first);
            drawCalls++;
        }
    };
    // suelo de biomas que entra en la cache (franjas nuevas al moverse; todo al empezar o tras un salto)
    m_groundCache.record(cmd, f.set);
    stamp();  // suelo
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_sceneLayout, 0, 1, &f.set, 0, nullptr);

    // --- Sombras (una pasada de profundidad por cascada)
    u32 shadowDrawn = 0;
    for (u32 c = 0; c + 1 < viewCount; ++c) {
        VkClearValue clear{};
        clear.depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rb.renderPass = m_shadowPass;
        rb.framebuffer = m_shadowFbs[c];
        rb.renderArea = {{0, 0}, {u32(m_shadowRes), u32(m_shadowRes)}};
        rb.clearValueCount = 1;
        rb.pClearValues = &clear;
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{0, 0, float(m_shadowRes), float(m_shadowRes), 0, 1};
        VkRect2D sc{{0, 0}, {u32(m_shadowRes), u32(m_shadowRes)}};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdSetDepthBias(cmd, 1.0f, 0.0f, 1.5f);
        vkCmdPushConstants(cmd, m_sceneLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mat4), &m_shadowViewProj[c]);
        bindTerrain(m_terrainShadow);
        drawTerrainView(c + 1);
        shadowDrawn += drawCounts[c + 1];
        if (!m_batches.empty()) {
            bindMeshes(m_meshShadow);
            drawMeshes(true);
        }
        vkCmdEndRenderPass(cmd);
    }

    stamp();  // sombras
    // --- Reflejo del agua: la escena reflejada en el plano del agua (sin el agua), a menos resolucion.
    // El viewport va SIN invertir: la imagen sale boca abajo y el giro de los triangulos que invierte el
    // espejo vuelve a ser el de siempre (mismos pipelines con su cull). El agua la lee con v = 1 - v.
    // nubes volumetricas: deriva y red de luz una vez por fotograma, antes del reflejo (que tambien las lleva)
    {
        const int div = m_settings->volClouds.halfResolution ? 2 : 4;
        if (div != m_volClouds.divisor()) {
            vkDeviceWaitIdle(m_device.handle());
            m_volClouds.resize(m_internalW, m_internalH, div, m_volHdrView, m_volDepthView);
        }
        VolumetricCloudSettings vs = m_settings->volClouds;
        vs.enabled = vs.enabled && m_settings->clouds;
        const vec3 cloudLight = sky.sunDir.y > -0.05f ? sky.sunDir : sky.moonDir;  // como lightDirection() del shader
        m_volClouds.prepare(cmd, f.set, vs, time, camera.position, glm::normalize(cloudLight));
    }
    if (m_reflOn && m_reflFb) {
        VkClearValue clears[2]{};
        clears[0].color = {{0, 0, 0, 1}};
        clears[1].depthStencil = {0.0f, 0};
        VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rb.renderPass = m_scenePass;
        rb.framebuffer = m_reflFb;
        rb.renderArea = {{0, 0}, {m_reflW, m_reflH}};
        rb.clearValueCount = 2;
        rb.pClearValues = clears;
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{0, 0, float(m_reflW), float(m_reflH), 0, 1};
        VkRect2D sc{{0, 0}, {m_reflW, m_reflH}};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_sceneLayout, 0, 1, &f.reflSet, 0, nullptr);
        const bool emulR = m_settings->lighting == LightingMode::VertexEmulated;
        if (!m_batches.empty()) {
            const VkPipeline ms = emulR ? m_meshEmulSolidPipe : m_meshSolidPipe;
            bindMeshes(ms ? ms : (emulR ? m_meshEmulPipe : m_meshPipe));
            drawMeshes(false, 1);
        }
        if (drawCounts.size() > viewCount) {
            // como la vista principal: cerca a lejos sin 'discard' (el suelo tapado no se sombrea) y la variante
            // lejana donde el suelo ya es solo medias; antes todo iba con la variante de tramado
            const VkPipeline dither = emulR ? m_terrainEmulPipe : m_terrainPipe;
            if (m_settings->wireframe) {
                bindTerrain(dither);
                drawTerrainView(viewCount);
            } else {
                drawTerrainSorted(viewCount, m_reflSolidCount, m_reflFarFirst, emulR, dither);
            }
        }
        if (!m_batches.empty()) {
            bindMeshes(emulR ? m_meshEmulPipe : m_meshPipe);
            drawMeshes(false, 2);
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyPipe);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        drawCalls++;
        if (m_settings->clouds && m_settings->paintedClouds) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_cloudPipe);
            vkCmdDraw(cmd, 6, kCloudCount, 0, 0);
            drawCalls++;
        }
        vkCmdEndRenderPass(cmd);
        // las nubes volumetricas, vistas desde la camara reflejada y fundidas sobre la imagen del reflejo
        m_volClouds.recordReflection(cmd, f.reflSet);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_sceneLayout, 0, 1, &f.set, 0, nullptr);
    }
    stamp();  // reflejo
    // --- Escena principal (HDR)
    {
        VkClearValue clears[2]{};
        clears[0].color = {{0, 0, 0, 1}};
        clears[1].depthStencil = {0.0f, 0};  // Z invertida: 0 = infinito
        VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rb.renderPass = m_scenePass;
        rb.framebuffer = m_sceneFb;
        rb.renderArea = {{0, 0}, {m_internalW, m_internalH}};
        rb.clearValueCount = 2;
        rb.pClearValues = clears;
        vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
        // viewport con altura negativa: convencion Y-arriba como en OpenGL (Vulkan 1.1 core)
        VkViewport vp{0, float(m_internalH), float(m_internalW), -float(m_internalH), 0, 1};
        VkRect2D sc{{0, 0}, {m_internalW, m_internalH}};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);

        const bool emul = m_settings->lighting == LightingMode::VertexEmulated;
        VkPipeline tp = m_settings->wireframe ? m_terrainWire : (emul ? m_terrainEmulPipe : m_terrainPipe);
        // Orden por oclusion: 1) mallas solidas (edificios, muros, rocas): tapan mucho suelo y no
        // descartan pixeles, asi que escriben profundidad con la prueba temprana; 2) terreno, el
        // sombreado mas caro por pixel: la prueba temprana descarta el suelo bajo los edificios;
        // 3) follaje con recorte (alpha test, sin prueba temprana): el terreno ya tapa el de detras
        // de las lomas
        const VkPipeline meshPipe = emul ? m_meshEmulPipe : m_meshPipe;
        const VkPipeline meshSolid = emul ? m_meshEmulSolidPipe : m_meshSolidPipe;
        if (!m_batches.empty()) {
            bindMeshes(meshSolid && !m_settings->wireframe ? meshSolid : meshPipe);
            drawMeshes(false, 1);
        }
        stamp();  // solidos
        if (tp != m_terrainWire) {
            // primero los nodos sin fundido (sin 'discard': early-Z), luego los que se funden
            drawTerrainSorted(0, m_terrainSolidCount, m_terrainFarFirst, emul, tp);
        } else {
            bindTerrain(tp);
            drawTerrainView(0);
        }
        stamp();  // terreno
        if (!m_batches.empty()) {
            bindMeshes(meshPipe);
            drawMeshes(false, 2);
        }
        stamp();  // follaje
        // el cielo va despues de lo opaco: solo se sombrean los pixeles vacios
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyPipe);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        drawCalls++;
        if (m_settings->clouds && m_settings->paintedClouds) {  // nubes pintadas: objetos aparte, sobre el cielo y detras de todo
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_cloudPipe);
            vkCmdDraw(cmd, 6, kCloudCount, 0, 0);
            drawCalls++;
        }
        stamp();  // cielo
        if (m_settings->water) {
            // copia de la escena sin agua (media resolucion): el fondo que el agua mueve con su oleaje
            vkCmdEndRenderPass(cmd);
            imageBarrier(cmd, m_hdr.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT);
            imageBarrier(cmd, m_refrColor.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkImageBlit blit{};
            blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {i32(m_internalW), i32(m_internalH), 1};
            blit.dstOffsets[1] = {i32(m_refrW), i32(m_refrH), 1};
            vkCmdBlitImage(cmd, m_hdr.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_refrColor.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                           VK_FILTER_LINEAR);
            // y su profundidad: a que hondura esta lo que se ve bajo el agua
            const VkPipelineStageFlags zs = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            imageBarrier(cmd, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, zs, VK_PIPELINE_STAGE_TRANSFER_BIT);
            imageBarrier(cmd, m_refrDepth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkImageCopy zc{};
            zc.srcSubresource = zc.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
            zc.extent = {m_internalW, m_internalH, 1};
            vkCmdCopyImage(cmd, m_depth.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_refrDepth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &zc);
            imageBarrier(cmd, m_refrDepth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            imageBarrier(cmd, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                         VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, zs);
            imageBarrier(cmd, m_refrColor.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            imageBarrier(cmd, m_hdr.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            rb.renderPass = m_sceneLoadPass;
            rb.clearValueCount = 0;
            rb.pClearValues = nullptr;
            vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_waterPipe);
            // mar: malla polar (anillos x segmentos) centrada en la camara
            const u32 rings = 128, segs = 160;
            mat4 pushData(0.0f);
            pushData[0] = vec4(m_settings->viewDistance, 0.0f, m_terrain.generator().params().seaLevel, float(rings));
            pushData[2] = vec4(float(segs), 0.0f, 0.0f, 0.0f);
            vkCmdPushConstants(cmd, m_sceneLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mat4), &pushData);
            vkCmdDraw(cmd, rings * segs * 6, 1, 0, 0);
            drawCalls++;
            // rios: rejilla de 128 x 128 celdas de 25 m centrada en la camara (RIVER_WINDOW_HALF en
            // common.slang); cada vertice toma el nivel del rio del mapa. Solo si hay un cauce cerca.
            if (const RiverNet* rn = m_terrain.generator().rivers()) {
                const vec2 camXZ(float(camera.position.x), float(camera.position.z));
                if (rn->anyWithin(camXZ, 1700.0f)) {
                    const u32 cells = 128;
                    pushData[0] = vec4(float(cells), 3.0f, 0.0f, 0.0f);
                    pushData[1] = vec4(25.0f, 0.0f, 0.0f, 0.0f);
                    pushData[2] = vec4(0.0f);
                    vkCmdPushConstants(cmd, m_sceneLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mat4), &pushData);
                    vkCmdDraw(cmd, cells * cells * 6, 1, 0, 0);
                    drawCalls++;
                }
            }
            // lagos: rejilla propia a su nivel, solo los que estan a la vista
            const vec2 cam(float(camera.position.x), float(camera.position.z));
            for (const LakeInfo& l : m_lakes) {
                const vec2 c = glm::clamp(cam, l.min, l.max);
                const float d = glm::length(c - cam);
                if (d > m_settings->viewDistance * 0.7f) continue;
                const u32 cells = d < 600.0f ? 48 : d < 2000.0f ? 24 : 8;  // LOD del lago
                pushData[0] = vec4(float(cells), 1.0f, l.level, 0.0f);
                pushData[1] = vec4(l.min.x, l.min.y, l.max.x, l.max.y);
                pushData[2] = vec4(0.0f);
                vkCmdPushConstants(cmd, m_sceneLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mat4), &pushData);
                vkCmdDraw(cmd, cells * cells * 6, 1, 0, 0);
                drawCalls++;
            }
            // agua de los parajes: modo 2 (profundidad y color propios, sin recorte del mapa)
            for (const WaterBody& w : m_extraWaters) {
                const vec2 c = glm::clamp(cam, w.min, w.max);
                const float d = glm::length(c - cam);
                if (d > m_settings->viewDistance * 0.6f) continue;
                const u32 cells = d < 400.0f ? 40 : 12;
                pushData[0] = vec4(float(cells), 2.0f, w.level, 0.0f);
                pushData[1] = vec4(w.min.x, w.min.y, w.max.x, w.max.y);
                pushData[2] = vec4(0.0f, 0.0f, w.depth, 0.0f);
                pushData[3] = vec4(w.tint, 0.0f);
                vkCmdPushConstants(cmd, m_sceneLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mat4), &pushData);
                vkCmdDraw(cmd, cells * cells * 6, 1, 0, 0);
                drawCalls++;
            }
            pushData[3] = vec4(0.0f);
            const vec4* ws = static_cast<const vec4*>(m_waterData);
            if (ws && ws[0].w > 0.5f) {  // columnas de agua de Box3D alrededor del jugador
                const u32 cells = u32(WaterSim::kN - 1);
                pushData[0] = vec4(float(cells), 4.0f, 0.0f, 0.0f);
                pushData[1] = pushData[2] = vec4(0.0f);
                vkCmdPushConstants(cmd, m_sceneLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mat4), &pushData);
                vkCmdDraw(cmd, cells * cells * 6, 1, 0, 0);
                drawCalls++;
            }
            if (ws && ws[1].w > 0.5f) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_waterFxPipe);
                vkCmdDraw(cmd, 6, u32(ws[1].w), 0, 0);
                drawCalls++;
            }
        }
        stamp();  // agua
        // bordes suaves del follaje: al final, para que se mezclen tambien sobre el cielo y el agua
        if (m_settings->foliageSoftEdge > 0.01f && !m_batches.empty() && !m_settings->wireframe) {
            VkPipeline ep = emul ? m_meshEmulEdgePipe : m_meshEdgePipe;
            if (ep) {
                bindMeshes(ep);
                for (const MeshBatch& b : m_batches) {
                    const MeshRange& r = m_meshes.range(b.mesh);
                    if (r.cardIndexCount == 0) continue;
                    vkCmdDrawIndexed(cmd, r.cardIndexCount, b.count, r.cardFirstIndex, r.vertexOffset, b.first);
                    drawCalls++;
                }
            }
        }
        stamp();  // bordes
        vkCmdEndRenderPass(cmd);
    }

    // --- Nubes volumetricas: raymarching a baja resolucion con la profundidad de la escena, fundidas
    // sobre la imagen HDR antes del post (el bloom y la gradacion tambien les llegan)
    m_volClouds.record(cmd, f.set);
    if (m_settings->volClouds.enabled && m_settings->clouds) drawCalls += m_reflOn ? 4 : 2;
    stamp();  // nubes

    // --- Post-procesado y salida a la swapchain
    VkExtent2D outExt = m_swapchain.extent();
    m_ui.prepare(m_frameIndex, outExt.width, outExt.height);
    PostProcess::FrameParams postFrame{sky.exposure, time, camera.nearPlane, sky.filterTint, sky.filterAmount, sky.trailsAmount,
                                       m_postReproject, m_postReprojectValid, m_underwater};
    if (m_underwater) {
        postFrame.invViewProj = m_underwaterInvVp;
        postFrame.cameraPos = vec3(glm::mod(camera.position, dvec3(512.0)));
        postFrame.forward = camera.forward();
        postFrame.waterDensity = kUnderwaterDensity;
        postFrame.waterAbove = m_underwaterAbove;
    }
    m_post.record(cmd, m_frameIndex, m_settings->post, postFrame,
                  m_swapchainFbs[imageIndex],
                  [&](VkCommandBuffer c) { m_ui.record(c, m_frameIndex); });
    stamp();  // post
    f.timestampCount = mark;
    VK_CHECK(vkEndCommandBuffer(cmd));
    m_cpuAccum[5] += cpuLap();

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphore signal = m_swapchain.renderFinished(imageIndex);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &f.imageAvailable;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &signal;
    VK_CHECK(vkQueueSubmit(m_device.graphicsQueue(), 1, &si, f.fence));
    m_cpuAccum[6] += cpuLap();
    {
        static const char* shotPath = std::getenv("HZ_SCREENSHOT");
        static const u64 shotFrame = std::getenv("HZ_SCREENSHOT_FRAME") ? u64(std::atoll(std::getenv("HZ_SCREENSHOT_FRAME"))) : 300;
        // HZ_SCREENSHOT_TIMES="t1,t2,...": rafaga en esos segundos de juego (<ruta>.0.ppm, <ruta>.1.ppm...)
        static std::vector<float> shotTimes = [] {
            std::vector<float> v;
            for (const char* p = std::getenv("HZ_SCREENSHOT_TIMES"); p && *p;) {
                char* end = nullptr;
                v.push_back(std::strtof(p, &end));
                if (end == p) break;
                p = *end == ',' ? end + 1 : end;
            }
            return v;
        }();
        static size_t shotIndex = 0;
        if (shotPath && *shotPath && !shotTimes.empty()) {
            if (shotIndex < shotTimes.size() && time >= shotTimes[shotIndex]) {
                VK_CHECK(vkWaitForFences(m_device.handle(), 1, &f.fence, VK_TRUE, UINT64_MAX));
                captureSwapchain(imageIndex, (std::string(shotPath) + "." + std::to_string(shotIndex) + ".ppm").c_str());
                m_screenshotDone = ++shotIndex >= shotTimes.size();
            }
        } else if (shotPath && *shotPath && !m_screenshotDone && m_frameNumber >= shotFrame) {
            VK_CHECK(vkWaitForFences(m_device.handle(), 1, &f.fence, VK_TRUE, UINT64_MAX));
            captureSwapchain(imageIndex, shotPath);
        }
    }
    if (!m_swapchain.present(signal, imageIndex)) m_swapchainDirty = true;
    m_cpuAccum[7] += cpuLap();

    m_stats.terrainNodesDrawn = drawCounts.empty() ? 0 : drawCounts[0];
    {
        // de la copia en CPU (leer el buffer mapeado puede ser leer VRAM)
        const VkDrawIndexedIndirectCommand* c = m_cullScratch.empty() ? nullptr : m_cullScratch[0].data();
        if (!c) m_stats.terrainNodesDrawn = 0;
        u32 tris = 0;
        for (u32 i = 0; i < m_stats.terrainNodesDrawn; ++i) tris += c[i].indexCount / 3;
        m_stats.terrainTriangles = tris;
    }
    m_stats.shadowNodesDrawn = shadowDrawn;
    m_stats.drawCalls = drawCalls;
    m_stats.cpuFrameMs = float(timer.millis());
    m_queued.clear();
    m_skinBones.clear();
    m_bulk.clear();
    m_blobs.clear();
    m_lights.clear();
    m_ui.clear();
    m_frameIndex = (m_frameIndex + 1) % u32(m_frames.size());
    m_frameNumber++;
    return true;
}

void Renderer::shutdown() {
    if (!m_device.handle()) return;
    vkDeviceWaitIdle(m_device.handle());
    savePipelineCache();
    m_terrain.shutdown();
    m_prelight.shutdown();
    m_groundCache.shutdown();
    m_meshes.shutdown();
    m_ui.shutdown();
    m_post.shutdown();
    m_volClouds.shutdown();
    destroyPipelines();
    destroySwapchainFramebuffers();
    destroySceneTargets();
    destroyShadowMaps();
    for (FrameData& f : m_frames) {
        vkDestroyCommandPool(m_device.handle(), f.pool, nullptr);
        vkDestroyFence(m_device.handle(), f.fence, nullptr);
        vkDestroySemaphore(m_device.handle(), f.imageAvailable, nullptr);
        if (f.timestamps) vkDestroyQueryPool(m_device.handle(), f.timestamps, nullptr);
        destroyBuffer(m_device, f.ubo);
        destroyBuffer(m_device, f.reflUbo);
        destroyBuffer(m_device, f.water);
        destroyBuffer(m_device, f.nodes);
        destroyBuffer(m_device, f.indirect);
        destroyBuffer(m_device, f.instances);
    }
    m_frames.clear();
    m_scenePool.destroy();
    vkDestroySampler(m_device.handle(), m_shadowSampler, nullptr);
    vkDestroySampler(m_device.handle(), m_mapSampler, nullptr);
    destroyImage(m_device, m_mapColor);
    destroyImage(m_device, m_mapHeight);
    vkDestroySampler(m_device.handle(), m_surfaceSampler, nullptr);
    destroyImage(m_device, m_surfaceTex);
    destroyImage(m_device, m_cardTex);
    destroyImage(m_device, m_groundMask);
    destroyImage(m_device, m_noiseTex);
    vkDestroySampler(m_device.handle(), m_noiseSampler, nullptr);
    if (m_reflSampler) vkDestroySampler(m_device.handle(), m_reflSampler, nullptr);
    vkDestroySampler(m_device.handle(), m_skySampler, nullptr);
    destroyImage(m_device, m_skyTex);
    m_matfx.shutdown();
    vkDestroyPipelineLayout(m_device.handle(), m_sceneLayout, nullptr);
    vkDestroyDescriptorSetLayout(m_device.handle(), m_sceneSetLayout, nullptr);
    vkDestroyPipelineCache(m_device.handle(), m_pipelineCache, nullptr);
    m_passes.destroy();
    m_swapchain.destroy();
    m_device.shutdown();
}
} // namespace hz

namespace hz {
// Captura de la imagen de la swapchain (ya terminada, en PRESENT_SRC) a un PPM binario (P6)
void Renderer::captureSwapchain(u32 imageIndex, const char* path) {
    const VkExtent2D ext = m_swapchain.extent();
    const VkDeviceSize bytes = VkDeviceSize(ext.width) * ext.height * 4;
    Buffer rb = createBuffer(m_device, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUsage::GpuToCpu, "Screenshot");
    const VkImage img = m_swapchain.image(imageIndex);
    m_device.immediateSubmit([&](VkCommandBuffer c) {
        imageBarrier(c, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {ext.width, ext.height, 1};
        vkCmdCopyImageToBuffer(c, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buffer, 1, &r);
        imageBarrier(c, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_ACCESS_TRANSFER_READ_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    });
    vmaInvalidateAllocation(m_device.allocator(), rb.allocation, 0, VK_WHOLE_SIZE);
    const u8* px = static_cast<const u8*>(rb.mapped);
    const VkFormat fmt = m_swapchain.format();
    const bool bgra = fmt == VK_FORMAT_B8G8R8A8_SRGB || fmt == VK_FORMAT_B8G8R8A8_UNORM;
    if (FILE* out = std::fopen(path, "wb")) {
        std::fprintf(out, "P6\n%u %u\n255\n", ext.width, ext.height);
        std::vector<u8> row(size_t(ext.width) * 3);
        for (u32 y = 0; y < ext.height; ++y) {
            for (u32 x = 0; x < ext.width; ++x) {
                const u8* p = px + (size_t(y) * ext.width + x) * 4;
                row[x * 3 + 0] = bgra ? p[2] : p[0];
                row[x * 3 + 1] = p[1];
                row[x * 3 + 2] = bgra ? p[0] : p[2];
            }
            std::fwrite(row.data(), 1, row.size(), out);
        }
        std::fclose(out);
        HZ_INFO("Captura: %s (%ux%u, frame %llu)", path, ext.width, ext.height, (unsigned long long)m_frameNumber);
    } else {
        HZ_ERROR("No se pudo escribir la captura %s", path);
    }
    destroyBuffer(m_device, rb);
    m_screenshotDone = true;
}
} // namespace hz
