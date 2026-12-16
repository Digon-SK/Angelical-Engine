// UI/HUD en pixeles de pantalla (origen arriba-izquierda). Rectangulos solidos (bit 31 de mask.y),
// imagen de UI (bit 30: el mapa) o glifos 5x7 codificados en 35 bits por vertice
struct UIVertex {
    [[vk::location(0)]] float2 pos;
    [[vk::location(1)]] float2 uv;
    [[vk::location(2)]] float4 color;
    [[vk::location(3)]] uint2 mask;
};
struct UIPush { float4 screen; };  // ancho, alto, 1/ancho, 1/alto
[[vk::push_constant]] ConstantBuffer<UIPush> pc;
[[vk::binding(0, 0)]] Sampler2D uiImage;

struct UIVaryings {
    [[vk::location(0)]] float2 uv;
    [[vk::location(1)]] float4 color;
    [[vk::location(2)]] nointerpolation uint2 mask;
};
struct UIVSOut {
    float4 position : SV_Position;
    UIVaryings v;
};

[shader("vertex")]
UIVSOut vertexMain(UIVertex i) {
    UIVSOut o;
    o.v.uv = i.uv;
    o.v.color = i.color;
    o.v.mask = i.mask;
    o.position = float4(i.pos * pc.screen.zw * 2.0 - 1.0, 0.0, 1.0);
    return o;
}

[shader("fragment")]
float4 fragmentMain(UIVaryings i) : SV_Target0 {
    if ((i.mask.y & 0x40000000u) != 0u) return uiImage.Sample(i.uv) * i.color;
    if ((i.mask.y & 0x80000000u) == 0u) {
        int2 c = clamp(int2(floor(i.uv * float2(5.0, 7.0))), int2(0), int2(4, 6));
        uint bit = uint(c.y * 5 + c.x);
        uint word = bit < 32u ? i.mask.x : i.mask.y;
        if (((word >> (bit & 31u)) & 1u) == 0u) discard;
    }
    return i.color;
}
