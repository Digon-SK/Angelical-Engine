#version 450
#extension GL_GOOGLE_include_directive : require
#define USE_SHADOWS 1
#include "sky.glsl"

layout(location = 0) in vec3 inRel;
layout(location = 1) in float inViewDepth;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec4 inInfo;
layout(location = 4) in vec3 inTint;
layout(location = 0) out vec4 outColor;

// Rizado solo en la normal: 3 capas de ruido que se desplazan en direcciones distintas (sin
// patron periodico que produzca moire). Cada capa se apaga cuando su frecuencia supera lo que
// el pixel puede resolver ('pix' = metros por pixel): sin aliasing a 448 lineas.
vec2 noiseGrad(vec2 q) {
    const float e = 0.2;
    float c = valueNoise(q);
    return vec2(valueNoise(q + vec2(e, 0.0)) - c, valueNoise(q + vec2(0.0, e)) - c) / e;
}
vec2 rippleGrad(vec2 p, float t, float pix) {
    const vec3 L[3] = vec3[3](vec3(0.16, 0.65, 0.0), vec3(0.42, 0.26, 1.0), vec3(1.05, 0.10, 2.0));  // frecuencia, amplitud, semilla
    vec2 g = vec2(0.0);
    for (int i = 0; i < 3; ++i) {
        float f = L[i].x;
        float fade = saturate(1.3 - pix * f * 2.2);
        if (fade <= 0.0) break;
        vec2 drift = vec2(cos(L[i].z * 2.1 + 0.6), sin(L[i].z * 2.1 + 0.6)) * (0.35 + 0.25 * L[i].z) * t;
        g += noiseGrad(p * f + drift + L[i].z * 13.7) * (L[i].y * f * fade);
    }
    return g;
}

void main() {
    vec3 world = inRel + frame.cameraWorld.xyz;
    float t = frame.cameraWorld.w;
    int mode = int(inInfo.w + 0.5);
    float level = inInfo.z;
    bool hasMap = frame.worldMap2.y > 0.5;

    // recorte con el mapa: el mar no se dibuja sobre los lagos y cada lago solo en su cuenca
    if (hasMap && mode != 2) {
        float wl = frame.worldMap.w + textureLod(mapHeightTex, mapUV(world.xz), 0.0).g * frame.worldMap2.x;
        if (mode == 0 && wl > 0.5) discard;
        if (mode == 1 && wl < level - 0.5 * (level + 1000.0)) discard;
        // rios: solo en la franja de su cauce; los lagos no se dibujan sobre el cauce que sale de ellos
        // el borde lo marca el relieve horneado (bilineal, suave): el cauce del mapa queda bajo el nivel y
        // la vega por encima. Asi no depende del detalle de la malla del terreno, que de lejos es gruesa.
        if (mode == 3 && (!mapIsRiver(world.xz) || mapTerrainHeight(world.xz) > level + 0.25)) discard;
        if (mode == 1 && mapIsRiver(world.xz)) discard;
    }

    // profundidad real (con el relieve del mapa); en el mar abierto, sin mapa, siempre hondo
    float ground = hasMap ? mapTerrainHeight(world.xz) : level - 50.0;
    float depth = mode >= 2 ? inInfo.x : max(level - ground, 0.0);
    // puerto en calma: fondos excavados que el mapa no conoce -> hondo, sin espuma de orilla
    bool calm = mode == 0 && all(greaterThan(world.xz, frame.calmWater.xy)) && all(lessThan(world.xz, frame.calmWater.zw));
    if (calm) depth = 12.0;

    float detail = saturate(1.0 - inViewDepth / 1500.0);
    float pix = max(length(fwidth(world.xz)), 1e-3);
    // en los rios el rizado viaja con la corriente
    vec2 rp = mode == 3 ? world.xz - inTint.xy * (0.8 + inTint.z * 30.0) * t : world.xz;
    vec2 g = rippleGrad(rp, t, pix) * detail * (mode >= 1 ? 0.6 : 1.0);
    vec3 N = normalize(inNormal + vec3(-g.x * 1.6, 0.0, -g.y * 1.6));
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(-inRel);
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    vec3 R = reflect(-V, N);
    R.y = abs(R.y);
    vec3 reflection = skyColor(R, false);

    // color del agua: turquesa en los mares de coral del sur, azul acero al norte, verde en lagos
    // (mundo a escala 1:40: Ryukyu por debajo de ~29.8 N, Hokkaido por encima de ~41.5 N)
    float tropic = smoothstep(17000.0, 21000.0, world.z);
    float north = smoothstep(-10000.0, -17000.0, world.z);
    vec3 deepCol = mix(mix(vec3(0.012, 0.05, 0.085), vec3(0.01, 0.06, 0.10), tropic), vec3(0.015, 0.04, 0.06), north);
    vec3 shallowCol = mix(vec3(0.05, 0.20, 0.20), vec3(0.06, 0.42, 0.42), tropic);
    if (mode == 1) {
        deepCol = vec3(0.01, 0.045, 0.05);
        shallowCol = vec3(0.05, 0.14, 0.10);
    }
    if (mode == 2) {  // agua de paraje: verde esmeralda de garganta, estanque claro...
        shallowCol = inTint;
        deepCol = inTint * 0.22;
    }
    if (mode == 3) {  // rio: verde azulado; los de montana, turquesa lechoso (agua de deshielo)
        float alpine = smoothstep(120.0, 320.0, level);
        shallowCol = mix(vec3(0.06, 0.16, 0.14), vec3(0.07, 0.29, 0.30), alpine);
        deepCol = shallowCol * 0.3;
    }
    float shallow = exp(-depth * (mode >= 1 ? 0.35 : 0.18));
    vec3 light = frame.ambientSky.rgb + frame.lightColor.rgb * 0.08;
    vec3 body = mix(deepCol, shallowCol, shallow) * light;

    if (frame.lighting.x == LIGHT_GRAPHIC) {
        // estilo grafico: agua plana en bandas limpias (no degradado), reflejos en motas
        vec3 c0 = mix(vec3(0.20, 0.36, 0.55), vec3(0.24, 0.62, 0.66), tropic);
        vec3 c1 = mix(vec3(0.33, 0.62, 0.70), vec3(0.40, 0.84, 0.80), tropic);
        if (mode >= 1) { c0 = vec3(0.22, 0.42, 0.48); c1 = vec3(0.34, 0.58, 0.56); }
        vec3 c = mix(c0, c1, step(0.45, shallow));
        c = mix(c, pow(frame.gHorizon.rgb, vec3(1.0 / 2.2)), step(0.55, fresnel) * 0.5);
        body = pow(c, vec3(2.2)) * (frame.ambientSky.rgb * 0.6 + frame.lightColor.rgb * 0.25);
        fresnel *= 0.4;
    }

    float shadow = frame.lightDir.w > 0.5 ? shadowFactor(inRel, vec3(0, 1, 0), inViewDepth) : prelightShadow(inRel, vec3(0, 1, 0));
    vec3 H = normalize(frame.lightDir.xyz + V);
    float spec = pow(max(dot(N, H), 0.0), 320.0) * 14.0 * shadow;
    vec3 col = mix(body, reflection, fresnel) + frame.lightColor.rgb * spec;

    // espuma: en las crestas mar adentro y en franjas que avanzan hacia la orilla
    float foamNoise = valueNoise(world.xz * 0.35 + vec2(t * 0.15, 0.0)) * 0.6 + valueNoise(world.xz * 1.3 - t * 0.2) * 0.4;
    float crestFoam = smoothstep(1.05, 1.5, inInfo.y + foamNoise * 0.5) * detail;
    float shoreBand = 0.5 + 0.5 * sin(depth * 2.6 + t * 1.6 + foamNoise * 3.0);
    float shoreFoam = smoothstep(1.6, 0.0, depth) * smoothstep(0.35, 0.8, shoreBand * foamNoise + smoothstep(0.4, 0.0, depth));
    float foam = saturate(max(crestFoam * 0.7, shoreFoam)) * (mode >= 1 ? 0.35 : 1.0) * (calm ? 0.25 : 1.0);
    if (mode == 2) foam = 0.0;
    if (mode == 3) {  // aguas bravas en los tramos empinados: vetas blancas a lo largo de la corriente
        vec2 fd = inTint.xy;
        vec2 fp = vec2(dot(world.xz, vec2(-fd.y, fd.x)) * 0.9, dot(world.xz, fd) * 0.25 - t * (1.0 + inTint.z * 25.0));
        float streak = valueNoise(fp) * 0.6 + valueNoise(fp * 2.3) * 0.4;
        foam = smoothstep(0.04, 0.12, inTint.z) * smoothstep(0.45, 0.8, streak) * 0.8 * detail;
    }
    vec3 foamCol = (frame.ambientSky.rgb * 0.9 + frame.lightColor.rgb * 0.35 * shadow) * 0.95;
    col = mix(col, foamCol, foam);

    col = applyFog(col, inRel);
    // orilla suave: el agua muy somera deja ver el fondo
    float alpha = mix(mix(0.55, 0.96, saturate(depth * 0.25)), 1.0, max(fresnel, foam));
    if (mode == 3) alpha *= inInfo.y;
    outColor = vec4(col, alpha);
}
