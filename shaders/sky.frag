#version 450
#extension GL_GOOGLE_include_directive : require
#include "sky.glsl"

layout(location = 1) in vec2 inNDC;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 p = frame.invViewProj * vec4(inNDC, 1.0, 1.0);
    vec3 dir = normalize(p.xyz / p.w);
    vec3 col = skyColor(dir, true);
    if (frame.gSkyTop.w > 0.5) {
        outColor = vec4(col, 1.0);
        return;
    }
    // bajo el horizonte (y donde ya no hay terreno dibujado): exactamente el color de la niebla,
    // para que el final del mundo no se distinga
    if (dir.y < 0.0) col = skyHorizonScene(dir);
    outColor = vec4(col, 1.0);
}
