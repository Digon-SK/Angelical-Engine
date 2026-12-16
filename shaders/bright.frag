#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Bloom clasico (estilo 2005-2010): umbral duro de brillo + reduccion a 1/4
void main() {
    vec2 t = pc.a.xy;
    vec3 c = texture(tex0, inUV + t * vec2(-1, -1)).rgb + texture(tex0, inUV + t * vec2(1, -1)).rgb +
             texture(tex0, inUV + t * vec2(-1, 1)).rgb + texture(tex0, inUV + t * vec2(1, 1)).rgb;
    c *= 0.25 * pc.b.y;  // b.y = exposicion (el umbral se aplica en espacio expuesto)
    float l = luminance(c);
    c *= max(l - pc.b.x, 0.0) / max(l, 1e-4);
    outColor = vec4(min(c, vec3(64.0)), 1.0);
}
