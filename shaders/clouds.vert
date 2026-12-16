#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Nubes: objetos aparte del cielo. Cada instancia es un sprite horizontal en una capa a ~1,6 km sobre
// la camara que deriva con el viento. La capa se repite cada kField metros alrededor de la camara
// (como un fondo: caminar no las acerca) y las que salen por un lado entran por el otro, con un
// fundido en los bordes. Vistas desde abajo, las lejanas se aplastan en jirones sobre el horizonte.
layout(location = 0) out vec2 outUV;
layout(location = 1) out vec3 outRel;
layout(location = 2) out float outFade;

const float kField = 28000.0;
const float kAlt = 1600.0;
const int kCells = 8;  // atlas de 2 x 4 nubes (tools/bake_sky.py)

float hash1(uint n) {
    n = (n << 13u) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return float(n & 0x7fffffffu) / float(0x7fffffff);
}

void main() {
    const vec2 corners[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(1, -1), vec2(1, 1), vec2(-1, 1));
    vec2 k = corners[gl_VertexIndex];
    uint id = uint(gl_InstanceIndex) * 7u + 11u;
    float h0 = hash1(id), h1 = hash1(id + 1u), h2 = hash1(id + 2u), h3 = hash1(id + 3u);
    float h4 = hash1(id + 4u), h5 = hash1(id + 5u);

    // viento del oeste algo girado; cada nube a su velocidad (capas a distinta altura)
    vec2 wd = normalize(vec2(0.94, 0.34));
    float speed = 14.0 * (0.75 + 0.5 * h5);
    vec2 base = (vec2(h0, h1) - 0.5) * kField + wd * (frame.cameraWorld.w * speed);
    vec2 c = mod(base + kField * 0.5, kField) - kField * 0.5;  // relativa a la camara

    float size = mix(1500.0, 4200.0, h2 * h2);
    float mirror = h3 > 0.5 ? -1.0 : 1.0;
    vec2 side = vec2(-wd.y, wd.x);
    vec2 p = c + wd * (k.x * size) + side * (k.y * size * 0.5);  // alargadas en la direccion del viento
    vec3 rel = vec3(p.x, kAlt + h4 * 700.0, p.y);

    int cell = int(h3 * 2.0 * float(kCells)) % kCells;
    vec2 local = vec2(k.x * mirror, -k.y) * 0.5 + 0.5;
    outUV = (vec2(cell % 2, cell / 2) + local) / vec2(2.0, float(kCells / 2));
    outRel = rel;
    float edge = max(abs(c.x), abs(c.y)) / kField;
    outFade = 1.0 - smoothstep(0.30, 0.47, edge);
    gl_Position = frame.viewProj * vec4(rel, 1.0);
    gl_Position.z = 0.0;  // en el plano lejano: lo opaco las tapa, igual que al cielo
    if (frame.gSkyTop.w > 0.5 || frame.skyBand.w <= 0.0) gl_Position = vec4(0.0);  // estilo grafico / sin nubes
}
