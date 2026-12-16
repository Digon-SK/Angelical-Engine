// Mallas instanciadas (edificios, follaje, personajes con skinning): vertex, fragment y sombras
#include "shading.slang"

struct MeshVertex {
    [[vk::location(0)]] float3 pos;
    [[vk::location(1)]] float3 normal;
    [[vk::location(2)]] float4 color;   // rgb = color de vertice, a = peso de viento
    [[vk::location(3)]] uint surface;   // capa de textura + 1, baldosa en 1/16 m, propio, bit 24 = tarjeta
    [[vk::location(4)]] float2 uv;      // UV de tarjeta (follaje recortado)
    [[vk::location(5)]] uint fx;        // efecto de material (MatFX), 0 = ninguno
};

struct Instance {
    float4x4 model;    // relativa a la camara
    float4 color;    // rgb albedo, a = rugosidad
    float4 params;   // rgb emisivo, w = amplitud de viento
};
[[vk::binding(3, 0)]] StructuredBuffer<Instance> instances;

// Pintura por partes (mallas rigidas de Edo: instancia sin viento y con el alfa 0xE0..0xEF, que marca una
// instancia pintada). El alfa del color de vertice, que en el follaje es el peso de viento, elige que
// color de la instancia recibe cada parte de la malla:
//   250 = acento: tela de los noren; indice = 3 bits bajos del rojo de la instancia
//   251 = muro: el rgb de la instancia (enlucidos, barro)
//   252 = fijo: sin tinte (piedra, interiores, papel)
//   253 = madera: paleta de maderas; indice = bits bajos del rgb de la instancia (b & 3) | (g & 1) << 2
//   254 = tejado: paleta de tejados; indice = 4 bits bajos del alfa de la instancia
// En las partes pintadas la textura cede su color propio (own x 0,3): el tinte se ve. Las instancias sin
// marca (rugosidad 0,85 = 0xD9) se tinen como siempre: todo por el rgb de la instancia.
static const float3 kRoofPaint[16] = {  // albedo final del tejado (el tono del vertice, 0,95, casi no cuenta)
    float3(0.50, 0.52, 0.57),   // 0 kawara gris plata
    float3(0.25, 0.26, 0.29),   // 1 ibushi carbon
    float3(0.20, 0.34, 0.64),   // 2 vidriado azul
    float3(0.28, 0.58, 0.47),   // 3 cobre con verdete
    float3(0.68, 0.25, 0.15),   // 4 teja roja de Sekishu
    float3(0.64, 0.45, 0.28),   // 5 barro cocido
    float3(0.27, 0.33, 0.52),   // 6 pizarra azul
    float3(0.16, 0.42, 0.45),   // 7 verde azulado vidriado
    float3(0.70, 0.54, 0.22),   // 8 ocre dorado
    float3(0.40, 0.40, 0.43),   // 9 gris
    float3(0.45, 0.33, 0.52),   // 10 malva
    float3(0.38, 0.49, 0.26),   // 11 verde musgo
    float3(0.66, 0.38, 0.36),   // 12 rosado
    float3(0.40, 0.34, 0.30),   // 13 pardo humo
    float3(0.19, 0.21, 0.42),   // 14 indigo
    float3(0.74, 0.30, 0.14)};  // 15 bermellon apagado  // 15 bermellon apagado
static const float3 kTrimPaint[8] = {
    float3(1.05, 0.88, 0.70),   // 0 madera clara (cipres)
    float3(0.45, 0.33, 0.25),   // 1 madera tostada
    float3(1.10, 0.42, 0.28),   // 2 bengara (rojo oxido)
    float3(0.28, 0.27, 0.30),   // 3 laca negra
    float3(0.55, 0.62, 0.80),   // 4 gris azulado
    float3(0.62, 0.78, 0.55),   // 5 verde apagado
    float3(1.20, 0.62, 0.30),   // 6 naranja caqui
    float3(1.00, 1.00, 1.00)};  // 7 neutro
static const float3 kAccentPaint[8] = {
    float3(0.17, 0.22, 0.48),   // 0 indigo
    float3(0.52, 0.33, 0.18),   // 1 pardo te
    float3(1.00, 1.00, 1.00),   // 2 blanco
    float3(0.66, 0.18, 0.12),   // 3 rojo granza
    float3(0.22, 0.38, 0.26),   // 4 verde
    float3(0.17, 0.16, 0.19),   // 5 carbon
    float3(0.80, 0.62, 0.26),   // 6 ocre
    float3(0.40, 0.22, 0.42)};  // 7 purpura

// Viento: vaiven por instancia (fase segun su posicion en el mundo) + rafagas lentas.
// Desplaza mas cuanto mas alto esta el vertice en espacio de modelo (la base queda fija).
// Ola de rafaga: frente ancho que recorre el campo en la direccion del viento (0..1)
float gustWave(Instance inst) {
    float3 basePos = inst.model[3].xyz + frame.cameraWorld.xyz;
    float x = dot(basePos.xz, normalize(float2(1.0, 0.45)));
    float s = sin(x * 0.075 - frame.cameraWorld.w * 1.3) * 0.5 + 0.5;
    return smoothstep(0.55, 1.0, s) * (0.7 + 0.3 * sin(dot(basePos.xz, float2(0.021, -0.013)) + frame.cameraWorld.w * 0.2));
}

float3 windOffset(Instance inst, float3 localPos, float weight) {
    float w = inst.params.w * weight;
    if (w <= 0.0) return float3(0.0);
    float3 basePos = inst.model[3].xyz + frame.cameraWorld.xyz;
    float t = frame.cameraWorld.w;
    float phase = dot(basePos.xz, float2(0.131, 0.071));
    float gust = 0.65 + 0.35 * sin(t * 0.37 + phase * 0.21);
    float sway = sin(t * 1.7 + phase) * 0.7 + sin(t * 4.1 + phase * 2.3 + localPos.x * 3.0 + localPos.z * 2.0) * 0.3;
    float h = max(localPos.y, 0.0);
    return normalize(float3(1.0, 0.0, 0.45)) * (sway * gust * w * h * 0.06 + gustWave(inst) * w * h * 0.07);
}

// Skinning (Renderer::drawSkinned): la instancia de la malla marca en model[0].w (0 en una matriz afin) el
// indice de su primer hueso + 1; los huesos son las instancias que siguen, con el model de la pose de enlace
// al mundo (relativo a la camara). El campo fx del vertice lleva dos huesos (8 bits cada uno) y el peso del
// segundo (16 bits); la UV queda libre para el atlas pintado del personaje (unorm16 sobre [-0.5, 1.5]).
// Con el bit de tarjeta, la parte lleva recorte por alfa (pelo, pestanas).
bool isSkinned(Instance inst) { return inst.model[0].w > 0.5; }
void skinVertex(Instance inst, float3 p, float3 n, uint inFx, out float3 rp, out float3 rn) {
    const int base = int(inst.model[0].w + 0.5) - 1;
    const float4x4 A = instances[base + int(inFx & 255u)].model;
    const float4x4 B = instances[base + int((inFx >> 8) & 255u)].model;
    const float w = float(inFx >> 16) / 65535.0;
    rp = lerp((mul(float4(p, 1.0), A)).xyz, (mul(float4(p, 1.0), B)).xyz, w);
    rn = normalize(lerp(mul(n, (float3x3)A), mul(n, (float3x3)B), w));
}

#ifdef SHADOW_PASS
struct ShadowPush { float4x4 lightViewProj; };
[[vk::push_constant]] ConstantBuffer<ShadowPush> pc;
struct ShadowVSOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv;
    [[vk::location(1)]] nointerpolation float layer;  // capa de la tarjeta, -1 = opaca
};

[shader("vertex")]
ShadowVSOut vertexMain(MeshVertex i, uint instance : SV_VulkanInstanceID) {
    Instance inst = instances[instance];
    float4 rel = mul(float4(i.pos, 1.0), inst.model);
    rel.xyz += windOffset(inst, i.pos, i.color.a);
    ShadowVSOut o;
    o.uv = i.uv;
    if (isSkinned(inst)) {
        float3 rn;
        skinVertex(inst, i.pos, i.normal, i.fx, rel.xyz, rn);
        rel.w = 1.0;
        o.uv = i.uv * 2.0 - 0.5;
    }
    o.layer = ((i.surface >> 24) & 1u) != 0u ? float(i.surface & 255u) - 1.0 : -1.0;
    o.position = mul(rel, pc.lightViewProj);
    return o;
}

// Sombra de las tarjetas de follaje: recorta con el mismo alpha test que el color, asi la copa
// proyecta manchas de hojas y no cuadrados. Las mallas opacas no muestrean nada.
[shader("fragment")]
void fragmentMain(ShadowVSOut i) {
    if (i.layer >= 0.0 && frame.worldMap2.w > 0.5) {
        if (cardSample(i.uv, int(i.layer + 0.5)).a < 0.5) discard;
    }
}
#else
[shader("vertex")]
SurfaceVSOut vertexMain(MeshVertex i, uint instance : SV_VulkanInstanceID) {
    Instance inst = instances[instance];
    const float3 inPos = i.pos, inNormal = i.normal;
    const float4 inColor = i.color;
    const uint inSurface = i.surface, inFx = i.fx;
    const float2 inUV = i.uv;
    float4 rel = mul(float4(inPos, 1.0), inst.model);
    rel.xyz += windOffset(inst, inPos, inColor.a);
    // modelo = giro * escala (por ejes): la inversa traspuesta es el modelo con cada columna
    // dividida por su escala al cuadrado (sin invertir una matriz por vertice)
    const float3x3 m3 = (float3x3)inst.model;
    float3 N = normalize(mul(inNormal / float3(dot(m3[0], m3[0]), dot(m3[1], m3[1]), dot(m3[2], m3[2])), m3));
    const bool skinned = isSkinned(inst);
    if (skinned) {
        skinVertex(inst, inPos, inNormal, inFx, rel.xyz, N);
        rel.w = 1.0;
    }
    float4 material = float4(inst.color.rgb * inColor.rgb, inst.color.a);
    float ownScale = 1.0;
    const uint4 ib = uint4(inst.color * 255.0 + 0.5);
    // 249 = pintura ya horneada en el vertice (lotes de muros de la ciudad: varias casas en una malla)
    if (inst.params.w == 0.0 && (ib.a >> 4) == 14u && inColor.a > 0.974 && inColor.a < 0.9995) {
        const uint code = uint(inColor.a * 255.0 + 0.5);
        float3 paint = inst.color.rgb;
        if (code == 250u) paint = kAccentPaint[ib.r & 7u];
        else if (code == 252u || code == 249u) paint = float3(1.0);
        else if (code == 253u) paint = kTrimPaint[(ib.b & 3u) | ((ib.g & 1u) << 2)];
        else if (code == 254u) paint = kRoofPaint[ib.a & 15u] / 0.95;
        material.rgb = inColor.rgb * paint;
        ownScale = code == 252u ? 1.0 : 0.3;
    }
    // La hierba (mucho viento) se aclara al pasar la rafaga, como un campo peinado por el aire
    float grassy = saturate(inst.params.w * 0.5 - 1.0);
    material.rgb *= 1.0 + gustWave(inst) * grassy * inColor.a * 0.45;
    SurfaceVSOut o;
    o.v.relPos = rel.xyz;
    o.v.normal = N;
    o.v.material = material;
    o.v.vDiffuse = float3(0.0);
    o.v.vSpecular = inst.params.rgb;  // en modo per-pixel se reutiliza para el emisivo
    o.v.viewDepth = -(mul(rel, frame.view)).z;
    o.v.surf = float4(float(inSurface & 255u), float((inSurface >> 8) & 255u) / 16.0, float((inSurface >> 16) & 255u) / 255.0 * ownScale, 0.0);
    o.v.localPos = inPos;
    o.v.localNormal = inNormal;
    // prelight del vertice: sol (sombra horneada por hora) y oclusion ambiental horneada en la malla
    // el suelo oscuro alrededor (pie de muros, bajo las copas) sube por la base de la malla
    float occ = float(inSurface >> 25) / 127.0;
    float nearGround = 1.0 - smoothstep(0.0, 2.5, inPos.y);
    occ = 1.0 - (1.0 - occ) * (1.0 - prelightSky(rel.xyz) * nearGround * 0.8);
    o.v.prelit = float2(prelightSun(rel.xyz, N), occ);
    // MatFX: id + direccion del sol en el espacio de la malla (para el relieve "emboss")
    o.v.fx = float4(float(inFx), inFx != 0u ? normalize(mul(m3, frame.lightDir.xyz)) : float3(0.0, 1.0, 0.0));
    if (skinned) {  // personaje: luz de personaje (shading.slang) y atlas por UV (la UV viaja en localPos.xy)
        o.v.surf.w = -1.0;
        o.v.fx = float4(0.0, 0.0, 1.0, 0.0);
        o.v.localPos = float3(inUV * 2.0 - 0.5, 0.0);
        if (((inSurface >> 24) & 1u) != 0u) o.v.surf.w = -2.0;  // con recorte por alfa
    } else if (((inSurface >> 24) & 1u) != 0u) {  // tarjeta: la UV viaja en localPos.xy
        o.v.localPos = float3(inUV, 0.0);
        o.v.surf.w = 1.0;
    }
    if (frame.lighting.x == LIGHT_PER_VERTEX) {
        LightResult l = evalDirectional(N, normalize(-rel.xyz), frame.lightDir.xyz, frame.lightColor.rgb, material.a,
                                        frame.lightingParams.y);
        o.v.vDiffuse = l.diffuse;
        o.v.vSpecular = l.specular;
    } else if (frame.lighting.x == LIGHT_VERTEX_EMULATED) {
        // per-vertex emulado (shading.slang): N.L y brillo del vertice sin el color del sol
        // (vSpecular sigue llevando el emisivo de la instancia)
        LightResult l = evalDirectional(N, normalize(-rel.xyz), frame.lightDir.xyz, float3(1.0), material.a, frame.lightingParams.y);
        o.v.vDiffuse = float3(l.diffuse.x, l.specular.x, 0.0);
    }
    o.position = psxSnap(mul(rel, frame.viewProj));
    o.clip = reflectClip(rel.xyz);
    return o;
}


// MatFX (engine/render/MatFX.h): 4 float4 por efecto
//   e0 = reflejo (coef, capa del mapa de entorno, fresnel, 1 = vector reflejado)
//   e1 = relieve (coef, capa (-1 = la de la superficie), baldosa (0 = la de la superficie), -)
//   e2 = doble pasada (capa (-1 = ninguna), modo, baldosa, fuerza)
//   e3 = UV animada (desplazamiento u, v en m/s, amplitud del vaiven, frecuencia)
[[vk::binding(9, 0)]] StructuredBuffer<float4> matfx;
[[vk::binding(10, 0)]] Sampler2DArray envTex;

float fxLum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

[shader("fragment")]
float4 fragmentMain(SurfaceFragIn fin) : SV_Target0 {
    loadVaryings(fin);
    float3 emissive = frame.lighting.x == LIGHT_PER_VERTEX ? float3(0.0) : vin.vSpecular;
    float3 albedo = vin.material.rgb;
    const int fxId = int(vin.fx.x + 0.5);
    const bool hasFx = fxId > 0;
    float4 e0 = float4(0.0), e1 = float4(0.0, -1.0, 0.0, 0.0), e2 = float4(-1.0, 0.0, 1.0, 0.0), e3 = float4(0.0);
    if (hasFx) {
        e0 = matfx[fxId * 4 + 0];
        e1 = matfx[fxId * 4 + 1];
        e2 = matfx[fxId * 4 + 2];
        e3 = matfx[fxId * 4 + 3];
    }
#ifdef MESH_SOLID
    // mallas sin tarjetas (edificios, muros, rocas): sin el recorte del follaje el shader no tiene
    // 'discard' y la prueba de profundidad se hace antes de sombrear (early-Z)
    const bool card = false;
#else
    const bool card = vin.surf.w > 0.5;
#endif
    const float t = frame.cameraWorld.w;
    float cover = 1.0;
#ifdef FOLIAGE_EDGE
    if (!card) discard;
#endif

    // UV animada: la proyeccion (o la UV de la tarjeta) se desplaza con el tiempo
    float3 lp = vin.localPos;
    if (hasFx && (e3.x != 0.0 || e3.y != 0.0 || e3.z != 0.0)) {
        float2 sc = e3.xy * t + e3.z * float2(sin(t * e3.w), cos(t * e3.w * 0.73));
        if (card) lp.xy += sc;
        else lp += float3(sc.x, sc.y, sc.x);
    }
    const float3 nL = normalize(vin.localNormal);
    const float tile = max(vin.surf.y, 0.0625);

    // Superficie texturizada: proyeccion triplanar en espacio del modelo (la textura viaja con
    // la instancia y con el viento). El color de vertice/instancia fija el tono y la textura
    // aporta el detalle (cociente con su media): a distancia los mips convergen al color plano,
    // igual que los SLOD sin textura.
    int layer = int(vin.surf.x + 0.5) - 1;
    const bool texOn = texturesOn() && frame.lighting.x != LIGHT_GRAPHIC;
    if (card) {
        // Tarjeta de follaje: textura con transparencia por UV + alpha test (siempre, aunque las
        // texturas de color esten apagadas: sin el recorte serian cuadrados)
        if (layer >= 0 && frame.worldMap2.w > 0.5) {
            float4 tx = cardSample(lp.xy, layer);
            // Borde gradual (como la vegetacion de Vice City / San Andreas): la textura trae una
            // franja de alfa < 0,5 que baja poco a poco alrededor del recorte (tools/bake_textures.py,
            // feather_card). Todo lo que pasaba el recorte duro (alfa >= 0,5) sigue opaco: no se
            // pierde ningun pixel. La franja se mezcla hacia fuera con semitransparencia; de lejos,
            // donde la franja ocupa menos que 'soft' pixeles, se ensancha hasta ese minimo.
            // La pasada opaca dibuja solo el nucleo y escribe profundidad; la de bordes mezcla la
            // franja encima, sin escribir profundidad.
            const float soft = frame.prelitParams.w;
            if (soft > 0.01) {
                const float w = max(0.5, fwidth(tx.a) * soft);
                cover = saturate((tx.a - 0.5) / w + 1.0);
#ifdef FOLIAGE_EDGE
                if (cover >= 0.995 || cover <= 0.01) discard;
#else
                if (cover < 0.995) discard;
#endif
            } else {
#ifdef FOLIAGE_EDGE
                discard;
#endif
                if (tx.a < 0.5) discard;
            }
            if (texOn) {
                float3 detail = albedo * clamp(tx.rgb / max(surfaceMean(layer), float3(0.02)), float3(0.0), float3(2.6));
                albedo = lerp(detail, tx.rgb, vin.surf.z);
            }
        }
    } else if (vin.surf.w < -0.5) {
        // Personaje: atlas pintado por UV (cara, pelo, pliegues). own = 1: el color es el de la textura;
        // own = 0: la textura (gris medio = neutro) da el detalle sobre el color de la tela
        if (layer >= 0 && frame.worldMap2.w > 0.5) {
            const float4 tx4 = cardSample(lp.xy, layer);
#ifndef MESH_SOLID
            if (vin.surf.w < -1.5 && tx4.a < 0.5) discard;
#endif
            const float3 tx = tx4.rgb;
            albedo = lerp(albedo * tx * 2.0, albedo * tx, vin.surf.z);
            // material de ICO (byte de baldosa con el bit 7): el alfa de las texturas opacas es la mascara _l
            const uint mb = uint(vin.surf.y * 16.0 + 0.5);
            if (mb >= 128u) {
                gIcoSpec = vin.surf.w < -1.5 ? 0.0 : tx4.a;
                gIcoRef = int(mb & 127u) - 1;
            }
        }
    } else if (layer >= 0 && texOn) {
        float4 tx = triplanar(lp, nL, layer, tile);
        float3 detail = albedo * clamp(tx.rgb / max(surfaceMean(layer), float3(0.02)), float3(0.0), float3(2.6));
        albedo = lerp(detail, tx.rgb, vin.surf.z);
        // Relieve "emboss": la textura contra si misma desplazada hacia el sol (1,5 texeles)
        // (solo de cerca: a mas de 60 m el relieve de 1,5 texeles no ocupa ni un pixel)
        if (e1.x > 0.0 && vin.viewDepth < 60.0) {
            int bl = e1.y < 0.0 ? layer : int(e1.y + 0.5);
            float bt = e1.z > 0.0 ? e1.z : tile;
            float3 Ll = normalize(vin.fx.yzw);
            float h0 = bl == layer && bt == tile ? fxLum(tx.rgb) : fxLum(triplanar(lp, nL, bl, bt).rgb);
            float h1 = fxLum(triplanar(lp + Ll * (bt * 1.5 / 64.0), nL, bl, bt).rgb);
            // solo con sol directo: en la sombra horneada y de noche el relieve se apaga
            float sunK = saturate(vin.prelit.x) * saturate(dot(normalize(vin.normal), frame.lightDir.xyz) * 3.0 + 0.3);
            albedo *= clamp(1.0 + (h0 - h1) * e1.x * 4.0 * sunK, 0.45, 1.8);
        }
        // mugre a gran escala (no en la ropa: personajes limpios, como en ICO)
        if (layer != TEX_CLOTH) albedo = macroGrime(albedo, vin.relPos + frame.cameraWorld.xyz, normalize(vin.normal), 1.0);
    }

    // Doble pasada: segunda textura encima con su propia baldosa y modo de mezcla
    if (e2.x >= 0.0 && texOn) {
        int l2 = int(e2.x + 0.5);
        float4 t2 = card ? surfaceSample(lp.xy * e2.z, l2) : triplanar(lp, nL, l2, e2.z);
        int mode = int(e2.y + 0.5);
        float k = e2.w;
        if (mode == 0) albedo *= lerp(float3(1.0), clamp(t2.rgb / max(surfaceMean(l2), float3(0.02)), float3(0.0), float3(2.0)), k);
        else if (mode == 1) albedo = lerp(albedo, t2.rgb, k * t2.a);
        else if (mode == 2) {
            // parches: manchas de varios metros en el mundo (musgo, polvo, humedad)
            float3 w = vin.relPos + frame.cameraWorld.xyz;
            float m = smoothstep(0.48, 0.62, vnoise3(w * 0.35) * 0.7 + vnoise3(w * 1.3) * 0.3);
            albedo = lerp(albedo, t2.rgb, k * m * t2.a);
        } else albedo += t2.rgb * k;
    }

    // Reflejo: mapa esferico de 64 px sumado encima de la luz (como la pasada extra de la epoca)
    if (e0.x > 0.0) {
        float3 N = normalize(vin.normal);
        if (!gFrontFacing) N = -N;
        float3 V = normalize(-vin.relPos);
        float2 uv;
        if (e0.w > 0.5) {
            float3 r = mul(reflect(-V, N), (float3x3)frame.view);
            float m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));
            uv = r.xy / max(m, 1e-3) + 0.5;
        } else {
            uv = mul(N, (float3x3)frame.view).xy * 0.5 + 0.5;  // normal en espacio de camara
        }
        uv.y = 1.0 - uv.y;
        float3 env = envTex.SampleLevel(float3(uv, e0.y), 0.0).rgb;
        float fres = lerp(1.0, pow(1.0 - saturate(dot(N, V)), 2.0) * 1.6 + 0.15, e0.z);
        // el reflejo toma la luz del cielo del momento (de noche casi desaparece) y se apaga en la
        // oclusion horneada
        float3 skyLight = frame.ambientSky.rgb * 2.2 + frame.lightColor.rgb * 0.12 * saturate(vin.prelit.x);
        emissive += env * skyLight * e0.x * fres * (1.0 - saturate(vin.prelit.y) * 0.7);
    }
#ifdef FOLIAGE_EDGE
    if (cover >= 0.995) discard;  // tarjeta sin textura: ya esta entera en la pasada opaca
#endif
    // sin HDR: exposicion al escribir en la escena de 8 bits (common.slang: toSceneTarget)
    return toSceneTarget(float4(shadeSurface(albedo, vin.material.a, emissive), cover));
}
#endif
