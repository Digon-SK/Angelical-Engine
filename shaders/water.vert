#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Agua con oleaje real (desplazamiento Gerstner en el vertice).
//  modo 0 (mar): malla polar centrada en la camara, anillos cada vez mas separados con la
//                distancia: mucha densidad donde se ven las olas, casi nada en el horizonte.
//  modo 1 (lago): rejilla regular sobre la caja del lago, a su propio nivel, olas pequenas.
//  modo 3 (rios): rejilla cuadrada centrada en la camara; cada vertice toma el nivel del agua del mapa
//                (bilineal: el agua baja con el rio). Solo se ve en los texeles marcados como rio
//                (water.frag) y donde el cauce esta por debajo del nivel; las orillas la tapan.
layout(push_constant) uniform Push {
    vec4 params;  // x = radio (mar) o celdas por lado (lago), y = modo, z = nivel del agua, w = anillos
    vec4 box;     // lago: x,z minimo, x,z maximo (mundo)
    vec4 misc;    // x = segmentos angulares, y = amplitud de ola
    vec4 tint;    // modo 2 (agua de paraje): color en lo somero
} pc;

layout(location = 0) out vec3 outRel;
layout(location = 1) out float outViewDepth;
layout(location = 2) out vec3 outNormal;
layout(location = 3) out vec4 outInfo;  // x = profundidad, y = espuma de cresta, z = nivel, w = modo
layout(location = 4) out vec3 outTint;

// Suma de olas Gerstner: devuelve desplazamiento y acumula la normal
vec3 gerstner(vec2 p, float t, float amp, inout vec3 N, out float crest) {
    vec3 d = vec3(0.0);
    vec3 n = vec3(0.0, 1.0, 0.0);
    crest = 0.0;
    // direccion dominante del oleaje (viento del oeste), cuatro trenes de ondas
    const vec2 dirs[4] = vec2[](vec2(0.86, 0.51), vec2(0.62, 0.78), vec2(0.97, -0.24), vec2(0.30, 0.95));
    const float lens[4] = float[](58.0, 31.0, 19.0, 11.0);
    const float amps[4] = float[](1.0, 0.55, 0.32, 0.18);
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

void main() {
    int mode = int(pc.params.y + 0.5);
    float level = pc.params.z;
    vec2 xz;
    int quad = gl_VertexIndex / 6, corner = gl_VertexIndex % 6;
    const ivec2 offs[6] = ivec2[](ivec2(0, 0), ivec2(0, 1), ivec2(1, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));
    ivec2 o = offs[corner];
    if (mode == 0) {
        int segs = int(pc.misc.x), rings = int(pc.params.w);
        int ring = quad / segs + o.y, seg = quad % segs + o.x;
        // radio: progresion potencial (anillos finos cerca, gruesos lejos)
        float u = float(ring) / float(rings);
        float r = pc.params.x * pow(u, 2.6);
        float a = 2.0 * PI * float(seg) / float(segs);
        // centro ajustado a una rejilla: la malla no "nada" al moverse la camara
        float snap = 4.0;
        vec2 center = floor(frame.cameraWorld.xz / snap + 0.5) * snap;
        xz = center + vec2(cos(a), sin(a)) * r;
    } else if (mode == 3) {
        int cells = int(pc.params.x);
        float spacing = pc.box.x;
        vec2 center = floor(frame.cameraWorld.xz / spacing + 0.5) * spacing;
        ivec2 c = ivec2(quad % cells, quad / cells) + o;
        xz = center + (vec2(c) - float(cells) * 0.5) * spacing;
        level = mapWaterLevelSmooth(xz);
    } else {
        int cells = int(pc.params.x);
        ivec2 c = ivec2(quad % cells, quad / cells) + o;
        xz = mix(pc.box.xy, pc.box.zw, vec2(c) / float(cells));
    }

    float t = frame.cameraWorld.w;
    vec2 rel2 = xz - frame.cameraWorld.xz;
    float dist = length(rel2);
    // profundidad del agua segun el mapa: las olas se calman en aguas someras y crecen mar adentro
    float ground = frame.worldMap2.y > 0.5 ? mapTerrainHeight(xz) : level - 50.0;
    float depth = mode == 2 ? pc.misc.z : mode == 3 ? 2.5 : level - ground;
    float amp = pc.misc.y * mix(0.25, 1.0, smoothstep(0.5, 12.0, depth));
    amp *= 1.0 - smoothstep(900.0, 2500.0, dist);  // lejos ya no se aprecian: sin aliasing
    vec3 N = vec3(0.0, 1.0, 0.0);
    float crest = 0.0;
    vec3 disp = amp > 0.001 ? gerstner(xz, t, amp, N, crest) : vec3(0.0);
    // las olas rompen al llegar a la orilla: crestas mas altas y cortas en lo somero
    disp.y *= 1.0 + 0.6 * smoothstep(4.0, 0.5, depth) * step(0.0, depth);

    vec3 rel = vec3(rel2.x + disp.x, level + disp.y - frame.cameraWorld.y, rel2.y + disp.z);
    outRel = rel;
    outViewDepth = -(frame.view * vec4(rel, 1.0)).z;
    outNormal = N;
    outInfo = vec4(depth, crest / max(pc.misc.y, 1e-3), level, float(mode));
    if (mode == 3) {  // y = fundido en el borde de la rejilla (ahi sigue el tinte lejano del terreno)
        float half_ = float(int(pc.params.x)) * 0.5 * pc.box.x;
        float r = max(abs(rel2.x), abs(rel2.y));
        outInfo.y = 1.0 - smoothstep(half_ * 0.8, half_ * 0.96, r);
    }
    outTint = pc.tint.rgb;
    if (mode == 3) {  // corriente: hacia donde baja el nivel, mas rapida cuanto mas pendiente
        float e = 9.0;
        vec2 g = vec2(mapWaterLevelSmooth(xz + vec2(e, 0.0)) - mapWaterLevelSmooth(xz - vec2(e, 0.0)),
                      mapWaterLevelSmooth(xz + vec2(0.0, e)) - mapWaterLevelSmooth(xz - vec2(0.0, e))) / (2.0 * e);
        float sl = length(g);
        // en los bordes de la franja el nivel bilineal se hunde: ahi no hay corriente que valga
        vec2 dir = sl > 1e-4 && sl < 0.5 ? -g / sl : vec2(0.0);
        outTint = vec3(dir, clamp(sl, 0.0, 0.25));
    }
    gl_Position = frame.viewProj * vec4(rel, 1.0);
}
