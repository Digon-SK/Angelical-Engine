// Cielo de fondo (con fullscreen.slang)
#include "sky_common.slang"

float4 fragmentScene(float2 ndc) {
    // punto del infinito (z = 0): solo direccion, sin la traslacion de la camara reflejada del agua
    float3 dir = normalize(mul(float4(ndc, 0.0, 1.0), frame.invViewProj).xyz);
    float3 col = skyColor(dir, true);
    // bajo el horizonte (y donde ya no hay terreno dibujado): exactamente el color de la niebla,
    // para que el final del mundo no se distinga
    if (dir.y < 0.0) col = skyHorizonScene(dir);
    return float4(applyUnderwater(col, dir * 1e6), 1.0);  // bajo el agua: el cielo, por la superficie
}

// Sin HDR (como en PS2): la escena se guarda en 8 bits y se recorta en blanco al escribir, asi que
// la exposicion de la hora se aplica aqui y no en el post (common.slang: toSceneTarget)
[shader("fragment")]
float4 fragmentMain([[vk::location(1)]] float2 ndc) : SV_Target0 {
    return toSceneTarget(fragmentScene(ndc));
}
