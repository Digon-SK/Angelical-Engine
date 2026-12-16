#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec2 inUV;
layout(location = 1) in vec3 inRel;
layout(location = 2) in float inFade;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 t = texture(skyClouds, inUV);
    vec3 dir = normalize(inRel);
    float a = saturate(t.r * 1.35) * frame.skyBand.w * inFade * smoothstep(0.0, 0.06, dir.y);
    if (a < 0.004) discard;
    // color de la paleta de la hora: panza azulada -> cara al sol blanca; se tiñen del sol a contraluz
    float mu = max(dot(dir, frame.sunDir.xyz), 0.0) * smoothstep(-0.1, 0.05, frame.sunDir.y);
    vec3 col = mix(frame.cloudShade.rgb, frame.cloudLit.rgb, t.g) + vec3(1.0, 0.9, 0.75) * pow(mu, 12.0) * 0.2;
    // perspectiva aerea: las lejanas, pegadas al horizonte, toman el tono del cielo de detras
    col = mix(col, skyGradient(dir.y), smoothstep(0.22, 0.0, dir.y) * 0.55);
    outColor = vec4(displayToScene(col), a);
}
