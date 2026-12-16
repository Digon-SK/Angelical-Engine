#include "RenderSettings.h"
#include "core/Config.h"
#include <algorithm>
#include <string>

namespace hz {

void RenderSettings::applyPreset(QualityPreset p) {
    preset = p;
    switch (p) {
    case QualityPreset::Potato:  // maquinas muy antiguas / integradas
        renderScale = 0.6f; shadows = false; shadowCascades = 1; shadowResolution = 512;
        viewDistance = 3500.0f; lodDistanceFactor = 1.1f; terrainErrorPx = 3.0f; terrainTriangleBudget = 10000; maxTerrainNodes = 768; clouds = false;
        post.bloom = BloomMode::Legacy; post.fxaa = false; post.filmGrain = 0.0f; post.chromaticAberration = 0.0f;
        pcfQuality = 0; water = true; break;
    case QualityPreset::Low:
        renderScale = 0.8f; shadows = true; shadowCascades = 2; shadowResolution = 1024; shadowDistance = 300.0f;
        viewDistance = 6000.0f; lodDistanceFactor = 1.25f; terrainErrorPx = 2.2f; terrainTriangleBudget = 16000; maxTerrainNodes = 1024; clouds = false;
        post.bloom = BloomMode::Legacy; post.fxaa = true; pcfQuality = 0; break;
    case QualityPreset::Medium:
        renderScale = 1.0f; shadows = true; shadowCascades = 3; shadowResolution = 1536; shadowDistance = 450.0f;
        viewDistance = 9000.0f; lodDistanceFactor = 1.4f; terrainErrorPx = 1.8f; terrainTriangleBudget = 20000; maxTerrainNodes = 1536; clouds = true;
        post.bloom = BloomMode::Modern; pcfQuality = 1; break;
    case QualityPreset::High:
        renderScale = 1.0f; shadows = true; shadowCascades = 3; shadowResolution = 2048; shadowDistance = 600.0f;
        viewDistance = 12000.0f; lodDistanceFactor = 1.5f; terrainErrorPx = 1.5f; terrainTriangleBudget = 24000; maxTerrainNodes = 2048; clouds = true;
        post.bloom = BloomMode::Modern; pcfQuality = 1; break;
    case QualityPreset::Ultra:
        renderScale = 1.0f; shadows = true; shadowCascades = 4; shadowResolution = 4096; shadowDistance = 900.0f;
        viewDistance = 20000.0f; lodDistanceFactor = 2.0f; terrainErrorPx = 1.0f; terrainTriangleBudget = 40000; maxTerrainNodes = 4096; clouds = true;
        post.bloom = BloomMode::Modern; pcfQuality = 2; break;
    }
}

void RenderSettings::applyStyle(VisualStyle st) {
    style = st;
    PostSettings& p = post;
    // Valores comunes que cada estilo redefine
    p.outlines = false;
    p.posterizeLevels = 0;
    p.chromaSubsampling = false;
    p.limitedRange = false;
    p.cbOffset = p.crOffset = 0.0f;
    p.lumaGain = p.chromaGain = 1.0f;
    p.paperGrain = false;
    p.trails = false;
    p.vcGlow = 0.12f;
    psxVertexSnap = false;
    textures = st != VisualStyle::Graphic;  // el estilo grafico pinta tintas planas
    ambientBoost = 1.0f;
    ambientSaturation = 1.0f;
    sunBoost = 1.0f;
    switch (st) {
    case VisualStyle::Modern:
        fixedInternalHeight = 0;
        lighting = LightingMode::PerPixel;
        p.bloom = BloomMode::Modern;
        p.fxaa = true;
        p.saturation = 1.05f;
        p.contrast = 1.0f;
        p.vignette = 0.25f;
        p.filmGrain = 0.02f;
        p.dithering = true;
        fogDensity = 0.00012f;
        fogHeightFalloff = 0.0035f;
        break;
    case VisualStyle::PS2Stylized:
    case VisualStyle::PS2Classic: {
        const bool stylized = st == VisualStyle::PS2Stylized;
        fixedInternalHeight = 448;  // resolucion interna de la consola, reescalada con filtro bilineal
        lighting = stylized ? LightingMode::Cel : LightingMode::PerVertex;
        celBands = 3;
        rimStrength = 0.45f;
        p.outlines = stylized;
        p.outlineThickness = 1.0f;
        p.bloom = BloomMode::Legacy;  // "glow" de la epoca: umbral + desenfoque a 1/4
        p.bloomThreshold = 1.0f;
        p.bloomLegacyIntensity = 0.55f;
        p.bloomLegacyPasses = 2;
        p.exposureBias = stylized ? 0.35f : 0.2f;
        p.fxaa = false;
        p.saturation = stylized ? 1.15f : 0.98f;
        p.contrast = stylized ? 1.12f : 1.06f;
        p.ycbcrGrading = true;
        p.crOffset = -0.004f;  // tinte frio
        p.cbOffset = 0.008f;
        p.mood = stylized ? 0.5f : 1.0f;
        p.vignette = 0.34f;
        p.filmGrain = stylized ? 0.0f : 0.014f;
        p.dithering = true;    // tramado ordenado visible: rasgo de la generacion
        fogDensity = 0.00028f; // niebla densa: profundidad atmosferica + oculta el horizonte
        fogHeightFalloff = 0.0025f;
        break;
    }
    case VisualStyle::Graphic:
        // Direccion de arte: fondos pintados de animacion + ilustracion japonesa. La paleta
        // (cielo, niebla, luz, sombra) la decide la hora del dia; las superficies se pintan en
        // dos tonos planos sin brillos, con contorno de tinta y niebla por capas.
        fixedInternalHeight = 0;
        lighting = LightingMode::Graphic;
        rimStrength = 0.0f;
        p.outlines = true;
        p.outlineThickness = 1.4f;
        p.bloom = BloomMode::Off;
        p.exposureBias = 0.0f;
        p.fxaa = true;
        p.saturation = 1.0f;
        p.contrast = 1.0f;
        p.ycbcrGrading = false;
        p.vignette = 0.16f;
        p.filmGrain = 0.03f;
        p.paperGrain = true;
        p.dithering = true;
        fogDensity = 0.00045f;     // la usa la niebla por capas (distancia, no altura)
        fogHeightFalloff = 0.0025f;
        break;
    case VisualStyle::SixthGen:
        // Texturas de baja resolucion moduladas por luz Gouraud (emulada por pixel para poder
        // combinarla con sombras, niebla y otras tecnicas por fragmento). Resplandor ancho que
        // "quema" cielos y zonas al sol, colores algo lavados y neblina luminosa de distancia.
        // Resolucion interna al 100 % de la ventana (render_scale); internal_height = 448 la reduce
        // a las lineas de la consola si se quiere el aspecto mas blando
        fixedInternalHeight = 0;
        lighting = LightingMode::VertexEmulated;
        rimStrength = 0.0f;
        // Imagen de ICO (ver PostSettings::icoDiffusion): difusion + ganancia por canal en color de
        // pantalla y el fotograma anterior arrastrado (su "Feedback Effect", peso 32/128)
        p.bloom = BloomMode::Ico;
        p.vcGlow = 0.12f;
        p.trails = true;
        p.trailPersistence = 0.25f;
        p.trailTint[0] = p.trailTint[1] = p.trailTint[2] = 1.0f;
        p.bloomThreshold = 0.85f;
        p.bloomLegacyIntensity = 0.65f;
        p.bloomLegacyPasses = 3;
        p.exposureBias = 0.15f;
        p.fxaa = false;
        // ICO no toca saturacion, contraste ni gamma: lo lavado sale de la difusion y del recorte
        p.saturation = 1.0f;
        p.contrast = 1.0f;
        p.ycbcrGrading = false;
        p.crOffset = 0.0f;
        p.cbOffset = 0.0f;
        p.mood = 0.0f;
        p.vignette = 0.0f;
        p.filmGrain = 0.0f;
        p.dithering = true;
        fogDensity = 0.00036f;      // niebla de distancia marcada: el paisaje se funde con el horizonte pintado
        fogHeightFalloff = 0.0016f;
        // prelight de ICO: el cielo solo rellena; el contraste lo ponen el sol y la oclusion de vertice
        ambientBoost = 1.0f;
        ambientSaturation = 0.45f;
        sunBoost = 1.3f;
        break;
    default: break;
    }
}

void RenderSettings::load(const Config& c) {
    std::string p = c.getString("render.preset", "high");
    if (p == "potato") applyPreset(QualityPreset::Potato);
    else if (p == "low") applyPreset(QualityPreset::Low);
    else if (p == "medium") applyPreset(QualityPreset::Medium);
    else if (p == "ultra") applyPreset(QualityPreset::Ultra);
    else applyPreset(QualityPreset::High);
    std::string st = c.getString("render.style", "modern");
    if (st == "ps2") applyStyle(VisualStyle::PS2Stylized);
    else if (st == "graphic") applyStyle(VisualStyle::Graphic);
    else if (st == "ps2_classic") applyStyle(VisualStyle::PS2Classic);
    else if (st == "sixth" || st == "ps2_tex") applyStyle(VisualStyle::SixthGen);
    else applyStyle(VisualStyle::Modern);
    fixedInternalHeight = c.getInt("render.internal_height", fixedInternalHeight);

    lighting = LightingMode(std::clamp(c.getInt("render.lighting", int(lighting)), 0, int(LightingMode::Count) - 1));
    celBands = c.getInt("render.cel_bands", celBands);
    psxVertexSnap = c.getBool("render.psx_vertex_snap", psxVertexSnap);
    textures = c.getBool("render.textures", textures);
    surfaceTextures = c.getString("render.surface_textures", surfaceTextures);
    cardTextures = c.getString("render.card_textures", cardTextures);
    skyTexture = c.getString("render.cloud_texture", skyTexture);
    fogDensity = c.getFloat("render.fog_density", fogDensity);
    fogHeightFalloff = c.getFloat("render.fog_height_falloff", fogHeightFalloff);
    textureAnisotropy = c.getFloat("render.texture_anisotropy", textureAnisotropy);
    ambientBoost = c.getFloat("render.ambient_boost", ambientBoost);
    occlusionStrength = c.getFloat("render.occlusion", occlusionStrength);
    occlusionSun = c.getFloat("render.occlusion_sun", occlusionSun);
    debugPrelit = c.getInt("render.debug_prelit", debugPrelit);
    ambientSaturation = c.getFloat("render.ambient_saturation", ambientSaturation);
    sunBoost = c.getFloat("render.sun_boost", sunBoost);
    matfxEnv = c.getFloat("render.matfx_env", matfxEnv);
    matfxBump = c.getFloat("render.matfx_bump", matfxBump);
    matfxDual = c.getFloat("render.matfx_dual", matfxDual);
    foliageSoftEdge = std::clamp(c.getFloat("render.foliage_soft_edge", foliageSoftEdge), 0.0f, 8.0f);
    terrainFarTexels = std::clamp(c.getFloat("render.terrain_far_texels", terrainFarTexels), 0.0f, 32.0f);
    vsync = c.getBool("render.vsync", vsync);
    maxFps = c.getInt("render.max_fps", maxFps);
    framesInFlight = std::clamp(c.getInt("render.frames_in_flight", framesInFlight), 1, 3);
    renderScale = std::clamp(c.getFloat("render.render_scale", renderScale), 0.25f, 2.0f);
    fovDegrees = c.getFloat("render.fov", fovDegrees);
    shadows = c.getBool("render.shadows", shadows);
    shadowMaps = c.getBool("render.shadow_maps", shadowMaps);
    shadowCascades = std::clamp(c.getInt("render.shadow_cascades", shadowCascades), 1, 4);
    shadowResolution = std::clamp(c.getInt("render.shadow_resolution", shadowResolution), 256, 8192);
    shadowDistance = c.getFloat("render.shadow_distance", shadowDistance);
    viewDistance = c.getFloat("render.view_distance", viewDistance);
    lodDistanceFactor = c.getFloat("render.lod_factor", lodDistanceFactor);
    terrainErrorPx = std::max(0.1f, c.getFloat("render.terrain_error_px", terrainErrorPx));
    terrainTriangleBudget = std::max(1000, c.getInt("render.terrain_triangles", terrainTriangleBudget));
    terrainNearFull = std::max(0.0f, c.getFloat("render.terrain_near_full", terrainNearFull));
    terrainLodFade = std::max(0.0f, c.getFloat("render.terrain_lod_fade", terrainLodFade));
    wireframe = c.getBool("render.wireframe", wireframe);
    maxTerrainNodes = c.getInt("render.max_terrain_nodes", maxTerrainNodes);
    clouds = c.getBool("render.clouds", clouds);
    volClouds.enabled = c.getBool("render.vol_clouds", volClouds.enabled);
    volClouds.base = c.getFloat("render.vol_cloud_base", volClouds.base);
    volClouds.top = std::max(volClouds.base + 50.0f, c.getFloat("render.vol_cloud_top", volClouds.top));
    volClouds.scale = std::clamp(c.getFloat("render.vol_cloud_scale", volClouds.scale), 0.01f, 20.0f);
    volClouds.threshold = c.getFloat("render.vol_cloud_threshold", volClouds.threshold);
    volClouds.density = std::clamp(c.getFloat("render.vol_cloud_density", volClouds.density), 0.0f, 1000.0f);
    volClouds.heightFactor = std::clamp(c.getFloat("render.vol_cloud_height_factor", volClouds.heightFactor), 0.01f, 20.0f);
    volClouds.detailScale = std::clamp(c.getFloat("render.vol_cloud_detail_scale", volClouds.detailScale), 0.01f, 20.0f);
    volClouds.absorbCloud = std::max(0.0f, c.getFloat("render.vol_cloud_absorb_cloud", volClouds.absorbCloud));
    volClouds.absorbSun = std::max(0.0f, c.getFloat("render.vol_cloud_absorb_sun", volClouds.absorbSun));
    volClouds.steps = std::clamp(c.getFloat("render.vol_cloud_steps", volClouds.steps), 4.0f, 256.0f);
    volClouds.lightSteps = std::clamp(c.getFloat("render.vol_cloud_light_steps", volClouds.lightSteps), 1.0f, 64.0f);
    volClouds.vertexLight = c.getBool("render.vol_cloud_vertex_light", volClouds.vertexLight);
    volClouds.lightGrid = std::clamp(c.getFloat("render.vol_cloud_light_grid", volClouds.lightGrid), 20.0f, 2000.0f);
    volClouds.brightness = std::max(0.0f, c.getFloat("render.vol_cloud_brightness", volClouds.brightness));
    volClouds.ambient = std::max(0.0f, c.getFloat("render.vol_cloud_ambient", volClouds.ambient));
    volClouds.maxDistance = std::clamp(c.getFloat("render.vol_cloud_distance", volClouds.maxDistance), 500.0f, 60000.0f);
    volClouds.wind = c.getFloat("render.vol_cloud_wind", volClouds.wind);
    volClouds.halfResolution = c.getBool("render.vol_cloud_half_res", volClouds.halfResolution);
    water = c.getBool("render.water", water);
    waterReflections = c.getBool("render.water_reflections", waterReflections);
    waterReflectionScale = c.getFloat("render.water_reflection_scale", waterReflectionScale);

    post.bloom = BloomMode(std::clamp(c.getInt("post.bloom", int(post.bloom)), 0, int(BloomMode::Count) - 1));
    post.vcGlow = c.getFloat("post.vc_glow", post.vcGlow);
    post.vcTint[0] = c.getFloat("post.vc_tint_r", post.vcTint[0]);
    post.vcTint[1] = c.getFloat("post.vc_tint_g", post.vcTint[1]);
    post.vcTint[2] = c.getFloat("post.vc_tint_b", post.vcTint[2]);
    post.icoDiffusion = c.getFloat("post.ico_diffusion", post.icoDiffusion);
    post.icoTint[0] = c.getFloat("post.ico_tint_r", post.icoTint[0]);
    post.icoTint[1] = c.getFloat("post.ico_tint_g", post.icoTint[1]);
    post.icoTint[2] = c.getFloat("post.ico_tint_b", post.icoTint[2]);
    post.icoGain[0] = c.getFloat("post.ico_gain_r", post.icoGain[0]);
    post.icoGain[1] = c.getFloat("post.ico_gain_g", post.icoGain[1]);
    post.icoGain[2] = c.getFloat("post.ico_gain_b", post.icoGain[2]);
    post.vcOffset = c.getFloat("post.vc_offset", post.vcOffset);
    post.trails = c.getBool("post.trails", post.trails);
    post.trailPersistence = c.getFloat("post.trail_persistence", post.trailPersistence);
    post.trailsReproject = std::clamp(c.getFloat("post.trails_reproject", post.trailsReproject), 0.0f, 1.0f);
    post.trailTint[0] = c.getFloat("post.trail_tint_r", post.trailTint[0]);
    post.trailTint[1] = c.getFloat("post.trail_tint_g", post.trailTint[1]);
    post.trailTint[2] = c.getFloat("post.trail_tint_b", post.trailTint[2]);
    post.bloomLegacyIntensity = c.getFloat("post.bloom_legacy_intensity", post.bloomLegacyIntensity);
    post.brightness = c.getFloat("post.brightness", post.brightness);
    post.bloomIntensity = c.getFloat("post.bloom_intensity", post.bloomIntensity);
    post.bloomThreshold = c.getFloat("post.bloom_threshold", post.bloomThreshold);
    post.gamma = c.getFloat("post.gamma", post.gamma);
    post.contrast = c.getFloat("post.contrast", post.contrast);
    post.saturation = c.getFloat("post.saturation", post.saturation);
    post.exposureBias = c.getFloat("post.exposure_bias", post.exposureBias);
    post.ycbcrGrading = c.getBool("post.ycbcr", post.ycbcrGrading);
    post.ycbcrMatrix = YCbCrMatrix(std::clamp(c.getInt("post.ycbcr_matrix", int(post.ycbcrMatrix)), 0, 2));
    post.lumaGain = c.getFloat("post.luma_gain", post.lumaGain);
    post.chromaGain = c.getFloat("post.chroma_gain", post.chromaGain);
    post.cbOffset = c.getFloat("post.cb_offset", post.cbOffset);
    post.crOffset = c.getFloat("post.cr_offset", post.crOffset);
    post.limitedRange = c.getBool("post.limited_range", post.limitedRange);
    post.chromaSubsampling = c.getBool("post.chroma_subsampling", post.chromaSubsampling);
    post.vignette = c.getFloat("post.vignette", post.vignette);
    post.mood = c.getFloat("post.mood", post.mood);
    post.moodCool = c.getFloat("post.mood_cool", post.moodCool);
    post.moodFade = c.getFloat("post.mood_fade", post.moodFade);
    post.moodGamma = c.getFloat("post.mood_gamma", post.moodGamma);
    post.moodDesat = c.getFloat("post.mood_desat", post.moodDesat);
    post.filmGrain = c.getFloat("post.film_grain", post.filmGrain);
    post.chromaticAberration = c.getFloat("post.chromatic_aberration", post.chromaticAberration);
    post.posterizeLevels = c.getInt("post.posterize", post.posterizeLevels);
    post.outlines = c.getBool("post.outlines", post.outlines);
    post.fxaa = c.getBool("post.fxaa", post.fxaa);
    post.depthOfField = c.getBool("post.dof", post.depthOfField);
    post.blurAmount = c.getFloat("post.blur", post.blurAmount);
    post.sharpen = c.getFloat("post.sharpen", post.sharpen);
}

void RenderSettings::save(Config& c) const {
    static const char* presets[] = {"potato", "low", "medium", "high", "ultra"};
    c.set("render.preset", presets[int(preset)]);
    c.set("render.lighting", std::to_string(int(lighting)));
    c.set("render.vsync", vsync ? "true" : "false");
    c.set("render.render_scale", std::to_string(renderScale));
    c.set("post.bloom", std::to_string(int(post.bloom)));
    c.set("post.gamma", std::to_string(post.gamma));
}

const char* toString(LightingMode m) {
    static const char* n[] = {"Per-pixel", "Per-vertex (Gouraud)", "Cel shading", "Per-vertex emulado (per-pixel)", "Grafico (dos tonos)"};
    return n[int(m)];
}
const char* toString(BloomMode m) {
    static const char* n[] = {"Bloom apagado", "Bloom clasico (umbral+gauss)", "Bloom moderno (cadena de mips)",
                              "Filtro de color PS2 (bloom VC)", "ICO (difusion + ganancia)"};
    return n[int(m)];
}
const char* toString(VisualStyle s) {
    static const char* n[] = {"Moderno", "PS2 estilizado", "PS2 clasico", "Grafico (ilustracion)", "Sexta generacion (texturizado)"};
    return n[int(s)];
}
const char* toString(QualityPreset p) {
    static const char* n[] = {"Potato", "Baja", "Media", "Alta", "Ultra"};
    return n[int(p)];
}
} // namespace hz
