#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "vertex_io.glsl"

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColor;  // rgb = color de vertice, a = peso de viento
layout(location = 3) in uint inSurface; // capa de textura + 1, baldosa en 1/16 m, propio, bit 24 = tarjeta
layout(location = 4) in vec2 inUV;      // UV de tarjeta (follaje recortado)
layout(location = 5) in uint inFx;      // efecto de material (MatFX), 0 = ninguno

struct Instance {
    mat4 model;    // relativa a la camara
    vec4 color;    // rgb albedo, a = rugosidad
    vec4 params;   // rgb emisivo, w = amplitud de viento
};
layout(std430, set = 0, binding = 3) readonly buffer Instances { Instance instances[]; };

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
const vec3 kRoofPaint[16] = vec3[](  // albedo final del tejado (el tono del vertice, 0,95, casi no cuenta)
    vec3(0.50, 0.52, 0.57),   // 0 kawara gris plata
    vec3(0.25, 0.26, 0.29),   // 1 ibushi carbon
    vec3(0.20, 0.34, 0.64),   // 2 vidriado azul
    vec3(0.28, 0.58, 0.47),   // 3 cobre con verdete
    vec3(0.68, 0.25, 0.15),   // 4 teja roja de Sekishu
    vec3(0.64, 0.45, 0.28),   // 5 barro cocido
    vec3(0.27, 0.33, 0.52),   // 6 pizarra azul
    vec3(0.16, 0.42, 0.45),   // 7 verde azulado vidriado
    vec3(0.70, 0.54, 0.22),   // 8 ocre dorado
    vec3(0.40, 0.40, 0.43),   // 9 gris
    vec3(0.45, 0.33, 0.52),   // 10 malva
    vec3(0.38, 0.49, 0.26),   // 11 verde musgo
    vec3(0.66, 0.38, 0.36),   // 12 rosado
    vec3(0.40, 0.34, 0.30),   // 13 pardo humo
    vec3(0.19, 0.21, 0.42),   // 14 indigo
    vec3(0.74, 0.30, 0.14));  // 15 bermellon apagado  // 15 bermellon apagado
const vec3 kTrimPaint[8] = vec3[](
    vec3(1.05, 0.88, 0.70),   // 0 madera clara (cipres)
    vec3(0.45, 0.33, 0.25),   // 1 madera tostada
    vec3(1.10, 0.42, 0.28),   // 2 bengara (rojo oxido)
    vec3(0.28, 0.27, 0.30),   // 3 laca negra
    vec3(0.55, 0.62, 0.80),   // 4 gris azulado
    vec3(0.62, 0.78, 0.55),   // 5 verde apagado
    vec3(1.20, 0.62, 0.30),   // 6 naranja caqui
    vec3(1.00, 1.00, 1.00));  // 7 neutro
const vec3 kAccentPaint[8] = vec3[](
    vec3(0.17, 0.22, 0.48),   // 0 indigo
    vec3(0.52, 0.33, 0.18),   // 1 pardo te
    vec3(1.00, 1.00, 1.00),   // 2 blanco
    vec3(0.66, 0.18, 0.12),   // 3 rojo granza
    vec3(0.22, 0.38, 0.26),   // 4 verde
    vec3(0.17, 0.16, 0.19),   // 5 carbon
    vec3(0.80, 0.62, 0.26),   // 6 ocre
    vec3(0.40, 0.22, 0.42));  // 7 purpura

// Viento: vaiven por instancia (fase segun su posicion en el mundo) + rafagas lentas.
// Desplaza mas cuanto mas alto esta el vertice en espacio de modelo (la base queda fija).
// Ola de rafaga: frente ancho que recorre el campo en la direccion del viento (0..1)
float gustWave(Instance inst) {
    vec3 basePos = inst.model[3].xyz + frame.cameraWorld.xyz;
    float x = dot(basePos.xz, normalize(vec2(1.0, 0.45)));
    float s = sin(x * 0.075 - frame.cameraWorld.w * 1.3) * 0.5 + 0.5;
    return smoothstep(0.55, 1.0, s) * (0.7 + 0.3 * sin(dot(basePos.xz, vec2(0.021, -0.013)) + frame.cameraWorld.w * 0.2));
}

vec3 windOffset(Instance inst, vec3 localPos, float weight) {
    float w = inst.params.w * weight;
    if (w <= 0.0) return vec3(0.0);
    vec3 basePos = inst.model[3].xyz + frame.cameraWorld.xyz;
    float t = frame.cameraWorld.w;
    float phase = dot(basePos.xz, vec2(0.131, 0.071));
    float gust = 0.65 + 0.35 * sin(t * 0.37 + phase * 0.21);
    float sway = sin(t * 1.7 + phase) * 0.7 + sin(t * 4.1 + phase * 2.3 + localPos.x * 3.0 + localPos.z * 2.0) * 0.3;
    float h = max(localPos.y, 0.0);
    return normalize(vec3(1.0, 0.0, 0.45)) * (sway * gust * w * h * 0.06 + gustWave(inst) * w * h * 0.07);
}

// Skinning (Renderer::drawSkinned): la instancia de la malla marca en model[0].w (0 en una matriz afin) el
// indice de su primer hueso + 1; los huesos son las instancias que siguen, con el model de la pose de enlace
// al mundo (relativo a la camara). El campo fx del vertice lleva dos huesos (8 bits cada uno) y el peso del
// segundo (16 bits); la UV queda libre para el atlas pintado del personaje (unorm16 sobre [-0.5, 1.5]).
// Con el bit de tarjeta, la parte lleva recorte por alfa (pelo, pestanas).
bool isSkinned(Instance inst) { return inst.model[0].w > 0.5; }
void skinVertex(Instance inst, vec3 p, vec3 n, out vec3 rp, out vec3 rn) {
    const int base = int(inst.model[0].w + 0.5) - 1;
    const mat4 A = instances[base + int(inFx & 255u)].model;
    const mat4 B = instances[base + int((inFx >> 8) & 255u)].model;
    const float w = float(inFx >> 16) / 65535.0;
    rp = mix((A * vec4(p, 1.0)).xyz, (B * vec4(p, 1.0)).xyz, w);
    rn = normalize(mix(mat3(A) * n, mat3(B) * n, w));
}

#ifdef SHADOW_PASS
layout(push_constant) uniform Push { mat4 lightViewProj; } pc;
layout(location = 0) out vec2 sUV;
layout(location = 1) flat out float sLayer;  // capa de la tarjeta, -1 = opaca
void main() {
    Instance inst = instances[gl_InstanceIndex];
    vec4 rel = inst.model * vec4(inPos, 1.0);
    rel.xyz += windOffset(inst, inPos, inColor.a);
    sUV = inUV;
    if (isSkinned(inst)) {
        vec3 rn;
        skinVertex(inst, inPos, inNormal, rel.xyz, rn);
        rel.w = 1.0;
        sUV = inUV * 2.0 - 0.5;
    }
    sLayer = ((inSurface >> 24) & 1u) != 0u ? float(inSurface & 255u) - 1.0 : -1.0;
    gl_Position = pc.lightViewProj * rel;
}
#else
layout(location = 0) out Vout { VARYINGS } vout;
void main() {
    Instance inst = instances[gl_InstanceIndex];
    vec4 rel = inst.model * vec4(inPos, 1.0);
    rel.xyz += windOffset(inst, inPos, inColor.a);
    // modelo = giro * escala (por ejes): la inversa traspuesta es el modelo con cada columna
    // dividida por su escala al cuadrado (sin invertir una matriz por vertice)
    const mat3 m3 = mat3(inst.model);
    vec3 N = normalize(m3 * (inNormal / vec3(dot(m3[0], m3[0]), dot(m3[1], m3[1]), dot(m3[2], m3[2]))));
    const bool skinned = isSkinned(inst);
    if (skinned) {
        skinVertex(inst, inPos, inNormal, rel.xyz, N);
        rel.w = 1.0;
    }
    vec4 material = vec4(inst.color.rgb * inColor.rgb, inst.color.a);
    float ownScale = 1.0;
    const uvec4 ib = uvec4(inst.color * 255.0 + 0.5);
    // 249 = pintura ya horneada en el vertice (lotes de muros de la ciudad: varias casas en una malla)
    if (inst.params.w == 0.0 && (ib.a >> 4) == 14u && inColor.a > 0.974 && inColor.a < 0.9995) {
        const uint code = uint(inColor.a * 255.0 + 0.5);
        vec3 paint = inst.color.rgb;
        if (code == 250u) paint = kAccentPaint[ib.r & 7u];
        else if (code == 252u || code == 249u) paint = vec3(1.0);
        else if (code == 253u) paint = kTrimPaint[(ib.b & 3u) | ((ib.g & 1u) << 2)];
        else if (code == 254u) paint = kRoofPaint[ib.a & 15u] / 0.95;
        material.rgb = inColor.rgb * paint;
        ownScale = code == 252u ? 1.0 : 0.3;
    }
    // La hierba (mucho viento) se aclara al pasar la rafaga, como un campo peinado por el aire
    float grassy = saturate(inst.params.w * 0.5 - 1.0);
    material.rgb *= 1.0 + gustWave(inst) * grassy * inColor.a * 0.45;
    vout.relPos = rel.xyz;
    vout.normal = N;
    vout.material = material;
    vout.vDiffuse = vec3(0.0);
    vout.vSpecular = inst.params.rgb;  // en modo per-pixel se reutiliza para el emisivo
    vout.viewDepth = -(frame.view * rel).z;
    vout.surf = vec4(float(inSurface & 255u), float((inSurface >> 8) & 255u) / 16.0, float((inSurface >> 16) & 255u) / 255.0 * ownScale, 0.0);
    vout.localPos = inPos;
    vout.localNormal = inNormal;
    // prelight del vertice: sol (sombra horneada por hora) y oclusion ambiental horneada en la malla
    // el suelo oscuro alrededor (pie de muros, bajo las copas) sube por la base de la malla
    float occ = float(inSurface >> 25) / 127.0;
    float nearGround = 1.0 - smoothstep(0.0, 2.5, inPos.y);
    occ = 1.0 - (1.0 - occ) * (1.0 - prelightSky(rel.xyz) * nearGround * 0.8);
    vout.prelit = vec2(prelightSun(rel.xyz, N), occ);
    // MatFX: id + direccion del sol en el espacio de la malla (para el relieve "emboss")
    vout.fx = vec4(float(inFx), inFx != 0u ? normalize(transpose(mat3(inst.model)) * frame.lightDir.xyz) : vec3(0.0, 1.0, 0.0));
    if (skinned) {  // personaje: luz de personaje (shading.glsl) y atlas por UV (la UV viaja en localPos.xy)
        vout.surf.w = -1.0;
        vout.fx = vec4(0.0, 0.0, 1.0, 0.0);
        vout.localPos = vec3(inUV * 2.0 - 0.5, 0.0);
        if (((inSurface >> 24) & 1u) != 0u) vout.surf.w = -2.0;  // con recorte por alfa
    } else if (((inSurface >> 24) & 1u) != 0u) {  // tarjeta: la UV viaja en localPos.xy
        vout.localPos = vec3(inUV, 0.0);
        vout.surf.w = 1.0;
    }
    if (frame.lighting.x == LIGHT_PER_VERTEX) {
        LightResult l = evalDirectional(N, normalize(-rel.xyz), frame.lightDir.xyz, frame.lightColor.rgb, material.a,
                                        frame.lightingParams.y);
        vout.vDiffuse = l.diffuse;
        vout.vSpecular = l.specular;
    } else if (frame.lighting.x == LIGHT_VERTEX_EMULATED) {
        // per-vertex emulado (shading.glsl): N.L y brillo del vertice sin el color del sol
        // (vSpecular sigue llevando el emisivo de la instancia)
        LightResult l = evalDirectional(N, normalize(-rel.xyz), frame.lightDir.xyz, vec3(1.0), material.a, frame.lightingParams.y);
        vout.vDiffuse = vec3(l.diffuse.x, l.specular.x, 0.0);
    }
    gl_Position = psxSnap(frame.viewProj * rel);
}
#endif
