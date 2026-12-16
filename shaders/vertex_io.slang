// Interfaz comun vertex -> fragment para terreno y mallas
#pragma once

struct Varyings {
    [[vk::location(0)]] float3 relPos;       // posicion relativa a la camara
    [[vk::location(1)]] float3 normal;
    [[vk::location(2)]] float4 material;     // terreno: pesos; mallas: albedo + rugosidad
    [[vk::location(3)]] float3 vDiffuse;     // luz per-vertex (modo Gouraud)
    [[vk::location(4)]] float3 vSpecular;
    [[vk::location(5)]] float viewDepth;
    [[vk::location(6)]] float4 surf;         // mallas: x = capa de textura + 1, y = baldosa (m)
    [[vk::location(7)]] float3 localPos;     // mallas: posicion en espacio del modelo (triplanar que sigue al viento)
    [[vk::location(8)]] float3 localNormal;
    [[vk::location(9)]] float2 prelit;       // prelight del vertice: x = luz del sol (sombra horneada), y = oclusion ambiental
    [[vk::location(10)]] float4 fx;          // mallas: x = id de MatFX, yzw = direccion del sol en espacio del modelo (relieve)
};

// Salida del vertex shader de terreno y mallas
struct SurfaceVSOut {
    float4 position : SV_Position;
    float clip : SV_ClipDistance0;  // reflectClip (common.slang)
    Varyings v;
};

#ifdef VERTEX_EMULATION
// Emulacion por baricentricas: las mismas ubicaciones que Varyings, pero cada entrada llega SIN
// interpolar, como los 3 valores de los vertices del triangulo (GetAttributeAtVertex)
struct VaryingsPerVertex {
    [[vk::location(0)]] pervertex float3 relPos;
    [[vk::location(1)]] pervertex float3 normal;
    [[vk::location(2)]] pervertex float4 material;
    [[vk::location(3)]] pervertex float3 vDiffuse;
    [[vk::location(4)]] pervertex float3 vSpecular;
    [[vk::location(5)]] pervertex float viewDepth;
    [[vk::location(6)]] pervertex float4 surf;
    [[vk::location(7)]] pervertex float3 localPos;
    [[vk::location(8)]] pervertex float3 localNormal;
    [[vk::location(9)]] pervertex float2 prelit;
    [[vk::location(10)]] pervertex float4 fx;
};
#endif
