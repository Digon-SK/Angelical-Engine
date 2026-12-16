#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec2 inUV;
layout(location = 1) in vec3 inRel;
layout(location = 2) in float inAlpha;
layout(location = 3) in float inHeight;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 t = texture(skyClouds, inUV);
    float dist = length(inRel);
    // al atravesar una nube sus planos no tapan la pantalla de golpe: se abren a unos metros
    float a = saturate(t.r * 1.35) * inAlpha * smoothstep(6.0, 45.0, dist);
    if (a < 0.004) discard;
    // paleta de la hora, como la capa alta: copa al sol, panza en sombra, borde dorado a contraluz
    vec3 dir = inRel / dist;
    float lit = saturate(0.55 * t.g + 0.45 * (inHeight * 0.5 + 0.5));
    float mu = max(dot(dir, frame.sunDir.xyz), 0.0) * smoothstep(-0.1, 0.05, frame.sunDir.y);
    vec3 col = mix(frame.cloudShade.rgb, frame.cloudLit.rgb, lit) + vec3(1.0, 0.9, 0.75) * pow(mu, 8.0) * 0.25;
    outColor = vec4(displayToScene(col), a);
}
