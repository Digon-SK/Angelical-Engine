#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Nubes "volumetricas" al volar alto (engine/render/VolumetricClouds.cpp). Cada nube son tres planos
// cruzados (vertical de frente, horizontal y vertical de lado) con una nube del atlas del cielo.
// La opacidad de cada plano es |cos| del angulo con la mirada: de canto desaparece, asi el asterisco
// se lee como una bola de algodon desde cualquier lado. Una instancia = una nube; 18 vertices.
struct Instance {
    mat4 model;    // [0].xyz tamano (m), [3].xyz centro relativo a la camara
    vec4 color;    // a = opacidad (con los fundidos de distancia y altura)
    vec4 params;   // x = semilla
};
layout(std430, set = 0, binding = 3) readonly buffer Instances { Instance instances[]; };

layout(location = 0) out vec2 outUV;
layout(location = 1) out vec3 outRel;
layout(location = 2) out float outAlpha;
layout(location = 3) out float outHeight;  // -1 panza .. 1 copa

const int kCells = 8;  // atlas de 2 x 4 nubes (tools/bake_sky.py)

void main() {
    const vec2 corners[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(1, -1), vec2(1, 1), vec2(-1, 1));
    Instance I = instances[gl_InstanceIndex];
    int quad = gl_VertexIndex / 6;
    vec2 k = corners[gl_VertexIndex % 6];
    vec3 local, n;
    if (quad == 0) { local = vec3(k.x, k.y, 0.0); n = vec3(0, 0, 1); }       // vertical, de frente
    else if (quad == 1) { local = vec3(k.x, 0.0, k.y); n = vec3(0, 1, 0); }  // horizontal
    else { local = vec3(0.0, k.y, k.x); n = vec3(1, 0, 0); }                 // vertical, de lado
    vec3 rel = I.model[3].xyz + local * 0.5 * I.model[0].xyz;

    // cada plano, una nube distinta del atlas y volteada al azar
    float seed = I.params.x;
    int cell = (int(seed * 64.0) + quad * 3) % kCells;
    float flip = fract(seed * 7.31 + float(quad) * 0.37) > 0.5 ? -1.0 : 1.0;
    vec2 cuv = vec2(k.x * flip, -k.y) * 0.5 + 0.5;
    outUV = (vec2(cell % 2, cell / 2) + cuv) / vec2(2.0, float(kCells / 2));

    outRel = rel;
    // casi de canto se va del todo antes (smoothstep): sin vetas de planos rasantes
    outAlpha = smoothstep(0.12, 0.85, abs(dot(normalize(rel), n))) * I.color.a * frame.skyBand.w;
    outHeight = quad == 1 ? 0.0 : k.y;
    gl_Position = frame.viewProj * vec4(rel, 1.0);
    if (frame.gSkyTop.w > 0.5 || frame.skyBand.w <= 0.0) gl_Position = vec4(0.0);  // estilo grafico / sin nubes
}
