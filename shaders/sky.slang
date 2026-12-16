// Cielo de fondo (con fullscreen.slang)
#include "sky_common.slang"

[shader("fragment")]
float4 fragmentMain([[vk::location(1)]] float2 ndc) : SV_Target0 {
    float4 p = mul(float4(ndc, 1.0, 1.0), frame.invViewProj);
    float3 dir = normalize(p.xyz / p.w);
    float3 col = skyColor(dir, true);
    if (frame.gSkyTop.w > 0.5) return float4(col, 1.0);
    // bajo el horizonte (y donde ya no hay terreno dibujado): exactamente el color de la niebla,
    // para que el final del mundo no se distinga
    if (dir.y < 0.0) col = skyHorizonScene(dir);
    return float4(col, 1.0);
}
