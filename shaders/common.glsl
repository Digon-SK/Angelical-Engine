// ---------------------------------------------------------------------------
// Datos comunes del frame + funciones de iluminacion (incluido por todos los shaders 3D)
// Debe coincidir con FrameUniforms en engine/render/Renderer.h
// ---------------------------------------------------------------------------
#ifndef HZ_COMMON_GLSL
#define HZ_COMMON_GLSL

#define LIGHT_PER_PIXEL 0
#define LIGHT_PER_VERTEX 1
#define LIGHT_CEL 2
#define LIGHT_VERTEX_EMULATED 3
#define LIGHT_GRAPHIC 4

layout(set = 0, binding = 0) uniform FrameUBO {
    mat4 viewProj;        // relativo a la camara
    mat4 view;
    mat4 proj;
    mat4 invViewProj;
    mat4 shadowMatrix[4];
    vec4 cascadeSplits;   // distancia de vista al final de cada cascada
    vec4 cameraWorld;     // xyz posicion de camara, w = tiempo (s)
    vec4 sunDir;          // xyz, w = intensidad del disco solar
    vec4 moonDir;         // xyz, w = fase lunar
    vec4 lightDir;        // luz principal (sol/luna), w = 1 si hay sombras
    vec4 lightColor;      // rgb radiancia, w = cascadas activas
    vec4 sunColor;        // rgb radiancia solar (cielo), w = visibilidad de estrellas
    vec4 ambientSky;      // rgb, w = exposicion
    vec4 ambientGround;   // rgb, w = nivel del mar
    vec4 fogColor;        // rgb, w = densidad
    vec4 fogParams;       // x = caida en altura, y = intensidad inscatter, z = nubes, w = cobertura
    vec4 screen;          // xy tamano, zw 1/tamano
    ivec4 lighting;       // x modo, y bandas cel, z calidad PCF, w snap PSX
    vec4 lightingParams;  // x rim, y especular, z resolucion snap, w texel de sombra
    vec4 gSkyTop;         // estilo grafico: rgb cielo alto, w = activo
    vec4 gHorizon;        // rgb horizonte, w = capas de niebla
    vec4 gLight;          // rgb luz plana, w = punteado
    vec4 gShadow;         // rgb tinte de sombra
    vec4 worldMap;        // mapa del mundo: x,z minimos, 1/lado, altura minima
    vec4 worldMap2;       // x rango de altura, y = 1 si hay mapa
    vec4 calmWater;       // puerto en calma: xz minimos, xz maximos
    vec4 skyTop;          // cielo pintado (pantalla, lineal): rgb cenit
    vec4 skyMid;          // rgb, w = tonemapper del post
    vec4 skyHorizon;      // rgb, w = exposicion total
    vec4 skyBand;         // rgb franja del horizonte (= niebla), w = opacidad de las nubes
    vec4 cloudLit;        // rgb nube al sol
    vec4 cloudShade;      // rgb panza de la nube
    vec4 prelight[4];     // sombras prelight (nivel*2 + hueco): xz esquina relativa a la camara, z = 1/lado, w = ref - camara.y
    vec4 prelightMix;     // x,y peso del hueco 1 de cada nivel, z = activo, w = manchas
    vec4 blobs[8];        // manchas bajo los personajes: xyz pies relativos a la camara, w radio
    vec4 prelitParams;    // prelight de vertice: x = fuerza de la oclusion ambiental, y = cuanto apaga tambien al sol, w = borde suave del follaje (px)
    vec4 groundMask;      // mascara de suelo (Edo): xz minimos, 1/ancho, 1/alto; z = 0: sin mascara
    vec4 lightInfo;       // x = luces puntuales, y = noche, z = texeles por pixel donde el suelo empieza a usar sus medias (0 = nunca)
    vec4 lights[32];      // por luz: xyz relativa a la camara + radio, rgb color (16 luces)
} frame;
// Mascara de suelo: r = perfil del camino pisado, g = hierba, b = humedad, a = semiancho / 16 m
layout(set = 0, binding = 12) uniform sampler2D groundMaskTex;
// Ruido de valor precalculado (Renderer.cpp): r = rejilla 256x256 de valores al azar, g = la misma
// desplazada (37, 17). textureGather lee las 4 esquinas de la celda: misma interpolacion que
// valueNoise, con 1 lectura en vez de 4 hashes. Periodo de 256 celdas.
layout(set = 0, binding = 13) uniform sampler2D noiseTex;
float tnoise2(vec2 p) {
    vec2 i = floor(p), f = p - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    vec4 g = textureGather(noiseTex, (mod(i, 256.0) + 1.0) / 256.0, 0);
    return mix(mix(g.w, g.z, u.x), mix(g.x, g.y, u.x), u.y);
}
// Atlas de nubes (objetos aparte del cielo): r densidad, g luz (tools/bake_sky.py)
layout(set = 0, binding = 7) uniform sampler2D skyClouds;

// Mapa del mundo: rgb color de suelo (pantalla) + a = bioma; r = altura, g = nivel del agua
layout(set = 0, binding = 4) uniform sampler2D mapColorTex;
layout(set = 0, binding = 5) uniform sampler2D mapHeightTex;
vec2 mapUV(vec2 worldXZ) { return (worldXZ - frame.worldMap.xy) * frame.worldMap.z; }
float mapTerrainHeight(vec2 worldXZ) { return frame.worldMap.w + textureLod(mapHeightTex, mapUV(worldXZ), 0.0).r * frame.worldMap2.x; }
float mapWaterLevel(vec2 worldXZ) {
    vec2 uv = mapUV(worldXZ);
    ivec2 sz = textureSize(mapHeightTex, 0);
    ivec2 t = clamp(ivec2(uv * vec2(sz)), ivec2(0), sz - 1);
    return frame.worldMap.w + texelFetch(mapHeightTex, t, 0).g * frame.worldMap2.x;
}
// Semilado de la rejilla de agua de los rios alrededor de la camara (Renderer.cpp: celdas x separacion / 2)
#define RIVER_WINDOW_HALF 1600.0
// Nivel del agua bilineal (rios: baja suave a lo largo del cauce)
float mapWaterLevelSmooth(vec2 worldXZ) { return frame.worldMap.w + textureLod(mapHeightTex, mapUV(worldXZ), 0.0).g * frame.worldMap2.x; }
// Texel de la franja de un rio: bit bajo del nivel del agua (tools/japan_rivers.py)
bool mapIsRiver(vec2 worldXZ) {
    vec2 uv = mapUV(worldXZ);
    ivec2 sz = textureSize(mapHeightTex, 0);
    ivec2 t = clamp(ivec2(uv * vec2(sz)), ivec2(0), sz - 1);
    return (uint(texelFetch(mapHeightTex, t, 0).g * 65535.0 + 0.5) & 1u) != 0u;
}
// Texturas de superficie (assets/textures/surfaces.hztex): array RGBA (rgb color sRGB, a = altura)
layout(set = 0, binding = 6) uniform sampler2DArray surfaceTex;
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
vec4 surfaceMean4(int layer) { return textureLod(surfaceTex, vec3(0.5, 0.5, float(layer)), 16.0); }
// Detalle lejano del terreno (terrain.frag): 0 = texturas normales, 1 = cada lectura de textura vale
// la media de su capa (lo que daria el mip mas pequeno) sin leerla. Lo fija el terreno segun la
// distancia; las mallas lo dejan en 0. En la variante TERRAIN_FAR (nodos enteros mas alla de esa
// distancia) es una constante: el compilador quita todo el muestreo y el shader usa muchos menos
// registros, asi que la GPU mantiene mas pixeles en vuelo.
#ifdef TERRAIN_FAR
const float gFarK = 1.0;
#else
float gFarK = 0.0;
#endif
// Distancia del pixel de terreno a la camara (0 en las mallas): las texturas de baldosa mayor que
// la del suelo (roca de 9 m, cortados de 14 m) tienen texeles mas grandes y conservan detalle hasta
// mas lejos, asi que pasan a su media a una distancia proporcional a su baldosa
float gFarDist = 0.0;
float farKTile(float tile) {
    if (gFarDist <= 0.0 || frame.lightInfo.z <= 0.0) return 0.0;
    const float d0 = frame.lightInfo.z * max(tile / 5.0, 1.0);
    return smoothstep(d0, d0 * 1.6, gFarDist);
}
vec4 surfaceSampleTiled(vec2 uv, int layer) {
    if (gFarK >= 1.0) return surfaceMean4(layer);
    vec4 c = texture(surfaceTex, vec3(uv, float(layer)));
    return gFarK > 0.0 ? mix(c, surfaceMean4(layer), gFarK) : c;
}
#ifdef HZ_FRAGMENT
// Mosaico estocastico (Heitz y Neyret 2018, con la rejilla triangular de Mikkelsen): el plano se
// divide en hexagonos y cada uno lee la textura con un desplazamiento aleatorio. En cada pixel se
// mezclan los 3 vecinos con pesos afilados por el relieve de la textura (canal a), y la mezcla
// conserva el contraste (varianza) respecto a la media. Asi la repeticion no forma rejilla.
// Sin giro: la luz rasante horneada en las texturas sigue viniendo del mismo lado.
vec2 stochHash(ivec2 v) {
    uint n = uint(v.x) * 1597334673u ^ uint(v.y) * 3812015801u;
    n = (n ^ (n >> 16)) * 2246822519u;
    n ^= n >> 13;
    return vec2(float(n & 0xffffu), float(n >> 16)) / 65535.0;
}
vec4 surfaceSampleStochastic(vec2 uv, int layer) {
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    // En cuanto el pixel cubre dos texeles (a unos 25 m), la repeticion ya no se lee entre
    // las variantes y la mugre del mundo: una sola lectura en vez de cuatro. Las tres lecturas
    // desplazadas quedan para el suelo que se ve de cerca, donde se notaria el mosaico.
    {
        const float ts = float(textureSize(surfaceTex, 0).x);
        if (min(dot(dx, dx), dot(dy, dy)) * ts * ts > 4.0) return textureGrad(surfaceTex, vec3(uv, float(layer)), dx, dy);
    }
    const mat2 toSkew = mat2(1.0, 0.0, -0.57735027, 1.15470054);
    vec2 sk = toSkew * (uv * 3.4641016);
    ivec2 b = ivec2(floor(sk));
    vec3 t = vec3(fract(sk), 0.0);
    t.z = 1.0 - t.x - t.y;
    vec3 w;
    ivec2 v1, v2, v3;
    if (t.z > 0.0) {
        w = vec3(t.z, t.y, t.x);
        v1 = b; v2 = b + ivec2(0, 1); v3 = b + ivec2(1, 0);
    } else {
        w = vec3(-t.z, 1.0 - t.y, 1.0 - t.x);
        v1 = b + ivec2(1, 1); v2 = b + ivec2(1, 0); v3 = b + ivec2(0, 1);
    }
    float L = float(layer);
    vec4 c1 = textureGrad(surfaceTex, vec3(uv + stochHash(v1), L), dx, dy);
    vec4 c2 = textureGrad(surfaceTex, vec3(uv + stochHash(v2), L), dx, dy);
    vec4 c3 = textureGrad(surfaceTex, vec3(uv + stochHash(v3), L), dx, dy);
    w *= vec3(0.4) + vec3(c1.a, c2.a, c3.a);  // el relieve alto gana: costuras que siguen piedras y matas
    w = pow(w, vec3(4.0));
    w /= w.x + w.y + w.z;
    vec4 m = textureLod(surfaceTex, vec3(0.5, 0.5, L), 16.0);
    vec4 c = c1 * w.x + c2 * w.y + c3 * w.z;
    return clamp(m + (c - m) * mix(1.0, inversesqrt(dot(w, w)), 0.8), 0.0, 1.0);
}
// Capas "naturales" (suelos, roca, nieve...): estocasticas. Las de patron regular (tejas, ladrillo,
// tablas, sillares, tela, hojas) se quedan en mosaico normal: desplazarlas rompería sus hileras.
bool stochasticLayer(int l) { return l <= TEX_CORAL || l == TEX_FLOWERS || l == TEX_ASHRED || (l >= TEX_STREET && l < TEX_SUGICARD); }
// k = cuanto vale ya la media de la capa (detalle lejano del terreno)
vec4 surfaceSampleK(vec2 uv, int layer, float k) {
    if (k >= 1.0) return surfaceMean4(layer);
    vec4 c = stochasticLayer(layer) ? surfaceSampleStochastic(uv, layer) : texture(surfaceTex, vec3(uv, float(layer)));
    return k > 0.0 ? mix(c, surfaceMean4(layer), k) : c;
}
vec4 surfaceSample(vec2 uv, int layer) { return surfaceSampleK(uv, layer, gFarK); }
#else
vec4 surfaceSample(vec2 uv, int layer) { return surfaceSampleTiled(uv, layer); }
vec4 surfaceSampleK(vec2 uv, int layer, float k) { return surfaceSampleTiled(uv, layer); }
#endif
// Proyeccion triplanar (pesos afilados: transiciones cortas entre planos, como en la epoca)
vec4 triplanar(vec3 p, vec3 n, int layer, float tile) {
    const float k = farKTile(tile);
    if (k >= 1.0) return surfaceMean4(layer);  // (los pesos suman 1)
    vec3 w = pow(abs(n), vec3(4.0));
    w /= max(w.x + w.y + w.z, 1e-4);
    vec4 c = vec4(0.0);
    if (w.x > 0.01) c += surfaceSampleK(p.zy / tile, layer, k) * w.x;
    if (w.y > 0.01) c += surfaceSampleK(p.xz / tile, layer, k) * w.y;
    if (w.z > 0.01) c += surfaceSampleK(p.xy / tile, layer, k) * w.z;
    return c;
}
// Mugre a gran escala (estilo ICO): manchas de humedad y hollin de varios metros que rompen la
// repeticion de la textura, mas churretones verticales en los muros. Ruido de valor 3D en el
// mundo (cada edificio y cada ladera sale distinto). k = intensidad.
float hzHash3(vec3 p) {
    uvec3 q = uvec3(ivec3(floor(p)) + 32768);
    uint n = q.x * 73856093u ^ q.y * 19349663u ^ q.z * 83492791u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return float(n & 0xffffu) / 65535.0;
}
// Ruido 3D con la rejilla precalculada: la capa z+1 esta en g, desplazada (37, 17) (Renderer.cpp)
float vnoise3(vec3 p) {
    vec3 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    vec2 c = (mod(i.xy + vec2(37.0, 17.0) * i.z, 256.0) + 1.0) / 256.0;
    vec4 a = textureGather(noiseTex, c, 0), b = textureGather(noiseTex, c, 1);
    vec4 m = mix(a, b, f.z);
    return mix(mix(m.w, m.z, f.x), mix(m.x, m.y, f.x), f.y);
}
vec3 macroGrime(vec3 albedo, vec3 world, vec3 N, float k) {
    vec3 wp = world + 0.37;  // (lejos de los enteros: sin lineas en suelos y muros alineados)
    float n = vnoise3(wp / 9.0) * 0.65 + vnoise3(wp / 2.7) * 0.35;
    float f = mix(0.62, 1.15, smoothstep(0.2, 0.8, n));
    // churretones: ruido muy estirado en vertical sobre la coordenada a lo largo del muro
    float vert = 1.0 - smoothstep(0.35, 0.75, abs(N.y));
    if (vert > 0.0) {
        vec2 t = normalize(vec2(N.z, -N.x) + vec2(1e-4));
        float u = dot(wp.xz, t);
        float s = vnoise3(vec3(u * 2.2, wp.y * 0.12, 0.5));
        f *= 1.0 - 0.38 * vert * smoothstep(0.5, 0.85, s);
    }
    vec3 dirty = albedo * f;
    // lo mas sucio tira a pardo verdoso (humedad, hollin); lo lavado, a gris
    dirty = mix(dirty, dirty * vec3(0.9, 0.95, 0.78), smoothstep(0.5, 0.2, n) * 0.6);
    return mix(albedo, dirty, k);
}

// Color medio de una capa (ultimo mip, 1x1): para usar la textura como detalle sobre el color de vertice
// Tarjetas de alta resolucion (assets/textures/cards_hi.hztex): copia a mas resolucion de las
// ultimas capas del array principal (las de los pinos importados). Sin archivo es 1x1 y se usa el
// principal. La media (surfaceMean) sigue saliendo del principal: es la misma imagen.
layout(set = 0, binding = 11) uniform sampler2DArray cardHiTex;
vec4 cardSample(vec2 uv, int layer) {
    const ivec3 hs = textureSize(cardHiTex, 0);
    const int first = textureSize(surfaceTex, 0).z - hs.z;
    if (hs.x > 1 && layer >= first) return texture(cardHiTex, vec3(uv, float(layer - first)));
    return surfaceSample(uv, layer);
}
vec3 surfaceMean(int layer) { return surfaceMean4(layer).rgb; }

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

int mapBiome(vec2 worldXZ) {
    vec2 uv = mapUV(worldXZ);
    ivec2 sz = textureSize(mapColorTex, 0);
    ivec2 t = clamp(ivec2(uv * vec2(sz)), ivec2(0), sz - 1);
    return int(texelFetch(mapColorTex, t, 0).a * 255.0 + 0.5);
}

const float PI = 3.14159265359;

float saturate(float x) { return clamp(x, 0.0, 1.0); }
vec3 saturate(vec3 x) { return clamp(x, vec3(0.0), vec3(1.0)); }

vec3 decodeOct(vec2 o) {
    vec3 n = vec3(o.x, 1.0 - abs(o.x) - abs(o.y), o.y);
    if (n.y < 0.0) {
        vec2 s = vec2(n.x >= 0.0 ? 1.0 : -1.0, n.z >= 0.0 ? 1.0 : -1.0);
        n.xz = (1.0 - abs(n.zx)) * s;
    }
    return normalize(n);
}

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float hash13(vec3 p3) {
    p3 = fract(p3 * 0.1031);
    p3 += dot(p3, p3.zyx + 31.32);
    return fract((p3.x + p3.y) * p3.z);
}
// Punteado de spray: puntos redondos con jitter en una rejilla proyectada segun la cara
// dominante de la normal. 'coverage' 0..1 = fraccion aproximada de area cubierta.
float sprayDots(vec3 world, vec3 N, float coverage, float density) {
    vec3 an = abs(N);
    vec2 uv = an.y > max(an.x, an.z) ? world.xz : (an.x > an.z ? world.zy : world.xy);
    uv *= density;
    vec2 cell = floor(uv);
    vec2 f = fract(uv) - 0.5;
    vec2 o = vec2(hash12(cell), hash12(cell + 17.31)) - 0.5;
    float d = length(f - o * 0.45);
    float r = sqrt(clamp(coverage, 0.0, 1.0)) * 0.66 * (0.75 + 0.5 * hash12(cell + 5.13));
    float aa = 0.08;
    return 1.0 - smoothstep(r - aa, r + aa, d);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), u.x), mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), u.x), u.y);
}

// Variantes de cada capa de suelo/roca: (variante A, variante B), -1 = ninguna
ivec2 groundVariants(int l) {
    switch (l) {
    case TEX_GRASS: return ivec2(TEX_MEADOW, TEX_GRASS3);     // praderas casi lisas + calvas secas
    case TEX_DRYGRASS: return ivec2(TEX_DRYGRASS2, TEX_GRASS3);
    case TEX_DIRT: return ivec2(TEX_DIRT2, TEX_CRACKED);
    case TEX_ASHRED: return ivec2(TEX_CRACKED, -1);            // barro seco agrietado en los infiernos
    case TEX_ROCKFLOW: return ivec2(TEX_ROCK2, -1);
    case TEX_CLIFFBAND: return ivec2(TEX_ROCK, TEX_ROCKFLOW);   // paredes: estratos, granito, vetas
    case TEX_SNOW: return ivec2(TEX_SNOWPATCH, -1);
    case TEX_BAMBOOLEAF: return ivec2(TEX_FOREST, -1);
    case TEX_MAPLELEAF: return ivec2(TEX_FOREST2, -1);
    case TEX_PETALGRASS: return ivec2(TEX_GRASS, TEX_MEADOW);
    case TEX_VOLCANICASH: return ivec2(TEX_BASALT2, -1);
    case TEX_SAND: return ivec2(TEX_SAND2, -1);
    case TEX_ROCK: return ivec2(TEX_ROCK2, TEX_ROCK3);
    case TEX_STRATA: return ivec2(-1, TEX_ROCK3);
    case TEX_FOREST: return ivec2(TEX_FOREST2, TEX_MOSS);
    case TEX_MOSS: return ivec2(TEX_MOSS2, TEX_GRASS2);
    case TEX_MUD: return ivec2(TEX_MUD2, TEX_MOSS2);
    case TEX_BASALT: return ivec2(TEX_BASALT2, -1);
    case TEX_STREET: return ivec2(TEX_STREET2, TEX_DIRT);
    default: return ivec2(-1);
    }
}
// Suelo variado: manchas del mundo (20-80 m, bordes irregulares) eligen entre la capa base y sus
// dos variantes; en el borde se mezclan dos capas por altura (la de mas relieve "gana"). Asi el
// mismo bioma no es una sola textura repetida, y como mucho se leen 2 capas por pixel.
// variantPick: capas l0 -> l1 y fraccion t de l1. 'q' = posicion en el mundo (m) con semilla.
float variantPick(vec2 q, int l, out int l0, out int l1) {
    ivec2 v = groundVariants(l);
    if (textureSize(surfaceTex, 0).z <= TEX_VOLCANICASH) v = ivec2(-1);  // archivo de texturas antiguo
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
float variantBlend(float t, float h0, float h1) { return smoothstep(0.35, 0.65, mix(-0.3, 1.3, t) + (h1 - h0) * 0.3); }
// Devuelve el color y, en 'mean', la media de la mezcla (para el detalle relativo)
vec4 surfaceVaried(vec2 uv, vec2 q, int l, out vec3 mean) {
    int l0, l1;
    float t = variantPick(q, l, l0, l1);
    if (t <= 0.0) { mean = surfaceMean(l0); return surfaceSample(uv, l0); }
    vec4 c1 = surfaceSample(uv + vec2(0.37, 0.61), l1);
    if (t >= 1.0) { mean = surfaceMean(l1); return c1; }
    vec4 c0 = surfaceSample(uv, l0);
    float k = variantBlend(t, c0.a, c1.a);
    mean = mix(surfaceMean(l0), surfaceMean(l1), k);
    return mix(c0, c1, k);
}
// Paredes: solo las dos proyecciones laterales, con mosaico anisotropo (estratos estirados a lo
// largo de la pared, como las texturas de acantilado de la epoca)
vec4 sidePlanar(vec3 p, vec3 n, int layer, vec2 tile) {
    const float k = farKTile(max(tile.x, tile.y));
    if (k >= 1.0) return surfaceMean4(layer);
    vec2 w = pow(abs(n.xz), vec2(4.0));
    w /= max(w.x + w.y, 1e-4);
    vec4 c = vec4(0.0);
    if (w.x > 0.01) c += surfaceSampleK(vec2(p.z, -p.y) / tile, layer, k) * w.x;
    if (w.y > 0.01) c += surfaceSampleK(vec2(p.x, -p.y) / tile, layer, k) * w.y;
    return c;
}
vec4 cliffVaried(vec3 p, vec3 n, vec2 tile, vec2 q, out vec3 mean) {
    int l0, l1;
    float t = variantPick(q, TEX_CLIFFBAND, l0, l1);
    if (t <= 0.0) { mean = surfaceMean(l0); return sidePlanar(p, n, l0, tile); }
    vec4 c1 = sidePlanar(p + vec3(7.1, 2.3, 4.9), n, l1, tile);
    if (t >= 1.0) { mean = surfaceMean(l1); return c1; }
    vec4 c0 = sidePlanar(p, n, l0, tile);
    float k = variantBlend(t, c0.a, c1.a);
    mean = mix(surfaceMean(l0), surfaceMean(l1), k);
    return mix(c0, c1, k);
}
vec4 triplanarVaried(vec3 p, vec3 n, int l, float tile, vec2 q) {
    int l0, l1;
    float t = variantPick(q, l, l0, l1);
    if (t <= 0.0) return triplanar(p, n, l0, tile);
    vec4 c1 = triplanar(p + vec3(3.7, 1.9, 5.3), n, l1, tile);
    if (t >= 1.0) return c1;
    vec4 c0 = triplanar(p, n, l0, tile);
    return mix(c0, c1, variantBlend(t, c0.a, c1.a));
}

// "Jitter" de vertices al estilo de las consolas de 32 bits: ajusta la posicion en pantalla
// a una rejilla de baja resolucion.
vec4 psxSnap(vec4 clip) {
    if (frame.lighting.w == 0) return clip;
    vec2 res = vec2(frame.lightingParams.z * frame.screen.x / frame.screen.y, frame.lightingParams.z);
    vec2 ndc = clip.xy / clip.w;
    ndc = floor(ndc * res + 0.5) / res;
    return vec4(ndc * clip.w, clip.zw);
}

// --- Iluminacion -----------------------------------------------------------
struct LightResult {
    vec3 diffuse;   // se multiplica por el albedo
    vec3 specular;
};

// Blinn-Phong normalizado por energia + Fresnel de Schlick
LightResult evalDirectional(vec3 N, vec3 V, vec3 L, vec3 radiance, float roughness, float specStrength) {
    LightResult r;
    float NdotL = max(dot(N, L), 0.0);
    vec3 H = normalize(L + V);
    float NdotH = max(dot(N, H), 0.0);
    float shininess = 2.0 / max(roughness * roughness * roughness * roughness, 1e-4) - 2.0;
    float norm = (shininess + 8.0) / (8.0 * PI);
    float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
    r.diffuse = radiance * NdotL;
    r.specular = radiance * (norm * pow(NdotH, shininess) * fresnel * NdotL * specStrength);
    return r;
}

vec3 ambientLight(vec3 N) {
    float up = N.y * 0.5 + 0.5;
    return mix(frame.ambientGround.rgb, frame.ambientSky.rgb, up);
}

// --- Sombras en cascada ------------------------------------------------------
#ifdef USE_SHADOWS
layout(set = 0, binding = 1) uniform sampler2DArrayShadow shadowMap;

float sampleCascade(int c, vec3 pos, vec3 N) {
    float texel = frame.lightingParams.w;
    // offset por normal: elimina el "acne" sin peter-panning exagerado
    float scale = 1.0 + float(c) * 1.5;
    vec4 p = frame.shadowMatrix[c] * vec4(pos + N * (0.04 * scale), 1.0);
    vec3 uvz = p.xyz / p.w;
    vec2 uv = uvz.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || uvz.z > 1.0) return 1.0;
    float z = uvz.z - 0.0008 * scale;
    int q = frame.lighting.z;
    if (q == 0) return texture(shadowMap, vec4(uv, float(c), z));
    float sum = 0.0;
    if (q == 1) {
        // 4 muestras con filtrado bilineal de hardware = 16 texeles efectivos
        sum += texture(shadowMap, vec4(uv + vec2(-0.5, -0.5) * texel, float(c), z));
        sum += texture(shadowMap, vec4(uv + vec2(0.5, -0.5) * texel, float(c), z));
        sum += texture(shadowMap, vec4(uv + vec2(-0.5, 0.5) * texel, float(c), z));
        sum += texture(shadowMap, vec4(uv + vec2(0.5, 0.5) * texel, float(c), z));
        return sum * 0.25;
    }
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) sum += texture(shadowMap, vec4(uv + vec2(x, y) * texel, float(c), z));
    return sum / 9.0;
}

// Una muestra de sombra (comparacion bilineal de hardware) en la cascada que toca, sin mezcla
float shadowTap(vec3 pos, vec3 N, float viewDepth) {
    int count = int(frame.lightColor.w);
    for (int c = 0; c < count; ++c) {
        if (viewDepth < frame.cascadeSplits[c]) {
            float scale = 1.0 + float(c) * 1.5;
            vec4 p = frame.shadowMatrix[c] * vec4(pos + N * (0.04 * scale), 1.0);
            vec3 uvz = p.xyz / p.w;
            vec2 uv = uvz.xy * 0.5 + 0.5;
            if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || uvz.z > 1.0) return 1.0;
            return texture(shadowMap, vec4(uv, float(c), uvz.z - 0.0008 * scale));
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
float shadowPrelit(vec3 rel, vec3 N, float viewDepth) {
    if (frame.lightDir.w < 0.5) return 1.0;
    const float S = 1.0;
    vec3 wp = rel + frame.cameraWorld.xyz;
    vec3 an = abs(N);
    vec3 ax, ay, az;  // ejes del plano de la rejilla y eje dominante de la normal
    if (an.y >= an.x && an.y >= an.z) { ax = vec3(1, 0, 0); ay = vec3(0, 0, 1); az = vec3(0, 1, 0); }
    else if (an.x >= an.z) { ax = vec3(0, 0, 1); ay = vec3(0, 1, 0); az = vec3(1, 0, 0); }
    else { ax = vec3(1, 0, 0); ay = vec3(0, 1, 0); az = vec3(0, 0, 1); }
    float nz = dot(N, az);
    // ejes de la rejilla llevados al plano tangente (los nudos quedan sobre la superficie)
    vec3 tx = ax - az * (dot(N, ax) / nz), ty = ay - az * (dot(N, ay) / nz);
    vec2 g = vec2(dot(wp, ax), dot(wp, ay)) / S;
    vec2 g0 = floor(g), f = g - g0;
    const float r = 0.36 * S;
    float s[4];
    for (int i = 0; i < 4; ++i) {
        vec2 dl = (g0 + vec2(i & 1, i >> 1) - g) * S;
        vec3 node = rel + tx * dl.x + ty * dl.y;
        s[i] = 0.25 * (shadowTap(node + tx * r + ty * r, N, viewDepth) + shadowTap(node - tx * r + ty * r, N, viewDepth) +
                       shadowTap(node + tx * r - ty * r, N, viewDepth) + shadowTap(node - tx * r - ty * r, N, viewDepth));
    }
    return mix(mix(s[0], s[1], f.x), mix(s[2], s[3], f.x), f.y);
}

float shadowFactor(vec3 pos, vec3 N, float viewDepth) {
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
                s = mix(s, next, t);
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
layout(set = 0, binding = 8) uniform sampler2DArray prelightTex;

// 1 = luz, 0 = sombra; -1 si la capa no cubre el punto
float prelightLayer(int layer, vec3 p, float soft, float bias) {
    vec4 P = frame.prelight[layer];
    if (P.z <= 0.0) return -1.0;
    vec2 uv = (p.xz - P.xy) * P.z;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return -1.0;
    float lit = textureLod(prelightTex, vec3(uv, float(layer)), 0.0).r + P.w;
    float s = smoothstep(lit - soft, lit + soft, p.y + bias);
    // fundido hacia el borde de la capa (alli manda la otra o no hay sombra)
    vec2 e = min(uv, 1.0 - uv);
    float edge = smoothstep(0.0, 0.06, min(e.x, e.y));
    return mix(1.0, s, edge);
}
float prelightLevel(int level, vec3 p, float soft, float bias) {
    float a = prelightLayer(level * 2, p, soft, bias), b = prelightLayer(level * 2 + 1, p, soft, bias);
    float w = level == 0 ? frame.prelightMix.x : frame.prelightMix.y;
    if (a < 0.0 && b < 0.0) return 1.0;
    if (a < 0.0) return b;
    if (b < 0.0) return a;
    return mix(a, b, w);
}
// Oclusion del cielo a ras de suelo (canal g): pie de muros, bajo aleros y copas, gargantas
float prelightOccLayer(int layer, vec3 p) {
    vec4 P = frame.prelight[layer];
    if (P.z <= 0.0) return -1.0;
    vec2 uv = (p.xz - P.xy) * P.z;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return -1.0;
    vec2 e = min(uv, 1.0 - uv);
    return textureLod(prelightTex, vec3(uv, float(layer)), 0.0).g * smoothstep(0.0, 0.06, min(e.x, e.y));
}
float prelightOccLevel(int level, vec3 p) {
    float a = prelightOccLayer(level * 2, p), b = prelightOccLayer(level * 2 + 1, p);
    float w = level == 0 ? frame.prelightMix.x : frame.prelightMix.y;
    if (a < 0.0 && b < 0.0) return 0.0;
    if (a < 0.0) return b;
    if (b < 0.0) return a;
    return mix(a, b, w);
}
float prelightSky(vec3 rel) {
    if (frame.prelightMix.z < 0.5) return 0.0;
    return max(prelightOccLevel(0, rel), prelightOccLevel(1, rel) * 0.75);
}

// Manchas bajo los personajes: disco en el suelo proyectado segun la luz (sombra de PS2)
float blobShadows(vec3 rel) {
    int n = int(frame.prelightMix.w);
    if (n == 0) return 1.0;
    vec3 L = frame.lightDir.xyz;
    float s = 1.0;
    for (int i = 0; i < 8; ++i) {
        if (i >= n) break;
        vec4 B = frame.blobs[i];
        float dy = rel.y - B.y;
        if (dy > 1.2 || dy < -2.0) continue;
        vec2 q = rel.xz - L.xz * (dy / max(L.y, 0.25)) - B.xz;  // el punto llevado al plano de los pies
        // el personaje (1,8 m) proyecta una mancha alargada en direccion contraria a la luz
        vec2 away = -normalize(L.xz + vec2(1e-4));
        float stretch = clamp(0.9 / max(L.y, 0.2), 1.0, 3.0);
        float along = dot(q, away), across = dot(q, vec2(-away.y, away.x));
        along = along > 0.0 ? along / stretch : along;
        float d = length(vec2(along, across)) / B.w;
        s *= mix(1.0, 0.35, 1.0 - smoothstep(0.45, 1.0, d));
    }
    return s;
}
// Luz del sol que recibe un punto segun el prelight (sin las manchas de los personajes). Se
// evalua en el VERTEX shader y se interpola por triangulo, como la luz horneada en los colores de
// vertice de la epoca: la sombra sigue la malla y sus bordes salen angulosos.
float prelightSun(vec3 rel, vec3 N) {
    if (frame.prelightMix.z < 0.5 || frame.lightColor.r + frame.lightColor.g + frame.lightColor.b < 0.002) return 1.0;
    vec3 p = rel + N * 0.8;  // fuera de la propia superficie (paredes: el suelo de al lado)
    float s0 = prelightLevel(0, p, 0.25, 0.25);
    float s1 = prelightLevel(1, p, 4.0, 4.0);  // 24 m/texel: margen para no sombrearse a si mismo
    return min(s0, s1);
}
float prelightShadow(vec3 rel, vec3 N) {
    if (frame.prelightMix.z < 0.5 || frame.lightColor.r + frame.lightColor.g + frame.lightColor.b < 0.002) return 1.0;
    return prelightSun(rel, N) * blobShadows(rel);
}


// --- Niebla por capas del estilo grafico -------------------------------------
// Perspectiva aerea de fondo pintado: la distancia se cuantiza en capas (cada cordillera queda
// como una silueta plana de un solo tono) y el color de las capas lejanas tira hacia el cielo.
vec3 applyGraphicFog(vec3 color, vec3 relPos) {
    float dist = length(relPos);
    float f = 1.0 - exp(-dist * frame.fogColor.w);
    float layers = frame.gHorizon.w;
    float q = f * layers;
    float stepped = (floor(q) + smoothstep(0.9, 1.0, fract(q))) / layers;  // (sin fwidth: tambien lo compilan los vertex shaders)
    f = mix(f, stepped, 0.7) * 0.94;
    vec3 fogCol = mix(frame.fogColor.rgb, frame.gHorizon.rgb, smoothstep(0.55, 0.95, f)) / max(frame.ambientSky.w, 1e-3);
    return mix(color, fogCol, f);
}

// --- Cielo pintado ----------------------------------------------------------
// Los colores del cielo se eligen en pantalla (como un fondo pintado) y se pasan a escena
// invirtiendo la exposicion y el tonemapper del post: el cielo se ve con el tono exacto de la paleta.
vec3 displayToScene(vec3 y) {
    y = clamp(y, vec3(0.0), vec3(0.94));  // tope: el resplandor no debe lavar el azul
    int tm = int(frame.skyMid.w + 0.5);
    vec3 x;
    if (tm == 1) {  // Reinhard del composite: y = x / (1 + l) * (1 + l / 16), l = luminancia de x
        float yl = max(dot(y, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
        float l = 8.0 * ((yl - 1.0) + sqrt((1.0 - yl) * (1.0 - yl) + yl * 0.25));
        x = y * (1.0 + l) / (1.0 + l / 16.0);
    } else if (tm == 0) {
        x = y;
    } else {
        x = y / (1.0 - y);
    }
    return x / max(frame.skyHorizon.w, 1e-4);
}

// degradado de 4 tonos: franja blanquecina -> horizonte -> azul vivo -> azul real del cenit
vec3 skyGradient(float el) {
    el = max(el, 0.0);
    vec3 c = mix(frame.skyHorizon.rgb, frame.skyMid.rgb, smoothstep(0.0, 0.25, el));
    c = mix(c, frame.skyTop.rgb, smoothstep(0.2, 0.85, el));
    return mix(c, frame.skyBand.rgb, smoothstep(0.12, 0.0, el));
}

// resplandor del sol pintado (ancho y suave) y de la luna
vec3 skyGlow(vec3 dir) {
    float mu = max(dot(dir, frame.sunDir.xyz), 0.0);
    float vis = smoothstep(-0.12, 0.02, frame.sunDir.y);
    vec3 sc = mix(vec3(1.0, 0.72, 0.45), vec3(1.0, 0.96, 0.86), smoothstep(0.0, 0.35, frame.sunDir.y));
    vec3 g = sc * (pow(mu, 8.0) * 0.16 + pow(mu, 90.0) * 0.45) * vis;
    float mm = max(dot(dir, frame.moonDir.xyz), 0.0);
    g += vec3(0.35, 0.40, 0.55) * pow(mm, 60.0) * 0.35 * frame.sunColor.w;
    return g;
}

// color del cielo pegado al horizonte en un rumbo: es el color de la niebla (el paisaje lejano se
// funde con el cielo que tiene detras, sin raya)
vec3 skyHorizonScene(vec3 dir) {
    return displayToScene(skyGradient(clamp(dir.y, 0.0, 0.05)) + skyGlow(normalize(vec3(dir.x, max(dir.y, 0.02), dir.z))));
}

// --- Niebla atmosferica con altura ------------------------------------------
vec3 applyFog(vec3 color, vec3 relPos) {
    if (frame.gSkyTop.w > 0.5) return applyGraphicFog(color, relPos);
    float dist = length(relPos);
    vec3 dir = relPos / max(dist, 1e-4);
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
    return mix(color, skyHorizonScene(dir), fogAmount);
}

#endif
