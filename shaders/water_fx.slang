// Efectos sobre el agua, como los de ICO: estelas de las brazadas (abanicos de arcos finos), corona y penacho de las
// caidas y gotas sueltas. Sprites que suman luz blanca, encima del agua. Los mueve WaterSim (engine/physics)
#include "common.slang"
#include "water_sim.slang"

struct FxVaryings {
    [[vk::location(0)]] float2 uv;
    [[vk::location(1)]] nointerpolation float4 data;  // x = tipo, y = edad 0..1, z = alfa, w = semilla
};
struct FxVSOut {
    float4 position : SV_Position;
    FxVaryings v;
};

[shader("vertex")]
FxVSOut vertexMain(uint vertexId : SV_VulkanVertexID, uint instance : SV_VulkanInstanceID) {
    const float2 corners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
    float2 k = corners[vertexId];
    float4 a = waterSim[WS_FX + instance * 2], b = waterSim[WS_FX + instance * 2 + 1];
    int type = int(b.x);
    float age = b.x - float(type);
    float3 rel = a.xyz - frame.cameraWorld.xyz;
    float3 right = float3(frame.view[0][0], frame.view[1][0], frame.view[2][0]);
    FxVSOut o;
    o.v.uv = k;
    o.v.data = float4(float(type), age, b.z, b.w);
    if (type == 0) {  // arcos: plano sobre el agua, girado hacia donde se abren
        float s = sin(b.y), c = cos(b.y);
        float2 p = k * a.w * (0.40 + 0.75 * age);
        rel.xz += float2(c * p.x - s * p.y, s * p.x + c * p.y);
    } else if (type == 1) {  // corona: crece deprisa y se frena
        float s = sin(b.y), c = cos(b.y);
        float2 p = k * a.w * (0.35 + 0.75 * sqrt(age));
        rel.xz += float2(c * p.x - s * p.y, s * p.x + c * p.y);
    } else if (type == 2) {  // penacho: de cara a la camara, de pie sobre el agua
        float g = a.w * (0.55 + 0.45 * smoothstep(0.0, 0.35, age));
        rel += right * (k.x * g);
        rel.y += (k.y * 0.5 + 0.32) * g * 2.1;
    } else {  // gota
        float3 up = float3(frame.view[0][1], frame.view[1][1], frame.view[2][1]);
        float w = max(-mul(float4(rel, 1.0), frame.view).z, 0.1);
        float r = max(a.w, w * frame.screen.w * 0.9);  // al menos un pixel
        rel += (right * k.x + up * k.y) * r;
    }
    o.position = mul(float4(rel, 1.0), frame.viewProj);
    // profundidad de un poco mas cerca: la ola que levanta la caida no corta los efectos tumbados sobre el agua
    float ahead = type == 0 ? 0.2 : type == 1 ? 0.6 : 0.1;
    if (type < 3) o.position.z *= o.position.w / max(o.position.w - ahead, 0.15);
    return o;
}

[shader("fragment")]
float4 fragmentMain(FxVaryings i) : SV_Target0 {
    // estelas, coronas y gotas son de la cara de arriba del agua: desde dentro se verian como aros flotando
    if (frame.underwater.x > 0.5) discard;
    int type = int(i.data.x + 0.5);
    float age = i.data.y, seed = i.data.w;
    float2 uv = i.uv;
    float r = length(uv), v = 0.0;
    if (type == 0) {
        // cuatro lineas concentricas, la de fuera la primera en apagarse, afinadas hacia las puntas
        float an = atan2(uv.y, uv.x);
        float ends = smoothstep(1.05, 0.25, abs(an));
        float line = 0.0;
        for (int k = 0; k < 4; ++k) {
            float rk = 0.94 - 0.17 * float(k);
            float width = lerp(0.012, 0.046, ends);
            line += smoothstep(width, width * 0.25, abs(r - rk)) * (0.75 + 0.25 * sin(float(k) * 2.4 + seed * 6.0));
        }
        v = line * ends * smoothstep(0.0, 0.12, age) * (1.0 - smoothstep(0.35, 1.0, age));
    } else if (type == 1) {
        // corona deshilachada: anillo de borde irregular, calado por manchas, con rayos finos hacia fuera
        float an = atan2(uv.y, uv.x);
        float2 ring = float2(cos(an), sin(an));
        float edge = 0.80 + 0.20 * tnoise2(ring * 3.5 + seed * 53.0);
        float q = r / edge;
        float ray = tnoise2(ring * 13.0 + seed * 40.0) * 0.5 + tnoise2(ring * 31.0 + r * 3.0 + seed * 17.0) * 0.5;
        float lace = 1.0 - abs(tnoise2(uv * 5.0 + seed * 31.0) * 2.0 - 1.0);  // hilos de espuma
        lace = lace * 0.6 + (1.0 - abs(tnoise2(uv * 12.0 + seed * 11.0) * 2.0 - 1.0)) * 0.4;
        float body = smoothstep(0.25, 0.80, q) * smoothstep(1.0, 0.82, q);
        float gaps = lerp(0.15, 0.55, age);  // se va abriendo en manchas
        v = (body * smoothstep(gaps, gaps + 0.45, ray * 0.45 + lace * 0.55) + smoothstep(1.0, 0.3, q) * lace * lace * 0.30)
          * smoothstep(0.0, 0.04, age) * (1.0 - smoothstep(0.25, 1.0, age)) * 0.95;
    } else if (type == 2) {
        // penacho: nucleo blanco y borde deshilachado que sube
        float n = tnoise2(uv * float2(3.0, 2.2) + float2(seed * 23.0, -age * 2.0)) * 0.6 + tnoise2(uv * 7.0 + float2(seed * 9.0, -age * 4.0)) * 0.4;
        float e = r + (n - 0.5) * 0.7;
        v = smoothstep(0.95, 0.10, e) * smoothstep(0.0, 0.05, age) * (1.0 - smoothstep(0.4, 1.0, age)) * 1.15;
    } else {
        v = r < 1.0 ? 1.0 - 0.5 * age : 0.0;
    }
    v = saturate(v * i.data.z);
    // blanco del momento del dia, sumado como en el GS (en pantalla)
    float3 light = saturate((frame.ambientSky.rgb + frame.lightColor.rgb * 0.3) * sceneExposure());
    return float4(light * pow(v, 1.3), 0.0);
}
