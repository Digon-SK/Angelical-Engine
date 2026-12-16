// Composicion de iluminacion para todos los modos (terreno y mallas)
#ifndef HZ_SHADING_GLSL
#define HZ_SHADING_GLSL
#define USE_SHADOWS 1
#ifdef BARY_EMULATION
#extension GL_EXT_fragment_shader_barycentric : require
#endif
#include "common.glsl"
#include "vertex_io.glsl"

#ifdef BARY_EMULATION
// Emulacion por baricentricas: cada salida del vertex shader llega SIN interpolar, como los 3
// valores de los vertices del triangulo; el fragment interpola lo que necesita con
// gl_BaryCoordEXT (perspectiva-correcta, igual que la interpolacion fija) y ademas evalua la
// luz en cada vertice. Mismas ubicaciones que el bloque VARYINGS de vertex_io.glsl.
layout(location = 0) pervertexEXT in vec3 pvRelPos[3];
layout(location = 1) pervertexEXT in vec3 pvNormal[3];
layout(location = 2) pervertexEXT in vec4 pvMaterial[3];
layout(location = 3) pervertexEXT in vec3 pvDiffuse[3];
layout(location = 4) pervertexEXT in vec3 pvSpecular[3];
layout(location = 5) pervertexEXT in float pvViewDepth[3];
layout(location = 6) pervertexEXT in vec4 pvSurf[3];
layout(location = 7) pervertexEXT in vec3 pvLocalPos[3];
layout(location = 8) pervertexEXT in vec3 pvLocalNormal[3];
layout(location = 9) pervertexEXT in vec2 pvPrelit[3];
layout(location = 10) pervertexEXT in vec4 pvFx[3];
struct VinData { VARYINGS };
VinData vin;
#define BARY_LERP(a) (a[0] * gl_BaryCoordEXT.x + a[1] * gl_BaryCoordEXT.y + a[2] * gl_BaryCoordEXT.z)
void loadVaryings() {
    vin.relPos = BARY_LERP(pvRelPos);
    vin.normal = BARY_LERP(pvNormal);
    vin.material = BARY_LERP(pvMaterial);
    vin.vDiffuse = BARY_LERP(pvDiffuse);
    vin.vSpecular = BARY_LERP(pvSpecular);
    vin.viewDepth = BARY_LERP(pvViewDepth);
    vin.surf = BARY_LERP(pvSurf);
    vin.localPos = BARY_LERP(pvLocalPos);
    vin.localNormal = BARY_LERP(pvLocalNormal);
    vin.prelit = BARY_LERP(pvPrelit);
    vin.fx = vec4(pvFx[0].x, BARY_LERP(pvFx).yzw);  // el id no se interpola
}
#define triPos pvRelPos
#define triNormal pvNormal
#define bary gl_BaryCoordEXT
#else
layout(location = 0) in Vin { VARYINGS } vin;
void loadVaryings() {}
#ifdef VERTEX_EMULATION
// Datos del triangulo completo entregados por el geometry shader
layout(location = 11) flat in vec3 triPos[3];
layout(location = 14) flat in vec3 triNormal[3];
layout(location = 17) in vec3 bary;
#endif
#endif

layout(location = 0) out vec4 outColor;

// Cel shading: diffuse cuantizado en bandas con transicion suave + especular duro + rim
LightResult evalCel(vec3 N, vec3 V, vec3 L, vec3 radiance, float shadow, float roughness) {
    LightResult r;
    float bands = float(max(frame.lighting.y, 1));
    float ndl = max(dot(N, L), 0.0) * shadow;
    float level = ndl * bands;
    float stepped = floor(level);
    // borde antialiasado entre bandas (ancho = derivada en pantalla)
    float edge = max(fwidth(level) * 1.5, 1e-3);
    float q = (stepped + smoothstep(1.0 - edge, 1.0, fract(level))) / bands;
    r.diffuse = radiance * q;
    vec3 H = normalize(L + V);
    // brillo duro: mas pequeno y debil cuanto mas rugoso (la tierra casi no brilla)
    float gloss = saturate(1.0 - roughness);
    float spec = step(mix(0.999, 0.97, gloss), max(dot(N, H), 0.0)) * step(0.01, ndl) * gloss * gloss;
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0) * frame.lightingParams.x;
    r.specular = radiance * spec * 0.6 * frame.lightingParams.y + (radiance * 0.15 + frame.ambientSky.rgb) * rim * step(0.05, ndl);
    return r;
}


// Estilo grafico: dos tonos planos (luz / sombra tintada), sin brillos. La frontera entre
// ambos se "pinta a spray": un punteado fijo en el mundo que se deshace hacia la sombra.
vec3 evalGraphic(vec3 albedo, vec3 N, vec3 L, float shadow, vec3 relPos, float viewDepth) {
    float ndl = dot(N, L);
    float lit = saturate(ndl) * shadow;
    vec3 world = relPos + frame.cameraWorld.xyz;
    const float threshold = 0.22;
    float edge = max(fwidth(lit) * 1.2, 1e-3);
    float hard = smoothstep(threshold - edge, threshold + edge, lit);
    // Cerca de la camara la frontera luz/sombra se resuelve con puntos de spray: la cobertura
    // de luz crece de 0 (sombra) a 1 (luz) a lo largo de una banda ancha alrededor del umbral.
    float near = saturate(1.0 - viewDepth / 45.0) * frame.gLight.w;
    float t = hard;
    if (near > 0.0) {
        float coverage = saturate((lit - threshold) / 0.14 + 0.5);
        float dots = max(sprayDots(world, N, coverage, 30.0), step(0.97, coverage));
        t = mix(hard, dots, near);
    }
    vec3 light = frame.gLight.rgb;
    vec3 shade = frame.gShadow.rgb * (0.92 + 0.08 * N.y);
    return albedo * mix(shade, light, t);
}

// Luz de personaje (jugador y peatones; mallas con skinning, mesh.vert), al estilo de ICO: envolvente y
// lavada. El sol rodea el cuerpo sin un terminador duro, la sombra no lo apaga del todo, el cielo lo rellena
// con fuerza y la silueta se enciende a contraluz (el bloom la convierte en el halo de los personajes de
// ICO). Los colores salen algo desaturados, como la imagen blanqueada del juego.
vec3 characterLight(vec3 albedo, vec3 N, vec3 V, vec3 L, vec3 radiance, float shadow, float aoAmb) {
    const float ndl = dot(N, L);
    float wrap = saturate((ndl + 0.6) / 1.6);
    wrap = wrap * wrap * (3.0 - 2.0 * wrap);
    const float sh = mix(0.4, 1.0, shadow);
    // el cielo rellena con su intensidad mas que con su color (sin el tinte azul que vuelve lila la piel)
    const vec3 ambC = ambientLight(N);
    const vec3 amb = mix(ambC, vec3(dot(ambC, vec3(0.333))), 0.75) * 0.95 * mix(0.8, 1.0, aoAmb);
    // el borde de la sombra se calienta un poco (luz que atraviesa la piel)
    const vec3 diffuse = radiance * (wrap * sh * 0.80) * mix(vec3(1.0, 0.86, 0.76), vec3(1.0), smoothstep(0.0, 0.5, ndl));
    // halo de la silueta: mas fuerte a contraluz; el cielo lo mantiene suave en la sombra
    const float fres = pow(1.0 - saturate(dot(N, V)), 3.0);
    const float back = 0.25 + 0.75 * saturate(dot(-V, L));
    const float skyL = dot(frame.ambientSky.rgb, vec3(0.333));
    const vec3 rim = (radiance * (back * sh * 0.32) + vec3(skyL * 0.30)) * fres;
    vec3 c = albedo * (amb + diffuse) + rim * (0.12 + albedo * 1.2);
    const float l = dot(c, vec3(0.299, 0.587, 0.114));
    return mix(vec3(l), c, 0.92);
}

// Material de personaje al estilo de ICO (mesh.frag lo rellena; -1 = no lo es)
float gIcoSpec = -1.0;  // mascara de brillo: el alfa de la textura <nombre>_l
int gIcoRef = -1;       // capa del mapa esferico <nombre>_ref (-1 = ninguno)

// Luz de los personajes de ICO, sacada del ejecutable de PS2 (SCES-50760, seki/src):
//  1) Matrix.c _MakeNormalLightMatrix/_MakeLightColorMatrix: luz de vertice = ambiente + suma de luces
//     direccionales (Lambert puro, sin envolver), y la GS la multiplica por la textura en modo MODULATE
//     (0x80 = 1,0: el color de vertice llega hasta 2x, la textura se puede quemar)
//  2) Packet.c pac_getTextureInfo busca "<textura>_l": si existe, RegistPacket.c reg_dispNObj dibuja la malla
//     otra vez con el microcodigo de especular y ALPHA = 0x48 ((Cs - 0) * As + Cd): un brillo blanco SUMADO,
//     pesado por el alfa de la textura _l (mejillas, nariz, frente; el tejido de la ropa)
//  3) si existe "<textura>_ref", una tercera pasada con el microcodigo de reflejo: un mapa esferico (UV = normal
//     en espacio de vista) sumado igual (ojos, cuernos)
// Lo blanquecino del juego viene despues (bloom y "feedback" de pantalla), no de la luz.
vec3 icoLight(vec3 albedo, float specMask, int refLayer, vec3 N, vec3 V, vec3 L, vec3 radiance, float shadow, float aoAmb) {
    const float ndl = max(dot(N, L), 0.0);
    // el AMB de los escenarios de ICO es fuerte y casi gris (Light.c light_getAmbientLight): el lado en
    // sombra se lee entero. El cielo del motor es mucho mas tenue que el sol y azul: se lleva a una fraccion
    // fija del sol y se acerca al gris
    const vec3 ambC = ambientLight(N);
    const float ambL = max(dot(ambC, vec3(0.299, 0.587, 0.114)), 1e-4);
    const float sunL = dot(radiance, vec3(0.299, 0.587, 0.114));
    const vec3 amb = mix(ambC / ambL, vec3(1.0), 0.6) * max(ambL, sunL * 0.42);
    vec3 vtx = amb * mix(0.85, 1.0, aoAmb) + radiance * (ndl * shadow);
    vtx = min(vtx, vec3(2.0 / max(frame.ambientSky.w, 1e-3)));
    vec3 c = albedo * vtx;
    // pasada de especular: Blinn por vertice de la luz principal, blanco, por la mascara _l
    const vec3 H = normalize(L + V);
    const float sp = pow(max(dot(N, H), 0.0), 12.0) * step(0.0, dot(N, L));
    c += radiance * (sp * shadow * 0.55 * specMask);
    // pasada de reflejo: mapa esferico de PS2 (normal en vista -> UV), con el nivel de luz del vertice
    if (refLayer >= 0) {
        const vec3 nv = normalize(mat3(frame.view) * N);
        const vec2 uv = vec2(nv.x, -nv.y) * 0.5 + 0.5;
        const float lvl = dot(vtx, vec3(0.299, 0.587, 0.114));
        c += cardSample(uv, refLayer).rgb * lvl;
    }
    return c;
}

vec3 shadeSurface(vec3 albedo, float roughness, vec3 emissive) {
    vec3 relPos = vin.relPos;
    vec3 N = normalize(vin.normal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(-relPos);
    vec3 L = frame.lightDir.xyz;
    vec3 radiance = frame.lightColor.rgb;
    // Sombras: prelight horneado contra el sol del momento (por defecto) o mapas en cascada
    // Prelight (por defecto): la luz del sol y la oclusion ambiental se evaluan en los VERTICES y
    // llegan interpoladas por el triangulo (vin.prelit), igual que la luz horneada en el color de
    // vertice de los juegos de PS2: sombras y rincones oscuros con bordes angulosos que siguen la
    // malla. Solo las manchas bajo los personajes se calculan por pixel.
    const bool vertexLit = frame.lighting.x == LIGHT_PER_VERTEX || frame.lighting.x == LIGHT_VERTEX_EMULATED;
    float shadow;
    if (frame.lightDir.w > 0.5) {
#ifdef VERTEX_EMULATION
        shadow = shadowPrelit(relPos, N, vin.viewDepth);  // mapas en cascada leidos en una rejilla (luz horneada)
#else
        shadow = shadowFactor(relPos, N, vin.viewDepth);
#endif
    } else if (vertexLit) {
        shadow = (frame.prelightMix.z < 0.5 ? 1.0 : saturate(vin.prelit.x)) * blobShadows(relPos);
    } else {
        shadow = prelightShadow(relPos, N);
    }
    // oclusion ambiental horneada: apaga el ambiente y parte de la luz directa (aleros, hondonadas)
    const float occ = saturate(vin.prelit.y) * frame.prelitParams.x;
    const float aoAmb = 1.0 - occ;
    const float aoSun = 1.0 - occ * frame.prelitParams.y;
    shadow *= aoSun;
    vec3 ambient = ambientLight(N) * aoAmb;
    vec3 color;

#ifdef VERTEX_EMULATION
    // "Per-vertex emulado": cada fragmento evalua el MISMO modelo de luz que el vertex shader
    // Gouraud, pero en los 3 vertices de su triangulo (posicion y normal entregadas por el
    // geometry shader), y lo interpola con las baricentricas perspectiva-correctas: el resultado
    // es identico al per-vertex (brillos lavados, facetas, luz que "salta" entre vertices),
    // incluido el ambiente hemisferico. Como el calculo ocurre en el fragmento, se le pueden
    // sumar tecnicas por pixel: sombras, texturas, niebla, luces locales, etc.
    // El vertex shader ya evaluo ese modelo en cada vertice (vDiffuse.x = N.L, .y = brillo, sin el
    // color del sol) y aqui llega interpolado con las mismas baricentricas: es la misma suma que
    // evaluarlo en los 3 vertices dentro del fragmento, a un tercio del coste. El ambiente es lineal
    // en N.y, asi que basta la normal interpolada (sin renormalizar) para promediar los 3 vertices.
    vec3 d = radiance * vin.vDiffuse.x, s = radiance * vin.vDiffuse.y;
    vec3 a = ambientLight(vin.normal) * aoAmb;
    // capas per-pixel sobre la luz de vertice: la sombra solo atenua la luz directa
    color = albedo * (a + d * shadow) + s * shadow;
#else
    int mode = frame.lighting.x;
    if (mode == LIGHT_PER_VERTEX) {
        color = albedo * (ambient + vin.vDiffuse * shadow) + vin.vSpecular * shadow;
    } else if (mode == LIGHT_GRAPHIC) {
        // la paleta ya esta en valores de pantalla: se compensa la exposicion automatica
        color = evalGraphic(albedo, N, L, shadow, relPos, vin.viewDepth) / max(frame.ambientSky.w, 1e-3);
        emissive /= max(frame.ambientSky.w, 1e-3);
    } else if (mode == LIGHT_CEL) {
        LightResult l = evalCel(N, V, L, radiance, shadow, roughness);
        // ambiente aplanado: sin degradado arriba/abajo, pero conservando su intensidad
        // (cuantizarlo en valores absolutos lo anulaba de noche)
        vec3 flatAmbient = mix(frame.ambientGround.rgb, frame.ambientSky.rgb, 0.5 + 0.5 * step(0.0, N.y));
        color = albedo * (flatAmbient + l.diffuse) + l.specular;
    } else {
        LightResult l = evalDirectional(N, V, L, radiance, roughness, frame.lightingParams.y);
        color = albedo * (ambient + l.diffuse * shadow) + l.specular * shadow;
    }
#endif
    if (vin.surf.w < -0.5 && frame.lighting.x != LIGHT_GRAPHIC)
        color = gIcoSpec >= 0.0 ? icoLight(albedo, gIcoSpec, gIcoRef, N, V, L, radiance, shadow, aoAmb)
                                : characterLight(albedo, N, V, L, radiance, shadow, aoAmb);
    // Faroles (de noche): luz calida puntual, atenuacion suave hasta su radio y algo de luz envolvente
    // (la llama ilumina tambien lo que no la mira de frente, como el relleno de las luces de la epoca)
    const int nl = vin.viewDepth < 140.0 ? int(frame.lightInfo.x) : 0;  // lejos, su luz no se distingue
    for (int i = 0; i < nl; ++i) {
        const vec4 lp = frame.lights[i * 2];
        const vec3 d = lp.xyz - relPos;
        const float d2 = dot(d, d), r2 = lp.w * lp.w;
        if (d2 >= r2) continue;
        float att = 1.0 - d2 / r2;
        att *= att;
        const float ndl = max(dot(N, d * inversesqrt(max(d2, 1e-4))), 0.0) * 0.75 + 0.25;
        color += albedo * frame.lights[i * 2 + 1].rgb * (att * ndl);
    }
    color += emissive;
    if (frame.prelitParams.z > 0.5) return vec3(saturate(vin.prelit.x), 1.0 - saturate(vin.prelit.y), 0.0) / max(frame.ambientSky.w, 1e-3);
    return applyFog(color, relPos);
}
#endif
