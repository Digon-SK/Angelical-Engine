#version 450
#extension GL_GOOGLE_include_directive : require
#include "shading.glsl"

// MatFX (engine/render/MatFX.h): 4 vec4 por efecto
//   e0 = reflejo (coef, capa del mapa de entorno, fresnel, 1 = vector reflejado)
//   e1 = relieve (coef, capa (-1 = la de la superficie), baldosa (0 = la de la superficie), -)
//   e2 = doble pasada (capa (-1 = ninguna), modo, baldosa, fuerza)
//   e3 = UV animada (desplazamiento u, v en m/s, amplitud del vaiven, frecuencia)
layout(std430, set = 0, binding = 9) readonly buffer MatFXTable { vec4 matfx[]; };
layout(set = 0, binding = 10) uniform sampler2DArray envTex;

float fxLum(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main() {
    loadVaryings();
    vec3 emissive = frame.lighting.x == LIGHT_PER_VERTEX ? vec3(0.0) : vin.vSpecular;
    vec3 albedo = vin.material.rgb;
    const int fxId = int(vin.fx.x + 0.5);
    const bool hasFx = fxId > 0;
    vec4 e0 = vec4(0.0), e1 = vec4(0.0, -1.0, 0.0, 0.0), e2 = vec4(-1.0, 0.0, 1.0, 0.0), e3 = vec4(0.0);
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
    vec3 lp = vin.localPos;
    if (hasFx && (e3.x != 0.0 || e3.y != 0.0 || e3.z != 0.0)) {
        vec2 sc = e3.xy * t + e3.z * vec2(sin(t * e3.w), cos(t * e3.w * 0.73));
        if (card) lp.xy += sc;
        else lp += vec3(sc.x, sc.y, sc.x);
    }
    const vec3 nL = normalize(vin.localNormal);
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
            vec4 tx = cardSample(lp.xy, layer);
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
                vec3 detail = albedo * clamp(tx.rgb / max(surfaceMean(layer), vec3(0.02)), vec3(0.0), vec3(2.6));
                albedo = mix(detail, tx.rgb, vin.surf.z);
            }
        }
    } else if (vin.surf.w < -0.5) {
        // Personaje: atlas pintado por UV (cara, pelo, pliegues). own = 1: el color es el de la textura;
        // own = 0: la textura (gris medio = neutro) da el detalle sobre el color de la tela
        if (layer >= 0 && frame.worldMap2.w > 0.5) {
            const vec4 tx4 = cardSample(lp.xy, layer);
#ifndef MESH_SOLID
            if (vin.surf.w < -1.5 && tx4.a < 0.5) discard;
#endif
            const vec3 tx = tx4.rgb;
            albedo = mix(albedo * tx * 2.0, albedo * tx, vin.surf.z);
            // material de ICO (byte de baldosa con el bit 7): el alfa de las texturas opacas es la mascara _l
            const uint mb = uint(vin.surf.y * 16.0 + 0.5);
            if (mb >= 128u) {
                gIcoSpec = vin.surf.w < -1.5 ? 0.0 : tx4.a;
                gIcoRef = int(mb & 127u) - 1;
            }
        }
    } else if (layer >= 0 && texOn) {
        vec4 tx = triplanar(lp, nL, layer, tile);
        vec3 detail = albedo * clamp(tx.rgb / max(surfaceMean(layer), vec3(0.02)), vec3(0.0), vec3(2.6));
        albedo = mix(detail, tx.rgb, vin.surf.z);
        // Relieve "emboss": la textura contra si misma desplazada hacia el sol (1,5 texeles)
        // (solo de cerca: a mas de 60 m el relieve de 1,5 texeles no ocupa ni un pixel)
        if (e1.x > 0.0 && vin.viewDepth < 60.0) {
            int bl = e1.y < 0.0 ? layer : int(e1.y + 0.5);
            float bt = e1.z > 0.0 ? e1.z : tile;
            vec3 Ll = normalize(vin.fx.yzw);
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
        vec4 t2 = card ? surfaceSample(lp.xy * e2.z, l2) : triplanar(lp, nL, l2, e2.z);
        int mode = int(e2.y + 0.5);
        float k = e2.w;
        if (mode == 0) albedo *= mix(vec3(1.0), clamp(t2.rgb / max(surfaceMean(l2), vec3(0.02)), vec3(0.0), vec3(2.0)), k);
        else if (mode == 1) albedo = mix(albedo, t2.rgb, k * t2.a);
        else if (mode == 2) {
            // parches: manchas de varios metros en el mundo (musgo, polvo, humedad)
            vec3 w = vin.relPos + frame.cameraWorld.xyz;
            float m = smoothstep(0.48, 0.62, vnoise3(w * 0.35) * 0.7 + vnoise3(w * 1.3) * 0.3);
            albedo = mix(albedo, t2.rgb, k * m * t2.a);
        } else albedo += t2.rgb * k;
    }

    // Reflejo: mapa esferico de 64 px sumado encima de la luz (como la pasada extra de la epoca)
    if (e0.x > 0.0) {
        vec3 N = normalize(vin.normal);
        if (!gl_FrontFacing) N = -N;
        vec3 V = normalize(-vin.relPos);
        vec2 uv;
        if (e0.w > 0.5) {
            vec3 r = mat3(frame.view) * reflect(-V, N);
            float m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));
            uv = r.xy / max(m, 1e-3) + 0.5;
        } else {
            uv = (mat3(frame.view) * N).xy * 0.5 + 0.5;  // normal en espacio de camara
        }
        uv.y = 1.0 - uv.y;
        vec3 env = textureLod(envTex, vec3(uv, e0.y), 0.0).rgb;
        float fres = mix(1.0, pow(1.0 - saturate(dot(N, V)), 2.0) * 1.6 + 0.15, e0.z);
        // el reflejo toma la luz del cielo del momento (de noche casi desaparece) y se apaga en la
        // oclusion horneada
        vec3 skyLight = frame.ambientSky.rgb * 2.2 + frame.lightColor.rgb * 0.12 * saturate(vin.prelit.x);
        emissive += env * skyLight * e0.x * fres * (1.0 - saturate(vin.prelit.y) * 0.7);
    }
#ifdef FOLIAGE_EDGE
    if (cover >= 0.995) discard;  // tarjeta sin textura: ya esta entera en la pasada opaca
#endif
    outColor = vec4(shadeSurface(albedo, vin.material.a, emissive), cover);
}
