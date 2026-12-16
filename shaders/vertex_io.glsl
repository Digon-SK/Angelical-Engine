// Interfaz comun vertex -> (geometry) -> fragment para terreno y mallas
#ifndef HZ_VERTEX_IO
#define HZ_VERTEX_IO
#define VARYINGS \
    vec3 relPos;      /* posicion relativa a la camara */ \
    vec3 normal;      \
    vec4 material;    /* terreno: pesos; mallas: albedo + rugosidad */ \
    vec3 vDiffuse;    /* luz per-vertex (modo Gouraud) */ \
    vec3 vSpecular;   \
    float viewDepth;  \
    vec4 surf;        /* mallas: x = capa de textura + 1, y = baldosa (m) */ \
    vec3 localPos;    /* mallas: posicion en espacio del modelo (triplanar que sigue al viento) */ \
    vec3 localNormal; \
    vec2 prelit;      /* prelight del vertice: x = luz del sol (sombra horneada), y = oclusion ambiental */ \
    vec4 fx;          /* mallas: x = id de MatFX, yzw = direccion del sol en espacio del modelo (relieve) */
#endif
