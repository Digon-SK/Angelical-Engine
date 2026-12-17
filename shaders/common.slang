// ---------------------------------------------------------------------------
// Datos comunes del frame + funciones de iluminacion (incluido por todos los shaders 3D)
// Debe coincidir con FrameUniforms en engine/render/Renderer.h
// ---------------------------------------------------------------------------
#pragma once

#define LIGHT_PER_PIXEL 0
#define LIGHT_PER_VERTEX 1
#define LIGHT_VERTEX_EMULATED 3

struct FrameUBO {
    float4x4 viewProj;        // relativo a la camara
    float4x4 view;
    float4x4 proj;
    float4x4 invViewProj;
    float4x4 shadowMatrix[4];
    float4 cascadeSplits;   // distancia de vista al final de cada cascada
    float4 cameraWorld;     // xyz posicion de camara, w = tiempo (s)
    float4 sunDir;          // xyz, w = tamano del disco solar (x el de fabrica, del timecyc)
    float4 moonDir;         // xyz, w = fase lunar
    float4 lightDir;        // luz principal (sol/luna), w = 1 si hay sombras
    float4 lightColor;      // rgb radiancia, w = cascadas activas
    float4 sunColor;        // rgb radiancia solar (cielo), w = visibilidad de estrellas
    float4 ambientSky;      // rgb, w = exposicion
    float4 ambientGround;   // rgb, w = nivel del mar
    float4 fogColor;        // rgb, w = densidad
    float4 fogParams;       // x = caida en altura, y = intensidad inscatter, z = nubes, w = cobertura
    float4 screen;          // xy tamano, zw 1/tamano
    int4 lighting;       // x modo, y bandas cel, z calidad PCF, w snap PSX
    float4 lightingParams;  // x rim, y especular, z resolucion snap, w texel de sombra
    float4 worldMap;        // mapa del mundo: x,z minimos, 1/lado, altura minima
    float4 worldMap2;       // x rango de altura, y = 1 si hay mapa
    float4 calmWater;       // puerto en calma: xz minimos, xz maximos
    float4 skyTop;          // cielo pintado (pantalla, lineal): rgb cenit
    float4 skyMid;          // rgb, w = -
    float4 skyHorizon;      // rgb, w = exposicion total
    float4 skyBand;         // rgb franja del horizonte (= niebla), w = opacidad de las nubes
    float4 cloudLit;        // rgb nube al sol
    float4 cloudShade;      // rgb panza de la nube
    float4 volCloudLit;     // nubes volumetricas (timecyc): rgb x la luz del sol
    float4 volCloudShade;   // rgb x el relleno del cielo en su sombra
    float4 underwater;      // x = camara bajo el agua, y = superficie sobre la camara (m), z = densidad del agua (1/m)
    float4 prelight[4];     // sombras prelight (nivel*2 + hueco): xz esquina relativa a la camara, z = 1/lado, w = ref - camara.y
    float4 prelightMix;     // x,y peso del hueco 1 de cada nivel, z = activo, w = manchas
    float4 blobs[8];        // manchas bajo los personajes: xyz pies relativos a la camara, w radio
    float4 prelitParams;    // prelight de vertice: x = fuerza de la oclusion ambiental, y = cuanto apaga tambien al sol, w = borde suave del follaje (px)
    float4 groundMask;      // mascara de suelo (Edo): xz minimos, 1/ancho, 1/alto; z = 0: sin mascara
    float4 lightInfo;       // x = luces puntuales, y = noche, z = texeles por pixel donde el suelo empieza a usar sus medias (0 = nunca)
    float4 lights[32];      // por luz: xyz relativa a la camara + radio, rgb color (16 luces)
    float4 waterDeep;       // color del agua (timecyc, pantalla): rgb agua honda
    float4 waterTint;       //   rgb multiplica lo que se ve a traves
    float4 waterReflect;    //   rgb multiplica el reflejo
    float4 reflectInfo;     // reflejo plano del agua: x = 1 en la pasada del reflejo (recorta lo de debajo), y = nivel del plano, z = 1 si hay imagen de reflejo
    float4 groundCache;     // cache del suelo (GroundCache.h): x = 1 / lado del nivel 0 (m), y = niveles, z = 1 / semilado cubierto del nivel 0, w = 1 / texel del nivel 0
    float4 groundCacheOff[8];  // uv de la camara en cada nivel: xy nivel 2k, zw nivel 2k + 1
};
[[vk::binding(0, 0)]] ConstantBuffer<FrameUBO> frame;

// Matrices: se compilan con -matrix-layout-row-major, asi que cada fila de una matriz de Slang es una
// columna de glm (m[3].xyz = traslacion) y se transforma con mul(v, M). Es la misma convencion que
// GLSL con M * v y el SPIR-V sale igual (OpMatrixTimesVector). Los constructores van por filas.

// --- Utilidades (equivalentes de las funciones de GLSL que Slang no trae) ---
// mod de GLSL: x - y * floor(x / y) (fmod trunca hacia cero y cambia de signo con x)
float hzMod(float x, float y) { return x - y * floor(x / y); }
float2 hzMod(float2 x, float y) { return x - y * floor(x / y); }
float3 hzMod(float3 x, float y) { return x - y * floor(x / y); }
// Tamano del nivel 0 de una textura (textureSize de GLSL)
int2 texSize(Sampler2D t) { uint w, h, l; t.GetDimensions(0, w, h, l); return int2(w, h); }
int3 texSize(Sampler2DArray t) { uint w, h, e, l; t.GetDimensions(0, w, h, e, l); return int3(w, h, e); }
// Mascara de suelo: r = perfil del camino pisado, g = hierba, b = humedad, a = semiancho / 16 m
[[vk::binding(12, 0)]] Sampler2D groundMaskTex;
// Ruido de valor precalculado (Renderer.cpp): r = rejilla 256x256 de valores al azar, g = la misma
// desplazada (37, 17). textureGather lee las 4 esquinas de la celda: misma interpolacion que
// valueNoise, con 1 lectura en vez de 4 hashes. Periodo de 256 celdas.
[[vk::binding(13, 0)]] Sampler2D noiseTex;
float tnoise2(float2 p) {
    float2 i = floor(p), f = p - i;
    float2 u = f * f * (3.0 - 2.0 * f);
    float4 g = noiseTex.Gather((hzMod(i, 256.0) + 1.0) / 256.0);
    return lerp(lerp(g.w, g.z, u.x), lerp(g.x, g.y, u.x), u.y);
}
// Atlas de nubes (objetos aparte del cielo): r densidad, g luz (tools/bake_sky.py)
[[vk::binding(7, 0)]] Sampler2D skyClouds;

// Mapa del mundo: rgb color de suelo (pantalla) + a = bioma; r = altura, g = nivel del agua
[[vk::binding(4, 0)]] Sampler2D mapColorTex;
[[vk::binding(5, 0)]] Sampler2D mapHeightTex;
float2 mapUV(float2 worldXZ) { return (worldXZ - frame.worldMap.xy) * frame.worldMap.z; }
float mapTerrainHeight(float2 worldXZ) { return frame.worldMap.w + mapHeightTex.SampleLevel(mapUV(worldXZ), 0.0).r * frame.worldMap2.x; }
float mapWaterLevel(float2 worldXZ) {
    float2 uv = mapUV(worldXZ);
    int2 sz = texSize(mapHeightTex);
    int2 t = clamp(int2(uv * float2(sz)), int2(0), sz - 1);
    return frame.worldMap.w + mapHeightTex.Load(int3(t, 0)).g * frame.worldMap2.x;
}
// Semilado de la rejilla de agua de los rios alrededor de la camara (Renderer.cpp: celdas x separacion / 2)
#define RIVER_WINDOW_HALF 1600.0
// Nivel del agua bilineal (rios: baja suave a lo largo del cauce)
float mapWaterLevelSmooth(float2 worldXZ) { return frame.worldMap.w + mapHeightTex.SampleLevel(mapUV(worldXZ), 0.0).g * frame.worldMap2.x; }
// Texel de la franja de un rio: bit bajo del nivel del agua (tools/japan_rivers.py)
bool mapIsRiver(float2 worldXZ) {
    float2 uv = mapUV(worldXZ);
    int2 sz = texSize(mapHeightTex);
    int2 t = clamp(int2(uv * float2(sz)), int2(0), sz - 1);
    return (uint(mapHeightTex.Load(int3(t, 0)).g * 65535.0 + 0.5) & 1u) != 0u;
}
// Texturas de superficie (assets/textures/surfaces.ktx2): array RGBA (rgb color sRGB, a = altura)
[[vk::binding(6, 0)]] Sampler2DArray surfaceTex;
#define TEX_GRASS 0
#define TEX_DRYGRASS 1
#define TEX_DIRT 2
#define TEX_SAND 3
#define TEX_ROCK 4
#define TEX_STRATA 5
#define TEX_LIMESTONE 6
#define TEX_SNOW 7
#define TEX_BASALT 8
#define TEX_FOREST 9
#define TEX_MOSS 10
#define TEX_MUD 11
#define TEX_CORAL 12
#define TEX_BARK 13
#define TEX_LEAVES 14
#define TEX_NEEDLES 15
#define TEX_BRICK 16
#define TEX_FLOWERS 17
#define TEX_ASHRED 18
#define TEX_CLOTH 19
#define TEX_WOOD 20
#define TEX_KAWARA 32
#define TEX_PLASTER 33
#define TEX_ISHIGAKI 35
#define TEX_STREET 39
// variantes de capas de suelo y roca (tools/bake_textures.py, VARIANTS)
#define TEX_GRASS2 40
#define TEX_GRASS3 41
#define TEX_DRYGRASS2 42
#define TEX_DIRT2 43
#define TEX_SAND2 44
#define TEX_ROCK2 45
#define TEX_ROCK3 46
#define TEX_FOREST2 47
#define TEX_MOSS2 48
#define TEX_MUD2 49
#define TEX_BASALT2 50
#define TEX_STREET2 51
// capas nuevas (estudio de juegos de la epoca: rasgos grandes, vetas, estratos, grietas)
#define TEX_ROCKFLOW 52
#define TEX_CLIFFBAND 53
#define TEX_CRACKED 54
#define TEX_MEADOW 55
// suelos propios de bioma (el Japon de los mitos, docs/guia_texturas.md)
#define TEX_SNOWPATCH 56
#define TEX_BAMBOOLEAF 57
#define TEX_MAPLELEAF 58
#define TEX_PETALGRASS 59
#define TEX_VOLCANICASH 60
#define TEX_SUGICARD 61    // desde aqui, tarjetas de los arboles de bosque (no se repiten: sin muestreo estocastico)
bool texturesOn() { return frame.worldMap2.z > 0.5; }
// Media de una capa (ultimo mip, 1x1): color medio y relieve medio
float4 surfaceMean4(int layer) { return surfaceTex.SampleLevel(float3(0.5, 0.5, float(layer)), 16.0); }
// Detalle lejano del terreno (terrain.slang): 0 = texturas normales, 1 = cada lectura de textura vale
// la media de su capa (lo que daria el mip mas pequeno) sin leerla. Lo fija el terreno segun la
// distancia; las mallas lo dejan en 0. En la variante TERRAIN_FAR (nodos enteros mas alla de esa
// distancia) es una constante: el compilador quita todo el muestreo y el shader usa muchos menos
// registros, asi que la GPU mantiene mas pixeles en vuelo.
#ifdef TERRAIN_FAR
static const float gFarK = 1.0;
#else
static float gFarK = 0.0;
#endif
// Distancia del pixel de terreno a la camara (0 en las mallas): las texturas de baldosa mayor que
// la del suelo (roca de 9 m, cortados de 14 m) tienen texeles mas grandes y conservan detalle hasta
// mas lejos, asi que pasan a su media a una distancia proporcional a su baldosa
static float gFarDist = 0.0;
float farKTile(float tile) {
    if (gFarDist <= 0.0 || frame.lightInfo.z <= 0.0) return 0.0;
    const float d0 = frame.lightInfo.z * max(tile / 5.0, 1.0);
    return smoothstep(d0, d0 * 1.6, gFarDist);
}
float4 surfaceSampleTiled(float2 uv, int layer) {
    if (gFarK >= 1.0) return surfaceMean4(layer);
    float4 c = surfaceTex.Sample(float3(uv, float(layer)));
    return gFarK > 0.0 ? lerp(c, surfaceMean4(layer), gFarK) : c;
}
#ifdef HZ_FRAGMENT
// Mosaico estocastico (Heitz y Neyret 2018, con la rejilla triangular de Mikkelsen): el plano se
// divide en hexagonos y cada uno lee la textura con un desplazamiento aleatorio. En cada pixel se
// mezclan los 3 vecinos con pesos afilados por el relieve de la textura (canal a), y la mezcla
// conserva el contraste (varianza) respecto a la media. Asi la repeticion no forma rejilla.
// Sin giro: la luz rasante horneada en las texturas sigue viniendo del mismo lado.
float2 stochHash(int2 v) {
    uint n = uint(v.x) * 1597334673u ^ uint(v.y) * 3812015801u;
    n = (n ^ (n >> 16)) * 2246822519u;
    n ^= n >> 13;
    return float2(float(n & 0xffffu), float(n >> 16)) / 65535.0;
}
float4 surfaceSampleStochastic(float2 uv, int layer) {
    float2 dx = ddx(uv), dy = ddy(uv);
    // En cuanto el pixel cubre dos texeles (a unos 25 m), la repeticion ya no se lee entre
    // las variantes y la mugre del mundo: una sola lectura en vez de cuatro. Las tres lecturas
    // desplazadas quedan para el suelo que se ve de cerca, donde se notaria el mosaico.
    {
        const float ts = float(texSize(surfaceTex).x);
        if (min(dot(dx, dx), dot(dy, dy)) * ts * ts > 4.0) return surfaceTex.SampleGrad(float3(uv, float(layer)), dx, dy);
    }
    const float2x2 toSkew = float2x2(1.0, 0.0, -0.57735027, 1.15470054);
    float2 sk = mul(uv * 3.4641016, toSkew);
    int2 b = int2(floor(sk));
    float3 t = float3(frac(sk), 0.0);
    t.z = 1.0 - t.x - t.y;
    float3 w;
    int2 v1, v2, v3;
    if (t.z > 0.0) {
        w = float3(t.z, t.y, t.x);
        v1 = b; v2 = b + int2(0, 1); v3 = b + int2(1, 0);
    } else {
        w = float3(-t.z, 1.0 - t.y, 1.0 - t.x);
        v1 = b + int2(1, 1); v2 = b + int2(1, 0); v3 = b + int2(0, 1);
    }
    float L = float(layer);
    float4 c1 = surfaceTex.SampleGrad(float3(uv + stochHash(v1), L), dx, dy);
    float4 c2 = surfaceTex.SampleGrad(float3(uv + stochHash(v2), L), dx, dy);
    float4 c3 = surfaceTex.SampleGrad(float3(uv + stochHash(v3), L), dx, dy);
    w *= float3(0.4) + float3(c1.a, c2.a, c3.a);  // el relieve alto gana: costuras que siguen piedras y matas
    w = pow(w, float3(4.0));
    w /= w.x + w.y + w.z;
    float4 m = surfaceTex.SampleLevel(float3(0.5, 0.5, L), 16.0);
    float4 c = c1 * w.x + c2 * w.y + c3 * w.z;
    return clamp(m + (c - m) * lerp(1.0, rsqrt(dot(w, w)), 0.8), 0.0, 1.0);
}
// Capas "naturales" (suelos, roca, nieve...): estocasticas. Las de patron regular (tejas, ladrillo,
// tablas, sillares, tela, hojas) se quedan en mosaico normal: desplazarlas rompería sus hileras.
bool stochasticLayer(int l) { return l <= TEX_CORAL || l == TEX_FLOWERS || l == TEX_ASHRED || (l >= TEX_STREET && l < TEX_SUGICARD); }
// k = cuanto vale ya la media de la capa (detalle lejano del terreno)
float4 surfaceSampleK(float2 uv, int layer, float k) {
    if (k >= 1.0) return surfaceMean4(layer);
    float4 c = stochasticLayer(layer) ? surfaceSampleStochastic(uv, layer) : surfaceTex.Sample(float3(uv, float(layer)));
    return k > 0.0 ? lerp(c, surfaceMean4(layer), k) : c;
}
float4 surfaceSample(float2 uv, int layer) { return surfaceSampleK(uv, layer, gFarK); }
#else
float4 surfaceSample(float2 uv, int layer) { return surfaceSampleTiled(uv, layer); }
float4 surfaceSampleK(float2 uv, int layer, float k) { return surfaceSampleTiled(uv, layer); }
#endif
// Proyeccion triplanar (pesos afilados: transiciones cortas entre planos, como en la epoca)
float4 triplanar(float3 p, float3 n, int layer, float tile) {
    const float k = farKTile(tile);
    if (k >= 1.0) return surfaceMean4(layer);  // (los pesos suman 1)
    float3 w = pow(abs(n), float3(4.0));
    w /= max(w.x + w.y + w.z, 1e-4);
    float4 c = float4(0.0);
    if (w.x > 0.01) c += surfaceSampleK(p.zy / tile, layer, k) * w.x;
    if (w.y > 0.01) c += surfaceSampleK(p.xz / tile, layer, k) * w.y;
    if (w.z > 0.01) c += surfaceSampleK(p.xy / tile, layer, k) * w.z;
    return c;
}
// Mugre a gran escala (estilo ICO): manchas de humedad y hollin de varios metros que rompen la
// repeticion de la textura, mas churretones verticales en los muros. Ruido de valor 3D en el
// mundo (cada edificio y cada ladera sale distinto). k = intensidad.
float hzHash3(float3 p) {
    uint3 q = uint3(int3(floor(p)) + 32768);
    uint n = q.x * 73856093u ^ q.y * 19349663u ^ q.z * 83492791u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return float(n & 0xffffu) / 65535.0;
}
// Ruido 3D con la rejilla precalculada: la capa z+1 esta en g, desplazada (37, 17) (Renderer.cpp)
float vnoise3(float3 p) {
    float3 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    float2 c = (hzMod(i.xy + float2(37.0, 17.0) * i.z, 256.0) + 1.0) / 256.0;
    float4 a = noiseTex.Gather(c), b = noiseTex.GatherGreen(c);
    float4 m = lerp(a, b, f.z);
    return lerp(lerp(m.w, m.z, f.x), lerp(m.x, m.y, f.x), f.y);
}
float3 macroGrime(float3 albedo, float3 world, float3 N, float k) {
    float3 wp = world + 0.37;  // (lejos de los enteros: sin lineas en suelos y muros alineados)
    float n = vnoise3(wp / 9.0) * 0.65 + vnoise3(wp / 2.7) * 0.35;
    float f = lerp(0.62, 1.15, smoothstep(0.2, 0.8, n));
    // churretones: ruido muy estirado en vertical sobre la coordenada a lo largo del muro
    float vert = 1.0 - smoothstep(0.35, 0.75, abs(N.y));
    if (vert > 0.0) {
        float2 t = normalize(float2(N.z, -N.x) + float2(1e-4));
        float u = dot(wp.xz, t);
        float s = vnoise3(float3(u * 2.2, wp.y * 0.12, 0.5));
        f *= 1.0 - 0.38 * vert * smoothstep(0.5, 0.85, s);
    }
    float3 dirty = albedo * f;
    // lo mas sucio tira a pardo verdoso (humedad, hollin); lo lavado, a gris
    dirty = lerp(dirty, dirty * float3(0.9, 0.95, 0.78), smoothstep(0.5, 0.2, n) * 0.6);
    return lerp(albedo, dirty, k);
}

// Color medio de una capa (ultimo mip, 1x1): para usar la textura como detalle sobre el color de vertice
// Tarjetas de alta resolucion (assets/textures/cards_hi.ktx2): copia a mas resolucion de las
// ultimas capas del array principal (las de los pinos importados). Sin archivo es 1x1 y se usa el
// principal. La media (surfaceMean) sigue saliendo del principal: es la misma imagen.
[[vk::binding(11, 0)]] Sampler2DArray cardHiTex;
float4 cardSample(float2 uv, int layer) {
    const int3 hs = texSize(cardHiTex);
    const int first = texSize(surfaceTex).z - hs.z;
    if (hs.x > 1 && layer >= first) return cardHiTex.Sample(float3(uv, float(layer - first)));
    return surfaceSample(uv, layer);
}
float3 surfaceMean(int layer) { return surfaceMean4(layer).rgb; }

// Textura de suelo de cada bioma (ids de engine/world/WorldMap.h)
int biomeGroundLayer(int b) {
    switch (b) {
    case 0: return TEX_SAND;        // fondo marino
    case 2: case 3: return TEX_FOREST;                   // cedros, hayas: agujas, hojas y musgo
    case 7: return TEX_BAMBOOLEAF;  // bambusal: hojas largas y palidas
    case 17: return TEX_MAPLELEAF;  // otono: alfombra de hojas de arce
    case 21: return TEX_PETALGRASS; // valle de cerezos: petalos sobre la hierba
    case 4: case 10: case 11: return TEX_MOSS;           // boreal, cedros milenarios, mar de arboles
    case 5: case 14: case 19: return TEX_DRYGRASS;       // alpino, humedal, susuki
    case 6: return TEX_VOLCANICASH; // arena negra y escoria
    case 9: return TEX_MUD;         // manglar
    case 12: case 18: return TEX_SAND;                    // dunas, pinar costero
    case 15: return TEX_SNOW;       // arboles de escarcha
    case 16: return TEX_FLOWERS;    // campos de flores
    case 20: return TEX_ASHRED;     // infiernos (azufre, barro rojo)
    case 22: return TEX_STREET;     // ciudad de Edo: tierra apisonada
    case 23: return TEX_MEADOW;     // pradera
    case 24: case 25: return TEX_FOREST; // bosque mixto, laurisilva: hojarasca
    default: return TEX_GRASS;      // templado, subtropical, karst
    }
}

int mapBiome(float2 worldXZ) {
    float2 uv = mapUV(worldXZ);
    int2 sz = texSize(mapColorTex);
    int2 t = clamp(int2(uv * float2(sz)), int2(0), sz - 1);
    return int(mapColorTex.Load(int3(t, 0)).a * 255.0 + 0.5);
}

static const float PI = 3.14159265359;


float3 decodeOct(float2 o) {
    float3 n = float3(o.x, 1.0 - abs(o.x) - abs(o.y), o.y);
    if (n.y < 0.0) {
        float2 s = float2(n.x >= 0.0 ? 1.0 : -1.0, n.z >= 0.0 ? 1.0 : -1.0);
        n.xz = (1.0 - abs(n.zx)) * s;
    }
    return normalize(n);
}

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}
float hash13(float3 p3) {
    p3 = frac(p3 * 0.1031);
    p3 += dot(p3, p3.zyx + 31.32);
    return frac((p3.x + p3.y) * p3.z);
}
float valueNoise(float2 p) {
    float2 i = floor(p), f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash12(i), hash12(i + float2(1, 0)), u.x), lerp(hash12(i + float2(0, 1)), hash12(i + float2(1, 1)), u.x), u.y);
}

// Variantes de cada capa de suelo/roca: (variante A, variante B), -1 = ninguna
int2 groundVariants(int l) {
    switch (l) {
    case TEX_GRASS: return int2(TEX_MEADOW, TEX_GRASS3);     // praderas casi lisas + calvas secas
    case TEX_DRYGRASS: return int2(TEX_DRYGRASS2, TEX_GRASS3);
    case TEX_DIRT: return int2(TEX_DIRT2, TEX_CRACKED);
    case TEX_ASHRED: return int2(TEX_CRACKED, -1);            // barro seco agrietado en los infiernos
    case TEX_ROCKFLOW: return int2(TEX_ROCK2, -1);
    case TEX_CLIFFBAND: return int2(TEX_ROCK, TEX_ROCKFLOW);   // paredes: estratos, granito, vetas
    case TEX_SNOW: return int2(TEX_SNOWPATCH, -1);
    case TEX_BAMBOOLEAF: return int2(TEX_FOREST, -1);
    case TEX_MAPLELEAF: return int2(TEX_FOREST2, -1);
    case TEX_PETALGRASS: return int2(TEX_GRASS, TEX_MEADOW);
    case TEX_VOLCANICASH: return int2(TEX_BASALT2, -1);
    case TEX_SAND: return int2(TEX_SAND2, -1);
    case TEX_ROCK: return int2(TEX_ROCK2, TEX_ROCK3);
    case TEX_STRATA: return int2(-1, TEX_ROCK3);
    case TEX_FOREST: return int2(TEX_FOREST2, TEX_MOSS);
    case TEX_MOSS: return int2(TEX_MOSS2, TEX_GRASS2);
    case TEX_MUD: return int2(TEX_MUD2, TEX_MOSS2);
    case TEX_BASALT: return int2(TEX_BASALT2, -1);
    case TEX_STREET: return int2(TEX_STREET2, TEX_DIRT);
    default: return int2(-1);
    }
}
// Suelo variado: manchas del mundo (20-80 m, bordes irregulares) eligen entre la capa base y sus
// dos variantes; en el borde se mezclan dos capas por altura (la de mas relieve "gana"). Asi el
// mismo bioma no es una sola textura repetida, y como mucho se leen 2 capas por pixel.
// variantPick: capas l0 -> l1 y fraccion t de l1. 'q' = posicion en el mundo (m) con semilla.
float variantPick(float2 q, int l, out int l0, out int l1) {
    int2 v = groundVariants(l);
    if (texSize(surfaceTex).z <= TEX_VOLCANICASH) v = int2(-1);  // archivo de texturas antiguo
    float pa = tnoise2(q * 0.019) * 0.6 + tnoise2(q * 0.071 + 3.7) * 0.3 + tnoise2(q * 0.23) * 0.1;
    float pb = tnoise2(q * 0.013 + 51.3) * 0.65 + tnoise2(q * 0.053 + 9.1) * 0.25 + tnoise2(q * 0.19 + 2.2) * 0.1;
    float a = v.x >= 0 ? smoothstep(0.50, 0.60, pa) : 0.0;
    float b = v.y >= 0 ? smoothstep(0.56, 0.66, pb) : 0.0;
    if (b > 0.0) {  // la mancha B se pinta encima de la base o de la A
        l0 = a >= 0.5 ? v.x : l;
        l1 = v.y;
        return b;
    }
    l0 = l;
    l1 = v.x;
    return a;
}
float variantBlend(float t, float h0, float h1) { return smoothstep(0.35, 0.65, lerp(-0.3, 1.3, t) + (h1 - h0) * 0.3); }
// Devuelve el color y, en 'mean', la media de la mezcla (para el detalle relativo)
float4 surfaceVaried(float2 uv, float2 q, int l, out float3 mean) {
    int l0, l1;
    float t = variantPick(q, l, l0, l1);
    if (t <= 0.0) { mean = surfaceMean(l0); return surfaceSample(uv, l0); }
    float4 c1 = surfaceSample(uv + float2(0.37, 0.61), l1);
    if (t >= 1.0) { mean = surfaceMean(l1); return c1; }
    float4 c0 = surfaceSample(uv, l0);
    float k = variantBlend(t, c0.a, c1.a);
    mean = lerp(surfaceMean(l0), surfaceMean(l1), k);
    return lerp(c0, c1, k);
}
// Paredes: solo las dos proyecciones laterales, con mosaico anisotropo (estratos estirados a lo
// largo de la pared, como las texturas de acantilado de la epoca)
float4 sidePlanar(float3 p, float3 n, int layer, float2 tile) {
    const float k = farKTile(max(tile.x, tile.y));
    if (k >= 1.0) return surfaceMean4(layer);
    float2 w = pow(abs(n.xz), float2(4.0));
    w /= max(w.x + w.y, 1e-4);
    float4 c = float4(0.0);
    if (w.x > 0.01) c += surfaceSampleK(float2(p.z, -p.y) / tile, layer, k) * w.x;
    if (w.y > 0.01) c += surfaceSampleK(float2(p.x, -p.y) / tile, layer, k) * w.y;
    return c;
}
float4 cliffVaried(float3 p, float3 n, float2 tile, float2 q, out float3 mean) {
    int l0, l1;
    float t = variantPick(q, TEX_CLIFFBAND, l0, l1);
    if (t <= 0.0) { mean = surfaceMean(l0); return sidePlanar(p, n, l0, tile); }
    float4 c1 = sidePlanar(p + float3(7.1, 2.3, 4.9), n, l1, tile);
    if (t >= 1.0) { mean = surfaceMean(l1); return c1; }
    float4 c0 = sidePlanar(p, n, l0, tile);
    float k = variantBlend(t, c0.a, c1.a);
    mean = lerp(surfaceMean(l0), surfaceMean(l1), k);
    return lerp(c0, c1, k);
}
float4 triplanarVaried(float3 p, float3 n, int l, float tile, float2 q) {
    int l0, l1;
    float t = variantPick(q, l, l0, l1);
    if (t <= 0.0) return triplanar(p, n, l0, tile);
    float4 c1 = triplanar(p + float3(3.7, 1.9, 5.3), n, l1, tile);
    if (t >= 1.0) return c1;
    float4 c0 = triplanar(p, n, l0, tile);
    return lerp(c0, c1, variantBlend(t, c0.a, c1.a));
}

// "Jitter" de vertices al estilo de las consolas de 32 bits: ajusta la posicion en pantalla
// a una rejilla de baja resolucion.
float4 psxSnap(float4 clip) {
    if (frame.lighting.w == 0) return clip;
    float2 res = float2(frame.lightingParams.z * frame.screen.x / frame.screen.y, frame.lightingParams.z);
    float2 ndc = clip.xy / clip.w;
    ndc = floor(ndc * res + 0.5) / res;
    return float4(ndc * clip.w, clip.zw);
}

// --- Iluminacion -----------------------------------------------------------
struct LightResult {
    float3 diffuse;   // se multiplica por el albedo
    float3 specular;
};

// Blinn-Phong normalizado por energia + Fresnel de Schlick
LightResult evalDirectional(float3 N, float3 V, float3 L, float3 radiance, float roughness, float specStrength) {
    LightResult r;
    float NdotL = max(dot(N, L), 0.0);
    float3 H = normalize(L + V);
    float NdotH = max(dot(N, H), 0.0);
    float shininess = 2.0 / max(roughness * roughness * roughness * roughness, 1e-4) - 2.0;
    float norm = (shininess + 8.0) / (8.0 * PI);
    float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
    r.diffuse = radiance * NdotL;
    r.specular = radiance * (norm * pow(NdotH, shininess) * fresnel * NdotL * specStrength);
    return r;
}

float3 ambientLight(float3 N) {
    float up = N.y * 0.5 + 0.5;
    return lerp(frame.ambientGround.rgb, frame.ambientSky.rgb, up);
}

// --- Sombras en cascada ------------------------------------------------------
#ifdef USE_SHADOWS
[[vk::binding(1, 0)]] Sampler2DArrayShadow shadowMap;

float sampleCascade(int c, float3 pos, float3 N) {
    float texel = frame.lightingParams.w;
    // offset por normal: elimina el "acne" sin peter-panning exagerado
    float scale = 1.0 + float(c) * 1.5;
    float4 p = mul(float4(pos + N * (0.04 * scale), 1.0), frame.shadowMatrix[c]);
    float3 uvz = p.xyz / p.w;
    float2 uv = uvz.xy * 0.5 + 0.5;
    if (any((uv < float2(0.0))) || any((uv > float2(1.0))) || uvz.z > 1.0) return 1.0;
    float z = uvz.z - 0.0008 * scale;
    int q = frame.lighting.z;
    if (q == 0) return shadowMap.SampleCmp(float3(uv, float(c)), z);
    float sum = 0.0;
    if (q == 1) {
        // 4 muestras con filtrado bilineal de hardware = 16 texeles efectivos
        sum += shadowMap.SampleCmp(float3(uv + float2(-0.5, -0.5) * texel, float(c)), z);
        sum += shadowMap.SampleCmp(float3(uv + float2(0.5, -0.5) * texel, float(c)), z);
        sum += shadowMap.SampleCmp(float3(uv + float2(-0.5, 0.5) * texel, float(c)), z);
        sum += shadowMap.SampleCmp(float3(uv + float2(0.5, 0.5) * texel, float(c)), z);
        return sum * 0.25;
    }
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) sum += shadowMap.SampleCmp(float3(uv + float2(x, y) * texel, float(c)), z);
    return sum / 9.0;
}

// Una muestra de sombra (comparacion bilineal de hardware) en la cascada que toca, sin mezcla
float shadowTap(float3 pos, float3 N, float viewDepth) {
    int count = int(frame.lightColor.w);
    for (int c = 0; c < count; ++c) {
        if (viewDepth < frame.cascadeSplits[c]) {
            float scale = 1.0 + float(c) * 1.5;
            float4 p = mul(float4(pos + N * (0.04 * scale), 1.0), frame.shadowMatrix[c]);
            float3 uvz = p.xyz / p.w;
            float2 uv = uvz.xy * 0.5 + 0.5;
            if (any((uv < float2(0.0))) || any((uv > float2(1.0))) || uvz.z > 1.0) return 1.0;
            return shadowMap.SampleCmp(float3(uv, float(c)), uvz.z - 0.0008 * scale);

        }
    }
    return 1.0;
}

// Sombra con aspecto de prelight (luz horneada en los colores de vertice, como en los juegos de
// PS2): la sombra no se lee en cada pixel sino en los nudos de una rejilla del mundo de 1 m sobre la
// superficie, y se interpola entre ellos como un color de vertice (Gouraud). Cada nudo promedia la
// zona que lo rodea (como al hornear un vertice): los objetos finos dejan una mancha suave en vez de
// perderse. Resultado: bordes blandos en bloques que siguen la rejilla y oscurecimiento en la base
// de muros y objetos (los nudos que caen dentro o debajo de otra geometria quedan en sombra).
float shadowPrelit(float3 rel, float3 N, float viewDepth) {
    if (frame.lightDir.w < 0.5) return 1.0;
    const float S = 1.0;
    float3 wp = rel + frame.cameraWorld.xyz;
    float3 an = abs(N);
    float3 ax, ay, az;  // ejes del plano de la rejilla y eje dominante de la normal
    if (an.y >= an.x && an.y >= an.z) { ax = float3(1, 0, 0); ay = float3(0, 0, 1); az = float3(0, 1, 0); }
    else if (an.x >= an.z) { ax = float3(0, 0, 1); ay = float3(0, 1, 0); az = float3(1, 0, 0); }
    else { ax = float3(1, 0, 0); ay = float3(0, 1, 0); az = float3(0, 0, 1); }
    float nz = dot(N, az);
    // ejes de la rejilla llevados al plano tangente (los nudos quedan sobre la superficie)
    float3 tx = ax - az * (dot(N, ax) / nz), ty = ay - az * (dot(N, ay) / nz);
    float2 g = float2(dot(wp, ax), dot(wp, ay)) / S;
    float2 g0 = floor(g), f = g - g0;
    const float r = 0.36 * S;
    float s[4];
    for (int i = 0; i < 4; ++i) {
        float2 dl = (g0 + float2(i & 1, i >> 1) - g) * S;
        float3 node = rel + tx * dl.x + ty * dl.y;
        s[i] = 0.25 * (shadowTap(node + tx * r + ty * r, N, viewDepth) + shadowTap(node - tx * r + ty * r, N, viewDepth) +
                       shadowTap(node + tx * r - ty * r, N, viewDepth) + shadowTap(node - tx * r - ty * r, N, viewDepth));
    }
    return lerp(lerp(s[0], s[1], f.x), lerp(s[2], s[3], f.x), f.y);
}

float shadowFactor(float3 pos, float3 N, float viewDepth) {
    if (frame.lightDir.w < 0.5) return 1.0;
    int count = int(frame.lightColor.w);
    for (int c = 0; c < count; ++c) {
        if (viewDepth < frame.cascadeSplits[c]) {
            float s = sampleCascade(c, pos, N);
            // mezcla suave con la siguiente cascada en el ultimo 10%
            float fadeStart = frame.cascadeSplits[c] * 0.9;
            if (viewDepth > fadeStart) {
                float t = (viewDepth - fadeStart) / (frame.cascadeSplits[c] - fadeStart);
                float next = (c + 1 < count) ? sampleCascade(c + 1, pos, N) : 1.0;
                s = lerp(s, next, t);
            }
            return s;
        }
    }
    return 1.0;
}
#endif

// --- Sombras prelight horneadas por hora (engine/render/PrelightShadows.cpp) ---------------------
// Cada texel guarda la "altura de luz": por debajo de ella el punto no ve el sol. Una muestra por
// capa (filtrado bilineal = bordes blandos en bloques de 2 m, como un prelight de vertices) y las
// dos versiones de cada nivel se funden mientras el sol avanza.
[[vk::binding(8, 0)]] Sampler2DArray prelightTex;

// 1 = luz, 0 = sombra; -1 si la capa no cubre el punto
float prelightLayer(int layer, float3 p, float soft, float bias) {
    float4 P = frame.prelight[layer];
    if (P.z <= 0.0) return -1.0;
    float2 uv = (p.xz - P.xy) * P.z;
    if (any((uv < float2(0.0))) || any((uv > float2(1.0)))) return -1.0;
    float lit = prelightTex.SampleLevel(float3(uv, float(layer)), 0.0).r + P.w;
    float s = smoothstep(lit - soft, lit + soft, p.y + bias);
    // fundido hacia el borde de la capa (alli manda la otra o no hay sombra)
    float2 e = min(uv, 1.0 - uv);
    float edge = smoothstep(0.0, 0.06, min(e.x, e.y));
    return lerp(1.0, s, edge);
}
float prelightLevel(int level, float3 p, float soft, float bias) {
    float a = prelightLayer(level * 2, p, soft, bias), b = prelightLayer(level * 2 + 1, p, soft, bias);
    float w = level == 0 ? frame.prelightMix.x : frame.prelightMix.y;
    if (a < 0.0 && b < 0.0) return 1.0;
    if (a < 0.0) return b;
    if (b < 0.0) return a;
    return lerp(a, b, w);
}
// Oclusion del cielo a ras de suelo (canal g): pie de muros, bajo aleros y copas, gargantas
float prelightOccLayer(int layer, float3 p) {
    float4 P = frame.prelight[layer];
    if (P.z <= 0.0) return -1.0;
    float2 uv = (p.xz - P.xy) * P.z;
    if (any((uv < float2(0.0))) || any((uv > float2(1.0)))) return -1.0;
    float2 e = min(uv, 1.0 - uv);
    return prelightTex.SampleLevel(float3(uv, float(layer)), 0.0).g * smoothstep(0.0, 0.06, min(e.x, e.y));
}
float prelightOccLevel(int level, float3 p) {
    float a = prelightOccLayer(level * 2, p), b = prelightOccLayer(level * 2 + 1, p);
    float w = level == 0 ? frame.prelightMix.x : frame.prelightMix.y;
    if (a < 0.0 && b < 0.0) return 0.0;
    if (a < 0.0) return b;
    if (b < 0.0) return a;
    return lerp(a, b, w);
}
float prelightSky(float3 rel) {
    if (frame.prelightMix.z < 0.5) return 0.0;
    return max(prelightOccLevel(0, rel), prelightOccLevel(1, rel) * 0.75);
}

// Manchas bajo los personajes: disco en el suelo proyectado segun la luz (sombra de PS2)
float blobShadows(float3 rel) {
    int n = int(frame.prelightMix.w);
    if (n == 0) return 1.0;
    float3 L = frame.lightDir.xyz;
    float s = 1.0;
    for (int i = 0; i < 8; ++i) {
        if (i >= n) break;
        float4 B = frame.blobs[i];
        float dy = rel.y - B.y;
        if (dy > 1.2 || dy < -2.0) continue;
        float2 q = rel.xz - L.xz * (dy / max(L.y, 0.25)) - B.xz;  // el punto llevado al plano de los pies
        // el personaje (1,8 m) proyecta una mancha alargada en direccion contraria a la luz
        float2 away = -normalize(L.xz + float2(1e-4));
        float stretch = clamp(0.9 / max(L.y, 0.2), 1.0, 3.0);
        float along = dot(q, away), across = dot(q, float2(-away.y, away.x));
        along = along > 0.0 ? along / stretch : along;
        float d = length(float2(along, across)) / B.w;
        s *= lerp(1.0, 0.35, 1.0 - smoothstep(0.45, 1.0, d));
    }
    return s;
}
// Luz del sol que recibe un punto segun el prelight (sin las manchas de los personajes). Se
// evalua en el VERTEX shader y se interpola por triangulo, como la luz horneada en los colores de
// vertice de la epoca: la sombra sigue la malla y sus bordes salen angulosos.
float prelightSun(float3 rel, float3 N) {
    if (frame.prelightMix.z < 0.5 || frame.lightColor.r + frame.lightColor.g + frame.lightColor.b < 0.002) return 1.0;
    float3 p = rel + N * 0.8;  // fuera de la propia superficie (paredes: el suelo de al lado)
    float s0 = prelightLevel(0, p, 0.25, 0.25);
    float s1 = prelightLevel(1, p, 4.0, 4.0);  // 24 m/texel: margen para no sombrearse a si mismo
    return min(s0, s1);
}
float prelightShadow(float3 rel, float3 N) {
    if (frame.prelightMix.z < 0.5 || frame.lightColor.r + frame.lightColor.g + frame.lightColor.b < 0.002) return 1.0;
    return prelightSun(rel, N) * blobShadows(rel);
}


// --- Niebla por capas del estilo grafico -------------------------------------
// --- Cielo pintado ----------------------------------------------------------
// Los colores del cielo se eligen en pantalla (como un fondo pintado) y se pasan a escena
// deshaciendo la exposicion: el cielo se ve con el tono exacto de la paleta.
float3 displayToScene(float3 y) {
    y = clamp(y, float3(0.0), float3(0.94));  // tope: el resplandor no debe lavar el azul
    return y / max(frame.skyHorizon.w, 1e-4);  // (sin tonemapper: solo se deshace la exposicion)
}

// degradado de 4 tonos: franja blanquecina -> horizonte -> azul vivo -> azul real del cenit
float3 skyGradient(float el) {
    el = max(el, 0.0);
    float3 c = lerp(frame.skyHorizon.rgb, frame.skyMid.rgb, smoothstep(0.0, 0.25, el));
    c = lerp(c, frame.skyTop.rgb, smoothstep(0.2, 0.85, el));
    return lerp(c, frame.skyBand.rgb, smoothstep(0.12, 0.0, el));
}

// resplandor del sol pintado (ancho y suave) y de la luna
float3 skyGlow(float3 dir) {
    float mu = max(dot(dir, frame.sunDir.xyz), 0.0);
    float vis = smoothstep(-0.12, 0.02, frame.sunDir.y);
    float3 sc = lerp(float3(1.0, 0.72, 0.45), float3(1.0, 0.96, 0.86), smoothstep(0.0, 0.35, frame.sunDir.y));
    float3 g = sc * (pow(mu, 8.0) * 0.16 + pow(mu, 90.0) * 0.45) * vis;
    float mm = max(dot(dir, frame.moonDir.xyz), 0.0);
    g += float3(0.35, 0.40, 0.55) * pow(mm, 60.0) * 0.35 * frame.sunColor.w;
    return g;
}

// color del cielo pegado al horizonte en un rumbo: es el color de la niebla (el paisaje lejano se
// funde con el cielo que tiene detras, sin raya)
float3 skyHorizonScene(float3 dir) {
    return displayToScene(skyGradient(clamp(dir.y, 0.0, 0.05)) + skyGlow(normalize(float3(dir.x, max(dir.y, 0.02), dir.z))));
}

// --- Escena sin HDR ---------------------------------------------------------------------------------
// La imagen de la escena es de 8 bits por canal (RGBA8 sRGB), como el framebuffer de PS2: lo que pase
// de blanco se recorta al escribir. Los shaders calculan en unidades de escena (luces del timecyc) y
// al escribir aplican la exposicion de la hora (skyHorizon.w = exposicion x 2^ajuste). El post ya no
// expone ni tiene tonemapper.
// Reflejo plano del agua (Renderer: pasada del reflejo): en esa pasada se recorta todo lo que queda bajo el
// plano del agua con SV_ClipDistance (sin discard: no se pierde la prueba temprana de profundidad)
float reflectClip(float3 rel) {
    return frame.reflectInfo.x > 0.5 ? rel.y + frame.cameraWorld.y - (frame.reflectInfo.y - 0.05) : 1.0;
}
float sceneExposure() { return frame.skyHorizon.w; }
float4 toSceneTarget(float4 c) { return float4(c.rgb * sceneExposure(), c.a); }

// --- Bajo el agua ----------------------------------------------------------------------------------------
// Con la camara bajo la superficie (frame.underwater) todo se ve a traves del agua, con los mismos colores que el
// agua vista desde arriba (water.slang): lo sumergido se tiñe con waterTint y, con la distancia, se cierra hacia el
// color del agua honda con la luz de la hora (waterDeep), el del fondo de la poza. Solo cuenta el tramo del rayo
// que va por debajo de la superficie (lo de arriba, visto por la ventana de la superficie, se cierra hasta ella).
float3 underwaterColor(float3 dir) {
    float3 light = pow(saturate((frame.ambientSky.rgb + frame.lightColor.rgb * 0.25) * sceneExposure()), float3(1.0 / 2.2));
    float3 deep = frame.waterDeep.rgb * max(light.r, max(light.g, light.b));
    // el tono del agua es el que tiene vista desde arriba (water.slang, en el espacio de la pantalla): lo hondo por el
    // tinte de lo sumergido mas el cielo por el tinte del reflejo. Asi sale de como este el agua en el timecyc
    float3 tone = deep * frame.waterTint.rgb + frame.waterReflect.rgb * skyGradient(0.35);
    // mas claro hacia la superficie, mas oscuro hacia el fondo y cuanto mas hondo esta la camara
    tone *= lerp(0.5, 1.2, saturate(dir.y * 0.6 + 0.45)) * lerp(1.0, 0.55, saturate(frame.underwater.y / 12.0));
    return pow(saturate(tone), float3(2.2)) / max(sceneExposure(), 1e-4);
}
float3 applyUnderwater(float3 color, float3 relPos) {
    if (frame.underwater.x < 0.5) return color;
    float dist = length(relPos);
    float3 dir = relPos / max(dist, 1e-4);
    float under = dir.y > 1e-4 ? min(dist, frame.underwater.y / dir.y) : dist;
    color *= lerp(float3(1.0), pow(frame.waterTint.rgb, float3(2.2)), saturate(under * 2.0));
    return lerp(color, underwaterColor(dir), 1.0 - exp(-under * frame.underwater.z));
}

// --- Niebla atmosferica con altura ------------------------------------------
float3 applyFog(float3 color, float3 relPos) {
    float dist = length(relPos);
    float3 dir = relPos / max(dist, 1e-4);
    float camY = frame.cameraWorld.y - frame.ambientGround.w;
    float k = frame.fogParams.x;
    float density = frame.fogColor.w;
    // integral analitica de densidad exponencial en altura a lo largo del rayo
    float fogAmount;
    if (abs(dir.y) > 1e-4) {
        fogAmount = density * exp(-k * camY) * (1.0 - exp(-k * dir.y * dist)) / (k * dir.y);
    } else {
        fogAmount = density * exp(-k * camY) * dist;
    }
    fogAmount = 1.0 - exp(-max(fogAmount, 0.0));
    // Niebla de distancia de dibujo (como en PS2): se cierra del todo antes del limite de dibujo,
    // asi nunca se ve donde acaba el terreno ni como se cargan los trozos lejanos, aunque se vuele alto
    // (desde arriba la niebla en altura casi desaparece).
    float viewDist = frame.fogParams.y;
    float d = saturate((dist - viewDist * 0.3) / (viewDist * 0.58));
    fogAmount = 1.0 - (1.0 - fogAmount) * (1.0 - d * d * (3.0 - 2.0 * d));
    return applyUnderwater(lerp(color, skyHorizonScene(dir), fogAmount), relPos);
}
