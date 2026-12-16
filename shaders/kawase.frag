#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Blur de Kawase: 4 lecturas por pasada con offset creciente (muy barato en GPUs antiguas)
void main() {
    vec2 o = pc.a.xy * (pc.a.z + 0.5);
    vec3 c = texture(tex0, inUV + vec2(-o.x, -o.y)).rgb + texture(tex0, inUV + vec2(o.x, -o.y)).rgb +
             texture(tex0, inUV + vec2(-o.x, o.y)).rgb + texture(tex0, inUV + vec2(o.x, o.y)).rgb;
    outColor = vec4(c * 0.25, 1.0);
}
