// Nubes "volumetricas" al volar alto (engine/render/VolumetricClouds.cpp). Cada nube son tres planos
// cruzados (vertical de frente, horizontal y vertical de lado) con una nube del atlas del cielo.
// La opacidad de cada plano es |cos| del angulo con la mirada: de canto desaparece, asi el asterisco
// se lee como una bola de algodon desde cualquier lado. Una instancia = una nube; 18 vertices.
#include "common.slang"

struct Instance {
    float4x4 model;  // [0].xyz tamano (m), [3].xyz centro relativo a la camara
    float4 color;    // a = opacidad (con los fundidos de distancia y altura)
    float4 params;   // x = semilla
};
[[vk::binding(3, 0)]] StructuredBuffer<Instance> instances;

struct VolCloudVaryings {
    [[vk::location(0)]] float2 uv;
    [[vk::location(1)]] float3 rel;
    [[vk::location(2)]] float alpha;
    [[vk::location(3)]] float height;  // -1 panza .. 1 copa
};
struct VolCloudVSOut {
    float4 position : SV_Position;
    VolCloudVaryings v;
};

static const int kCells = 8;  // atlas de 2 x 4 nubes (tools/bake_sky.py)

[shader("vertex")]
VolCloudVSOut vertexMain(uint vertexId : SV_VulkanVertexID, uint instance : SV_VulkanInstanceID) {
    const float2 corners[6] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, -1), float2(1, 1), float2(-1, 1) };
    Instance I = instances[instance];
    int quad = int(vertexId) / 6;
    float2 k = corners[vertexId % 6];
    float3 local, n;
    if (quad == 0) { local = float3(k.x, k.y, 0.0); n = float3(0, 0, 1); }       // vertical, de frente
    else if (quad == 1) { local = float3(k.x, 0.0, k.y); n = float3(0, 1, 0); }  // horizontal
    else { local = float3(0.0, k.y, k.x); n = float3(1, 0, 0); }                 // vertical, de lado
    float3 rel = I.model[3].xyz + local * 0.5 * I.model[0].xyz;

    // cada plano, una nube distinta del atlas y volteada al azar
    float seed = I.params.x;
    int cell = (int(seed * 64.0) + quad * 3) % kCells;
    float flip = frac(seed * 7.31 + float(quad) * 0.37) > 0.5 ? -1.0 : 1.0;
    float2 cuv = float2(k.x * flip, -k.y) * 0.5 + 0.5;
    VolCloudVSOut o;
    o.v.uv = (float2(cell % 2, cell / 2) + cuv) / float2(2.0, float(kCells / 2));

    o.v.rel = rel;
    // casi de canto se va del todo antes (smoothstep): sin vetas de planos rasantes
    o.v.alpha = smoothstep(0.12, 0.85, abs(dot(normalize(rel), n))) * I.color.a * frame.skyBand.w;
    o.v.height = quad == 1 ? 0.0 : k.y;
    o.position = mul(float4(rel, 1.0), frame.viewProj);
    if (frame.gSkyTop.w > 0.5 || frame.skyBand.w <= 0.0) o.position = float4(0.0);  // estilo grafico / sin nubes
    return o;
}

[shader("fragment")]
float4 fragmentMain(VolCloudVaryings i) : SV_Target0 {
    float4 t = skyClouds.Sample(i.uv);
    float dist = length(i.rel);
    // al atravesar una nube sus planos no tapan la pantalla de golpe: se abren a unos metros
    float a = saturate(t.r * 1.35) * i.alpha * smoothstep(6.0, 45.0, dist);
    if (a < 0.004) discard;
    // paleta de la hora, como la capa alta: copa al sol, panza en sombra, borde dorado a contraluz
    float3 dir = i.rel / dist;
    float lit = saturate(0.55 * t.g + 0.45 * (i.height * 0.5 + 0.5));
    float mu = max(dot(dir, frame.sunDir.xyz), 0.0) * smoothstep(-0.1, 0.05, frame.sunDir.y);
    float3 col = lerp(frame.cloudShade.rgb, frame.cloudLit.rgb, lit) + float3(1.0, 0.9, 0.75) * pow(mu, 8.0) * 0.25;
    return float4(displayToScene(col), a);
}
