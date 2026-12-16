#define USE_SHADOWS 1
#include "sky_common.slang"

// Agua con oleaje real (desplazamiento Gerstner en el vertice).
//  modo 0 (mar): malla polar centrada en la camara, anillos cada vez mas separados con la
//                distancia: mucha densidad donde se ven las olas, casi nada en el horizonte.
//  modo 1 (lago): rejilla regular sobre la caja del lago, a su propio nivel, olas pequenas.
//  modo 3 (rios): rejilla cuadrada centrada en la camara; cada vertice toma el nivel del agua del mapa
//                (bilineal: el agua baja con el rio). Solo se ve en los texeles marcados como rio
//                (fragmentMain) y donde el cauce esta por debajo del nivel; las orillas la tapan.
struct WaterPush {
    float4 params;  // x = radio (mar) o celdas por lado (lago), y = modo, z = nivel del agua, w = anillos
    float4 box;     // lago: x,z minimo, x,z maximo (mundo)
    float4 misc;    // x = segmentos angulares, y = amplitud de ola
    float4 tint;    // modo 2 (agua de paraje): color en lo somero
};
[[vk::push_constant]] ConstantBuffer<WaterPush> pc;

struct WaterVaryings {
    [[vk::location(0)]] float3 rel;
    [[vk::location(1)]] float viewDepth;
    [[vk::location(2)]] float3 normal;
    [[vk::location(3)]] float4 info;  // x = profundidad, y = espuma de cresta, z = nivel, w = modo
    [[vk::location(4)]] float3 tint;
};
struct WaterVSOut {
    float4 position : SV_Position;
    WaterVaryings v;
};

// Suma de olas Gerstner: devuelve desplazamiento y acumula la normal
float3 gerstner(float2 p, float t, float amp, inout float3 N, out float crest) {
    float3 d = float3(0.0);
    float3 n = float3(0.0, 1.0, 0.0);
    crest = 0.0;
    // direccion dominante del oleaje (viento del oeste), cuatro trenes de ondas
    const float2 dirs[4] = {float2(0.86, 0.51), float2(0.62, 0.78), float2(0.97, -0.24), float2(0.30, 0.95)};
    const float lens[4] = {58.0, 31.0, 19.0, 11.0};
    const float amps[4] = {1.0, 0.55, 0.32, 0.18};
    for (int i = 0; i < 4; ++i) {
        float k = 2.0 * PI / lens[i];
        float c = sqrt(9.8 / k);
        float a = amp * amps[i];
        float steep = 0.55 / (k * a * 4.0 + 1e-4);
        float q = min(steep, 1.0) * 0.9;
        float f = k * (dot(dirs[i], p) - c * t);
        float s = sin(f), co = cos(f);
        d.xz += q * a * dirs[i] * co;
        d.y += a * s;
        n.xz -= dirs[i] * (k * a * co);
        n.y -= q * k * a * s;
        crest += max(s, 0.0) * a;
    }
    N = normalize(n);
    return d;
}

[shader("vertex")]
WaterVSOut vertexMain(uint vertexId : SV_VulkanVertexID) {
    WaterVSOut out_;
    int mode = int(pc.params.y + 0.5);
    float level = pc.params.z;
    float2 xz;
    int quad = vertexId / 6, corner = vertexId % 6;
    const int2 offs[6] = {int2(0, 0), int2(0, 1), int2(1, 0), int2(1, 0), int2(0, 1), int2(1, 1)};
    int2 o = offs[corner];
    if (mode == 0) {
        int segs = int(pc.misc.x), rings = int(pc.params.w);
        int ring = quad / segs + o.y, seg = quad % segs + o.x;
        // radio: progresion potencial (anillos finos cerca, gruesos lejos)
        float u = float(ring) / float(rings);
        float r = pc.params.x * pow(u, 2.6);
        float a = 2.0 * PI * float(seg) / float(segs);
        // centro ajustado a una rejilla: la malla no "nada" al moverse la camara
        float snap = 4.0;
        float2 center = floor(frame.cameraWorld.xz / snap + 0.5) * snap;
        xz = center + float2(cos(a), sin(a)) * r;
    } else if (mode == 3) {
        int cells = int(pc.params.x);
        float spacing = pc.box.x;
        float2 center = floor(frame.cameraWorld.xz / spacing + 0.5) * spacing;
        int2 c = int2(quad % cells, quad / cells) + o;
        xz = center + (float2(c) - float(cells) * 0.5) * spacing;
        level = mapWaterLevelSmooth(xz);
    } else {
        int cells = int(pc.params.x);
        int2 c = int2(quad % cells, quad / cells) + o;
        xz = lerp(pc.box.xy, pc.box.zw, float2(c) / float(cells));
    }

    float t = frame.cameraWorld.w;
    float2 rel2 = xz - frame.cameraWorld.xz;
    float dist = length(rel2);
    // profundidad del agua segun el mapa: las olas se calman en aguas someras y crecen mar adentro
    float ground = frame.worldMap2.y > 0.5 ? mapTerrainHeight(xz) : level - 50.0;
    float depth = mode == 2 ? pc.misc.z : mode == 3 ? 2.5 : level - ground;
    float amp = pc.misc.y * lerp(0.25, 1.0, smoothstep(0.5, 12.0, depth));
    amp *= 1.0 - smoothstep(900.0, 2500.0, dist);  // lejos ya no se aprecian: sin aliasing
    float3 N = float3(0.0, 1.0, 0.0);
    float crest = 0.0;
    float3 disp = amp > 0.001 ? gerstner(xz, t, amp, N, crest) : float3(0.0);
    // las olas rompen al llegar a la orilla: crestas mas altas y cortas en lo somero
    disp.y *= 1.0 + 0.6 * smoothstep(4.0, 0.5, depth) * step(0.0, depth);

    float3 rel = float3(rel2.x + disp.x, level + disp.y - frame.cameraWorld.y, rel2.y + disp.z);
    out_.v.rel = rel;
    out_.v.viewDepth = -(mul(float4(rel, 1.0), frame.view)).z;
    out_.v.normal = N;
    out_.v.info = float4(depth, crest / max(pc.misc.y, 1e-3), level, float(mode));
    if (mode == 3) {  // y = fundido en el borde de la rejilla (ahi sigue el tinte lejano del terreno)
        float half_ = float(int(pc.params.x)) * 0.5 * pc.box.x;
        float r = max(abs(rel2.x), abs(rel2.y));
        out_.v.info.y = 1.0 - smoothstep(half_ * 0.8, half_ * 0.96, r);
    }
    out_.v.tint = pc.tint.rgb;
    if (mode == 3) {  // corriente: hacia donde baja el nivel, mas rapida cuanto mas pendiente
        float e = 9.0;
        float2 g = float2(mapWaterLevelSmooth(xz + float2(e, 0.0)) - mapWaterLevelSmooth(xz - float2(e, 0.0)),
                      mapWaterLevelSmooth(xz + float2(0.0, e)) - mapWaterLevelSmooth(xz - float2(0.0, e))) / (2.0 * e);
        float sl = length(g);
        // en los bordes de la franja el nivel bilineal se hunde: ahi no hay corriente que valga
        float2 dir = sl > 1e-4 && sl < 0.5 ? -g / sl : float2(0.0);
        out_.v.tint = float3(dir, clamp(sl, 0.0, 0.25));
    }
    out_.position = mul(float4(rel, 1.0), frame.viewProj);
    return out_;
}


// Rizado solo en la normal: 3 capas de ruido que se desplazan en direcciones distintas (sin
// patron periodico que produzca moire). Cada capa se apaga cuando su frecuencia supera lo que
// el pixel puede resolver ('pix' = metros por pixel): sin aliasing a 448 lineas.
float2 noiseGrad(float2 q) {
    const float e = 0.2;
    float c = valueNoise(q);
    return float2(valueNoise(q + float2(e, 0.0)) - c, valueNoise(q + float2(0.0, e)) - c) / e;
}
float2 rippleGrad(float2 p, float t, float pix) {
    const float3 L[3] = {float3(0.16, 0.65, 0.0), float3(0.42, 0.26, 1.0), float3(1.05, 0.10, 2.0)};  // frecuencia, amplitud, semilla
    float2 g = float2(0.0);
    for (int i = 0; i < 3; ++i) {
        float f = L[i].x;
        float fade = saturate(1.3 - pix * f * 2.2);
        if (fade <= 0.0) break;
        float2 drift = float2(cos(L[i].z * 2.1 + 0.6), sin(L[i].z * 2.1 + 0.6)) * (0.35 + 0.25 * L[i].z) * t;
        g += noiseGrad(p * f + drift + L[i].z * 13.7) * (L[i].y * f * fade);
    }
    return g;
}

[shader("fragment")]
float4 fragmentMain(WaterVaryings i, bool frontFacing : SV_IsFrontFace) : SV_Target0 {
    const float3 inRel = i.rel, inNormal = i.normal, inTint = i.tint;
    const float inViewDepth = i.viewDepth;
    const float4 inInfo = i.info;
    float3 world = inRel + frame.cameraWorld.xyz;
    float t = frame.cameraWorld.w;
    int mode = int(inInfo.w + 0.5);
    float level = inInfo.z;
    bool hasMap = frame.worldMap2.y > 0.5;

    // recorte con el mapa: el mar no se dibuja sobre los lagos y cada lago solo en su cuenca
    if (hasMap && mode != 2) {
        float wl = frame.worldMap.w + mapHeightTex.SampleLevel(mapUV(world.xz), 0.0).g * frame.worldMap2.x;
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
    bool calm = mode == 0 && all((world.xz > frame.calmWater.xy)) && all((world.xz < frame.calmWater.zw));
    if (calm) depth = 12.0;

    float detail = saturate(1.0 - inViewDepth / 1500.0);
    float pix = max(length(fwidth(world.xz)), 1e-3);
    // en los rios el rizado viaja con la corriente
    float2 rp = mode == 3 ? world.xz - inTint.xy * (0.8 + inTint.z * 30.0) * t : world.xz;
    float2 g = rippleGrad(rp, t, pix) * detail * (mode >= 1 ? 0.6 : 1.0);
    float3 N = normalize(inNormal + float3(-g.x * 1.6, 0.0, -g.y * 1.6));
    if (!frontFacing) N = -N;
    float3 V = normalize(-inRel);
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    float3 R = reflect(-V, N);
    R.y = abs(R.y);
    float3 reflection = skyColor(R, false);

    // color del agua: turquesa en los mares de coral del sur, azul acero al norte, verde en lagos
    // (mundo a escala 1:40: Ryukyu por debajo de ~29.8 N, Hokkaido por encima de ~41.5 N)
    float tropic = smoothstep(17000.0, 21000.0, world.z);
    float north = smoothstep(-10000.0, -17000.0, world.z);
    float3 deepCol = lerp(lerp(float3(0.012, 0.05, 0.085), float3(0.01, 0.06, 0.10), tropic), float3(0.015, 0.04, 0.06), north);
    float3 shallowCol = lerp(float3(0.05, 0.20, 0.20), float3(0.06, 0.42, 0.42), tropic);
    if (mode == 1) {
        deepCol = float3(0.01, 0.045, 0.05);
        shallowCol = float3(0.05, 0.14, 0.10);
    }
    if (mode == 2) {  // agua de paraje: verde esmeralda de garganta, estanque claro...
        shallowCol = inTint;
        deepCol = inTint * 0.22;
    }
    if (mode == 3) {  // rio: verde azulado; los de montana, turquesa lechoso (agua de deshielo)
        float alpine = smoothstep(120.0, 320.0, level);
        shallowCol = lerp(float3(0.06, 0.16, 0.14), float3(0.07, 0.29, 0.30), alpine);
        deepCol = shallowCol * 0.3;
    }
    float shallow = exp(-depth * (mode >= 1 ? 0.35 : 0.18));
    float3 light = frame.ambientSky.rgb + frame.lightColor.rgb * 0.08;
    float3 body = lerp(deepCol, shallowCol, shallow) * light;

    if (frame.lighting.x == LIGHT_GRAPHIC) {
        // estilo grafico: agua plana en bandas limpias (no degradado), reflejos en motas
        float3 c0 = lerp(float3(0.20, 0.36, 0.55), float3(0.24, 0.62, 0.66), tropic);
        float3 c1 = lerp(float3(0.33, 0.62, 0.70), float3(0.40, 0.84, 0.80), tropic);
        if (mode >= 1) { c0 = float3(0.22, 0.42, 0.48); c1 = float3(0.34, 0.58, 0.56); }
        float3 c = lerp(c0, c1, step(0.45, shallow));
        c = lerp(c, pow(frame.gHorizon.rgb, float3(1.0 / 2.2)), step(0.55, fresnel) * 0.5);
        body = pow(c, float3(2.2)) * (frame.ambientSky.rgb * 0.6 + frame.lightColor.rgb * 0.25);
        fresnel *= 0.4;
    }

    float shadow = frame.lightDir.w > 0.5 ? shadowFactor(inRel, float3(0, 1, 0), inViewDepth) : prelightShadow(inRel, float3(0, 1, 0));
    float3 H = normalize(frame.lightDir.xyz + V);
    float spec = pow(max(dot(N, H), 0.0), 320.0) * 14.0 * shadow;
    float3 col = lerp(body, reflection, fresnel) + frame.lightColor.rgb * spec;

    // espuma: en las crestas mar adentro y en franjas que avanzan hacia la orilla
    float foamNoise = valueNoise(world.xz * 0.35 + float2(t * 0.15, 0.0)) * 0.6 + valueNoise(world.xz * 1.3 - t * 0.2) * 0.4;
    float crestFoam = smoothstep(1.05, 1.5, inInfo.y + foamNoise * 0.5) * detail;
    float shoreBand = 0.5 + 0.5 * sin(depth * 2.6 + t * 1.6 + foamNoise * 3.0);
    float shoreFoam = smoothstep(1.6, 0.0, depth) * smoothstep(0.35, 0.8, shoreBand * foamNoise + smoothstep(0.4, 0.0, depth));
    float foam = saturate(max(crestFoam * 0.7, shoreFoam)) * (mode >= 1 ? 0.35 : 1.0) * (calm ? 0.25 : 1.0);
    if (mode == 2) foam = 0.0;
    if (mode == 3) {  // aguas bravas en los tramos empinados: vetas blancas a lo largo de la corriente
        float2 fd = inTint.xy;
        float2 fp = float2(dot(world.xz, float2(-fd.y, fd.x)) * 0.9, dot(world.xz, fd) * 0.25 - t * (1.0 + inTint.z * 25.0));
        float streak = valueNoise(fp) * 0.6 + valueNoise(fp * 2.3) * 0.4;
        foam = smoothstep(0.04, 0.12, inTint.z) * smoothstep(0.45, 0.8, streak) * 0.8 * detail;
    }
    float3 foamCol = (frame.ambientSky.rgb * 0.9 + frame.lightColor.rgb * 0.35 * shadow) * 0.95;
    col = lerp(col, foamCol, foam);

    col = applyFog(col, inRel);
    // orilla suave: el agua muy somera deja ver el fondo
    float alpha = lerp(lerp(0.55, 0.96, saturate(depth * 0.25)), 1.0, max(fresnel, foam));
    if (mode == 3) alpha *= inInfo.y;
    return float4(col, alpha);
}
