#ifndef HZ_POST_COMMON
#define HZ_POST_COMMON
layout(set = 0, binding = 0) uniform sampler2D tex0;
layout(set = 0, binding = 1) uniform sampler2D tex1;
layout(set = 0, binding = 2) uniform sampler2D tex2;
layout(set = 0, binding = 3) uniform sampler2D tex3;
layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;
// Parametros por pasada (texel de origen, direccion, umbral...)
layout(push_constant) uniform PostPush {
    vec4 a;  // xy = texel de origen, zw = libre
    vec4 b;
} pc;
float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
#endif
