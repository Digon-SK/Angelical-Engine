// Comun a las pasadas de post-procesado (fragment shaders sobre fullscreen.slang)
#pragma once
[[vk::binding(0, 0)]] Sampler2D tex0;
[[vk::binding(1, 0)]] Sampler2D tex1;
[[vk::binding(2, 0)]] Sampler2D tex2;
[[vk::binding(3, 0)]] Sampler2D tex3;
// Parametros por pasada (texel de origen, direccion, umbral...)
struct PostPush {
    float4 a;  // xy = texel de origen, zw = libre
    float4 b;
};
[[vk::push_constant]] ConstantBuffer<PostPush> pc;
float luminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
