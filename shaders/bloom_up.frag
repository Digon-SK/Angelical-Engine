#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Bloom moderno: upsample con filtro tienda 3x3, se suma (blend aditivo) al mip superior
void main() {
    vec2 t = pc.a.xy * pc.a.z;  // z = radio
    vec3 c = texture(tex0, inUV).rgb * 4.0;
    c += (texture(tex0, inUV + vec2(-t.x, 0)).rgb + texture(tex0, inUV + vec2(t.x, 0)).rgb +
          texture(tex0, inUV + vec2(0, -t.y)).rgb + texture(tex0, inUV + vec2(0, t.y)).rgb) * 2.0;
    c += texture(tex0, inUV + vec2(-t.x, -t.y)).rgb + texture(tex0, inUV + vec2(t.x, -t.y)).rgb +
         texture(tex0, inUV + vec2(-t.x, t.y)).rgb + texture(tex0, inUV + vec2(t.x, t.y)).rgb;
    outColor = vec4(c / 16.0, 1.0);
}
