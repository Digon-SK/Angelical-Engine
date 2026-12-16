#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Bloom moderno: downsample de 13 muestras (Jimenez, "Next Generation Post Processing in CoD:AW")
// La primera pasada (PREFILTER) aplica umbral suave y promedio de Karis contra "fireflies".
vec3 s(vec2 uv) { return texture(tex0, uv).rgb; }
#ifdef PREFILTER
float karis(vec3 c) { return 1.0 / (1.0 + luminance(c)); }
#endif
void main() {
    vec2 t = pc.a.xy;
    vec2 uv = inUV;
    vec3 a = s(uv + t * vec2(-2, -2)), b = s(uv + t * vec2(0, -2)), c = s(uv + t * vec2(2, -2));
    vec3 d = s(uv + t * vec2(-2, 0)), e = s(uv), f = s(uv + t * vec2(2, 0));
    vec3 g = s(uv + t * vec2(-2, 2)), h = s(uv + t * vec2(0, 2)), i = s(uv + t * vec2(2, 2));
    vec3 j = s(uv + t * vec2(-1, -1)), k = s(uv + t * vec2(1, -1));
    vec3 l = s(uv + t * vec2(-1, 1)), m = s(uv + t * vec2(1, 1));
#ifdef PREFILTER
    vec3 g0 = (a + b + d + e) * 0.25, g1 = (b + c + e + f) * 0.25;
    vec3 g2 = (d + e + g + h) * 0.25, g3 = (e + f + h + i) * 0.25, g4 = (j + k + l + m) * 0.25;
    float w0 = karis(g0) * 0.125, w1 = karis(g1) * 0.125, w2 = karis(g2) * 0.125, w3 = karis(g3) * 0.125, w4 = karis(g4) * 0.5;
    vec3 col = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    // umbral suave (rodilla): pc.b.x = umbral, pc.b.y = rodilla
    float br = max(col.r, max(col.g, col.b));
    float knee = pc.b.x * pc.b.y;
    float soft = clamp(br - pc.b.x + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 1e-5);
    float contrib = max(soft, br - pc.b.x) / max(br, 1e-5);
    col *= (pc.b.x > 0.0) ? contrib : 1.0;
#else
    vec3 col = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
#endif
    outColor = vec4(max(col, vec3(0.0)), 1.0);
}
