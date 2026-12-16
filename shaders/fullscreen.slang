// Triangulo que cubre la pantalla (sin vertex buffer): lo usan el cielo y el post-procesado
struct FullscreenVSOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv;
    [[vk::location(1)]] float2 ndc;
};

[shader("vertex")]
FullscreenVSOut vertexMain(uint vertexId : SV_VulkanVertexID) {
    FullscreenVSOut o;
    float2 p = float2((vertexId << 1) & 2, vertexId & 2);
    o.uv = p;
    o.ndc = p * 2.0 - 1.0;
    o.position = float4(o.ndc, 0.0, 1.0);  // z = 0: plano lejano con Z invertida
    return o;
}
