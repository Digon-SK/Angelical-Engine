#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// FXAA (calidad media) + enfoque opcional. pc.a.xy = texel, pc.a.z = fxaa activo, pc.a.w = enfoque
float lum(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
void main() {
    vec2 t = pc.a.xy;
    vec3 rgbM = texture(tex0, inUV).rgb;
    vec3 rgbNW = texture(tex0, inUV + vec2(-1, -1) * t).rgb;
    vec3 rgbNE = texture(tex0, inUV + vec2(1, -1) * t).rgb;
    vec3 rgbSW = texture(tex0, inUV + vec2(-1, 1) * t).rgb;
    vec3 rgbSE = texture(tex0, inUV + vec2(1, 1) * t).rgb;
    vec3 result = rgbM;
    if (pc.a.z > 0.5) {
        float lNW = lum(rgbNW), lNE = lum(rgbNE), lSW = lum(rgbSW), lSE = lum(rgbSE), lM = lum(rgbM);
        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
        vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
        float reduce = max((lNW + lNE + lSW + lSE) * 0.25 * 0.125, 1.0 / 128.0);
        float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
        dir = clamp(dir * rcpMin, vec2(-8.0), vec2(8.0)) * t;
        vec3 a = 0.5 * (texture(tex0, inUV + dir * (1.0 / 3.0 - 0.5)).rgb + texture(tex0, inUV + dir * (2.0 / 3.0 - 0.5)).rgb);
        vec3 b = a * 0.5 + 0.25 * (texture(tex0, inUV + dir * -0.5).rgb + texture(tex0, inUV + dir * 0.5).rgb);
        float lB = lum(b);
        result = (lB < lMin || lB > lMax) ? a : b;
    }
    if (pc.a.w > 0.0) {
        vec3 blur = (rgbNW + rgbNE + rgbSW + rgbSE) * 0.25;
        result = clamp(result + (result - blur) * pc.a.w, 0.0, 1.0);
    }
    outColor = vec4(result, 1.0);
}
