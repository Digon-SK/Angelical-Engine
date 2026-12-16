#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Gaussiano separable de 9 taps usando filtrado lineal (5 lecturas)
void main() {
    vec2 dir = pc.a.xy * pc.a.z;  // texel * direccion * radio
    const float w0 = 0.2270270270, w1 = 0.3162162162, w2 = 0.0702702703;
    const float o1 = 1.3846153846, o2 = 3.2307692308;
    vec3 c = texture(tex0, inUV).rgb * w0;
    c += texture(tex0, inUV + dir * o1).rgb * w1 + texture(tex0, inUV - dir * o1).rgb * w1;
    c += texture(tex0, inUV + dir * o2).rgb * w2 + texture(tex0, inUV - dir * o2).rgb * w2;
    outColor = vec4(c, 1.0);
}
