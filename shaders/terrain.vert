#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "vertex_io.glsl"

layout(location = 0) in uvec2 inGrid;      // R16G16_UINT
layout(location = 1) in float inHeight;
layout(location = 2) in vec2 inNormalOct;  // R16G16_SNORM
layout(location = 3) in vec4 inMaterial;   // R8G8B8A8_UNORM

struct TerrainNode {
    vec4 originSpacing;  // origen relativo a camara (xyz), w = separacion entre vertices
    vec4 params;         // x = profundidad de faldon, y = lod, z = progreso del fundido, w = +1 entra / -1 sale
};
layout(std430, set = 0, binding = 2) readonly buffer Nodes { TerrainNode nodes[]; };

#ifdef SHADOW_PASS
layout(push_constant) uniform Push { mat4 lightViewProj; } pc;
void main() {
    TerrainNode node = nodes[gl_InstanceIndex];
    bool skirt = (inGrid.x & 0x8000u) != 0u;
    vec2 g = vec2(float(inGrid.x & 0x7FFFu), float(inGrid.y & 0xFFu));  // byte alto de y = oclusion
    vec3 rel = node.originSpacing.xyz + vec3(g.x * node.originSpacing.w, inHeight, g.y * node.originSpacing.w);
    if (skirt) rel.y -= node.params.x;
    gl_Position = pc.lightViewProj * vec4(rel, 1.0);
}
#else
layout(location = 0) out Vout { VARYINGS } vout;

void main() {
    TerrainNode node = nodes[gl_InstanceIndex];
    bool skirt = (inGrid.x & 0x8000u) != 0u;
    vec2 g = vec2(float(inGrid.x & 0x7FFFu), float(inGrid.y & 0xFFu));  // byte alto de y = oclusion
    vec3 rel = node.originSpacing.xyz + vec3(g.x * node.originSpacing.w, inHeight, g.y * node.originSpacing.w);
    if (skirt) rel.y -= node.params.x;

    vec3 N = decodeOct(inNormalOct);
    vout.relPos = rel;
    vout.normal = N;
    vout.material = inMaterial;
    vout.vDiffuse = vec3(0.0);
    vout.vSpecular = vec3(0.0);
    vout.surf = vec4(0.0);
    vout.localPos = vec3(node.params.w, node.params.z, 0.0);  // el terreno no usa localPos: fundido entre LODs
    vout.localNormal = vec3(0.0, 1.0, 0.0);
    // prelight del vertice: sol (sombra horneada por hora) y oclusion ambiental horneada al generar el nodo
    vec3 top = rel + vec3(0.0, skirt ? node.params.x : 0.0, 0.0);
    float occ = float(inGrid.y >> 8) / 255.0;                 // concavidad del relieve (horneada en el nodo)
    occ = 1.0 - (1.0 - occ) * (1.0 - prelightSky(top));      // + edificios, copas y valles alrededor
    vout.prelit = vec2(prelightSun(top, N), occ);
    vec4 viewPos = frame.view * vec4(rel, 1.0);
    vout.viewDepth = -viewPos.z;
    if (frame.lighting.x == LIGHT_PER_VERTEX) {
        vec3 V = normalize(-rel);
        LightResult l = evalDirectional(N, V, frame.lightDir.xyz, frame.lightColor.rgb, 0.85, frame.lightingParams.y * 0.3);
        vout.vDiffuse = l.diffuse;
        vout.vSpecular = l.specular;
    } else if (frame.lighting.x == LIGHT_VERTEX_EMULATED) {
        // per-vertex emulado (shading.glsl): N.L y brillo del vertice sin el color del sol, con la
        // rugosidad que terrain.frag da a la mezcla de materiales (y al suelo mojado)
        vec4 m = inMaterial;
        float grass = max(1.0 - m.r - m.g - m.b, 0.0);
        float rough = grass * 0.92 + m.r * 0.7 + m.g * 0.4 + m.b * 0.95;
        float wet = saturate((frame.ambientGround.w + 0.5 - (rel.y + frame.cameraWorld.y)) * 0.5);
        rough = mix(rough, 0.3, wet);
        LightResult l = evalDirectional(N, normalize(-rel), frame.lightDir.xyz, vec3(1.0), rough, frame.lightingParams.y);
        vout.vDiffuse = vec3(l.diffuse.x, l.specular.x, 0.0);
    }
    gl_Position = psxSnap(frame.viewProj * vec4(rel, 1.0));
}
#endif
