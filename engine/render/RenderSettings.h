#pragma once
#include "core/Types.h"
#include "render/VolumetricClouds.h"
#include <string>

namespace hz {
class Config;

enum class LightingMode : i32 {
    // el aspecto del juego usa VertexEmulated; las otras dos quedan para pasadas internas y pruebas
    PerPixel = 0,         // iluminacion por fragmento (Blinn-Phong normalizado + Fresnel)
    PerVertex = 1,        // Gouraud clasico: luz calculada en el vertex shader
    VertexEmulated = 3,   // per-pixel que imita per-vertex (geometry shader + baricentricas)
};

// ColourFilter: filtro de color de la era PS2 (resplandor sin umbral, tintado, desplazado y saturado)
enum class BloomMode : i32 { Off = 0, Legacy = 1, Modern = 2, ColourFilter = 3, Ico = 4, Count };
enum class YCbCrMatrix : i32 { BT601 = 0, BT709 = 1, BT2020 = 2 };
enum class QualityPreset : i32 { Potato = 0, Low = 1, Medium = 2, High = 3, Ultra = 4 };
struct PostSettings {
    BloomMode bloom = BloomMode::Modern;
    float bloomIntensity = 0.06f;      // moderno: mezcla fisica
    float bloomThreshold = 1.2f;       // antiguo: umbral de brillo
    float bloomLegacyIntensity = 0.7f;
    int bloomLegacyPasses = 2;
    float bloomRadius = 1.0f;

    float blurAmount = 0.0f;           // desenfoque global (menus, agua, etc.) 0..1
    bool depthOfField = false;
    float dofFocusDistance = 30.0f;
    float dofRange = 120.0f;
    bool kawaseBlur = false;           // Kawase (rapido) en vez de gaussiano separable

    float exposureBias = 0.0f;         // EV
    float gamma = 2.2f;
    float contrast = 1.0f;
    float saturation = 1.05f;
    float brightness = 0.0f;

    // Espacio de color YCbCr
    bool ycbcrGrading = true;
    YCbCrMatrix ycbcrMatrix = YCbCrMatrix::BT709;
    float lumaGain = 1.0f;
    float lumaOffset = 0.0f;
    float chromaGain = 1.0f;           // saturacion en el dominio de croma
    float cbOffset = 0.0f;             // tinte azul/amarillo
    float crOffset = 0.0f;             // tinte rojo/verde
    bool limitedRange = false;         // rango de TV 16-235
    bool chromaSubsampling = false;    // emula 4:2:0 (look de video)

    // Gradacion "lugubre y fria" (ICO / Shadow of the Colossus): sombras azuladas, luces palidas,
    // menos color en la penumbra, negros levantados y lechosos, medios tonos mas oscuros
    float mood = 0.0f;                 // 0 = apagada, 1 = completa
    float moodCool = 1.0f;             // cuanto azul llevan sombras y medios tonos
    float moodFade = 1.0f;             // negros levantados / luces comprimidas (aspecto lechoso)
    float moodGamma = 1.2f;            // > 1 oscurece los medios tonos
    float moodDesat = 0.35f;           // desaturacion extra en la penumbra

    // Filtro de color PS2 (BloomMode::ColourFilter): la imagen se suma a si misma tintada y
    // desplazada en diagonal unos pixeles, saturando a blanco: halo que chorrea, luces quemadas
    float vcGlow = 0.12f;               // cuanto se suma (0..1)
    float vcTint[3] = {0.52f, 0.57f, 0.66f};  // color del filtro (frio)
    float vcOffset = 2.0f;             // desplazamiento en pixeles de una imagen de 448 lineas
    // Imagen de ICO (BloomMode::Ico), sacada de su ejecutable de PS2 y de los ajustes por fase
    // (object/stagesetting/*.ssb): sin tonemapper ni curva de gamma propia; todo ocurre en color de
    // pantalla de 8 bits. "Post Effect 1": la imagen se funde con una copia desenfocada de si misma
    // tintada (139,136,132)/128 con alfa 40/128 (difusion blanda, no bloom con umbral). "HighLight
    // Color": al final la imagen se redibuja sobre si misma con MODULATE (R,G,B)/128 y la GS recorta
    // en 255, asi que es una ganancia por canal que quema las luces (128 = neutra; exteriores de
    // ICO entre 1,10 y 1,30). El "Feedback Effect" (fotograma anterior a baja resolucion) son los
    // trails, con el peso de su "Motion Blur" (32/128).
    float icoDiffusion = 40.0f / 128.0f;
    float icoTint[3] = {139.0f / 128.0f, 136.0f / 128.0f, 132.0f / 128.0f};
    float icoGain[3] = {149.0f / 128.0f, 149.0f / 128.0f, 140.0f / 128.0f};  // la cascada (taki.ssb)
    // Destello: lo que llega a blanco en la escena (los brillos del sol en el agua, el disco del sol) se
    // extiende en un halo que entra en el filtro PS2 / la imagen de ICO y en los trails. Los bloom clasico y
    // moderno ya lo hacen con su umbral.
    bool glare = true;
    float glareIntensity = 0.08f;
    float glareThreshold = 0.97f;  // luminancia de la escena (0-1) desde la que empieza a brillar: solo lo que ya
                                   // satura (los brillos del sol), no el agua clara de alrededor
    // Trails: la imagen anterior se arrastra sobre la nueva (realimentacion), estelas en las luces
    // y en el movimiento de camara
    bool trails = false;
    float trailPersistence = 0.22f;    // peso de la imagen anterior en cada frame de 30 Hz
    // Reproyeccion de la estela con la profundidad y el movimiento de la camara: 1 = al girar o
    // moverse la camara el paisaje no se arrastra (solo dejan estela lo que se mueve y las luces);
    // 0 = la imagen anterior se queda fija en pantalla (emborronado de camara de la epoca)
    float trailsReproject = 1.0f;
    float trailTint[3] = {0.96f, 0.98f, 1.0f};

    float vignette = 0.25f;
    float chromaticAberration = 0.0f;
    float filmGrain = 0.02f;
    bool dithering = true;
    int posterizeLevels = 0;           // 0 = desactivado (look retro con p.ej. 32)
    bool fxaa = true;
    float sharpen = 0.0f;
};

struct RenderSettings {
    QualityPreset preset = QualityPreset::High;
    LightingMode lighting = LightingMode::VertexEmulated;
    float rimStrength = 0.35f;
    float specularStrength = 1.0f;
    bool psxVertexSnap = false;       // "jitter" de vertices estilo consola de 32 bits
    float psxSnapResolution = 160.0f;
    bool wireframe = false;
    // Texturas de superficie (estilo sexta generacion): terreno por bioma + mallas triplanares
    bool textures = true;
    std::string surfaceTextures = "assets/textures/surfaces.ktx2";
    std::string cardTextures = "assets/textures/cards_hi.ktx2";  // tarjetas importadas a mas resolucion
    std::string skyTexture = "assets/textures/clouds.ktx2";  // atlas de nubes (objetos aparte del cielo)
    float textureAnisotropy = 2.0f;
    // Prelight de vertice (luz horneada en terreno y mallas): oclusion ambiental [0,1] y la parte
    // de ella que tambien oscurece la luz directa (rincones y aleros oscuros incluso al sol)
    float occlusionStrength = 0.85f;
    float occlusionSun = 0.45f;
    int debugPrelit = 0;  // depuracion: 1 = pinta solo el prelight de vertice (r = sol, g = 1 - oclusion)
    float ambientBoost = 1.0f;
    float ambientSaturation = 1.0f;   // color del ambiente de cielo (0 = gris neutro)
    float sunBoost = 1.0f;            // multiplica la luz directa (contraste sol/sombra del prelight)        // >1 levanta las sombras (luz de cielo envolvente, estilo ICO/SotC)   // la consola filtraba bilineal/trilineal sin anisotropia
    // MatFX: escalas globales del reflejo, el relieve y la doble pasada (render.matfx_*)
    float matfxEnv = 1.0f, matfxBump = 1.0f, matfxDual = 1.0f;
    // Bordes suavizados del follaje recortado: ancho del borde en pixeles internos (0 = recorte duro).
    // El nucleo opaco se dibuja con alpha test y una segunda pasada mezcla solo el borde.
    float foliageSoftEdge = 2.0f;
    // Detalle lejano del suelo: donde un pixel cubre al menos estos texeles de las texturas del
    // terreno, cada lectura se funde con el color medio de su capa (sus ultimos mips) y a 1,6 veces
    // ya no se lee. Las manchas de bioma, variantes, roca y mugre se mantienen. 0 = siempre leer.
    float terrainFarTexels = 2.5f;
    // Cache del suelo de biomas (GroundCache): texeles por lado de cada nivel (potencia de 2). 2048
    // da el detalle de las texturas en pantalla; 1024 gasta la cuarta parte de memoria y se ve algo
    // mas blando de cerca. Se lee al arrancar.
    int groundCacheRes = 2048;

    // Rendimiento
    bool vsync = false;
    int maxFps = 0;                   // 0 = sin limite
    int framesInFlight = 2;
    float renderScale = 1.0f;         // resolucion interna (0.5 = la mitad)
    int fixedInternalHeight = 0;      // >0: lineas internas fijas (448 = consola de 128 bits)
    float fovDegrees = 70.0f;

    // Sombras: por defecto "prelight" horneado contra el sol del momento (PrelightShadows), sin
    // pasadas de profundidad; shadowMaps = true vuelve a los mapas en cascada dinamicos
    bool shadows = true;
    bool shadowMaps = false;
    int shadowCascades = 3;
    int shadowResolution = 2048;
    float shadowDistance = 600.0f;
    int pcfQuality = 1;               // 0 = 1 muestra, 1 = 4, 2 = 9

    // Terreno
    float viewDistance = 12000.0f;
    float lodDistanceFactor = 1.5f;   // zonas de detalle (ciudades): mayor = mas detalle
    float terrainErrorPx = 1.5f;      // error de silueta tolerado (pixeles internos): menor = mas detalle
    int terrainTriangleBudget = 24000; // triangulos de terreno en pantalla: se reparten por error de silueta
    float terrainNearFull = 96.0f;    // radio (m) con el terreno a pleno detalle alrededor de la camara
    float terrainLodFade = 0.6f;      // segundos del fundido con tramado entre niveles (0 = corte)
    int maxTerrainNodes = 2048;
    int terrainUploadsPerFrame = 24;

    // Atmosfera
    bool clouds = true;
    bool paintedClouds = false;  // nubes pintadas del cielo (clouds.slang); las volumetricas van aparte
    VolumetricCloudSettings volClouds;  // nubes "volumetricas" al volar alto (render/VolumetricClouds.h)
    float fogDensity = 0.00012f;
    float fogHeightFalloff = 0.0035f;
    bool water = true;
    // Reflejo plano del agua (como los modelos *_ref de ICO): la escena se dibuja reflejada en el plano del
    // agua mas cercana a esta fraccion de la resolucion interna
    bool waterReflections = true;
    float waterReflectionScale = 0.5f;

    PostSettings post;

    void applyPreset(QualityPreset p);
    void applyLook();  // el aspecto del juego (sexta generacion texturizada); el unico estilo
    void load(const Config& cfg);
    void save(Config& cfg) const;
};

const char* toString(LightingMode m);
const char* toString(BloomMode m);
const char* toString(QualityPreset p);
} // namespace hz
