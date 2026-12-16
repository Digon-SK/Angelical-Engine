#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Trails (1/2): historia de la imagen. Las estelas de los sandbox de PS2 eran la imagen anterior
// mezclada sobre la nueva; aqui la "imagen anterior" es una media exponencial en el tiempo:
//   historia = mezcla(imagen actual, historia del frame pasado, keep)
// con keep = persistencia ^ (dt * 30): decae igual por segundo a cualquier FPS. Se guarda en
// RGBA16F para que con muchos FPS (cambios de menos de un nivel de 8 bits por frame) la historia
// siga convergiendo y no quede un fantasma pegado.
// La historia se lee reproyectada: cada pixel se lleva con su profundidad a donde estaba en el
// frame anterior (matriz u.reproject), asi que girar o mover la camara no arrastra el paisaje;
// solo dejan estela lo que se mueve en el mundo y las luces. pc.a.w mezcla con la lectura sin
// reproyectar (0 = emborronado de camara de la epoca).
// pc.a.xy = desplazamiento diagonal de la copia (uv, ya por frame), pc.a.z = keep
// tex0 = imagen actual (LDR), tex1 = historia anterior, tex3 = profundidad (Z invertida)
layout(set = 1, binding = 0) uniform PostUBO {
    vec4 p[13];
    mat4 reproject;
} u;

void main() {
    vec3 cur = texture(tex0, inUV).rgb;
    float keep = pc.a.z;
    if (keep <= 0.0) {
        outColor = vec4(cur, 1.0);
        return;
    }
    // pantalla (uv con origen arriba) -> NDC de la escena (viewport invertido: y = +1 arriba)
    float depth = texture(tex3, inUV).r;
    vec4 q = u.reproject * vec4(inUV.x * 2.0 - 1.0, 1.0 - inUV.y * 2.0, depth, 1.0);
    vec2 prevUV = inUV;
    if (q.w > 1e-6) prevUV = vec2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5);
    else keep = 0.0;
    vec2 uv = mix(inUV, prevUV, pc.a.w);
    // lo que antes estaba fuera de la pantalla no tiene historia
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) keep = 0.0;
    vec3 prev = texture(tex1, uv).rgb;
    vec3 prevShift = texture(tex1, uv - pc.a.xy).rgb;
    vec3 hist = (prev + prevShift) * 0.5;
    outColor = vec4(mix(cur, hist, keep), 1.0);
}
