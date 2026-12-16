// Nubes: objetos aparte del cielo. Cada instancia es un sprite horizontal en una capa a ~1,6 km sobre
// la camara que deriva con el viento. La capa se repite cada kField metros alrededor de la camara
// (como un fondo: caminar no las acerca) y las que salen por un lado entran por el otro, con un
// fundido en los bordes. Vistas desde abajo, las lejanas se aplastan en jirones sobre el horizonte.
#include "common.slang"

struct CloudVaryings {
    [[vk::location(0)]] float2 uv;
    [[vk::location(1)]] float3 rel;
    [[vk::location(2)]] float fade;
};
struct CloudVSOut {
    float4 position : SV_Position;
    CloudVaryings v;
};

static const float kField = 28000.0;
static const float kAlt = 1600.0;
static const int kCells = 8;  // atlas de 2 x 4 nubes (tools/bake_sky.py)

float hash1(uint n) {
    n = (n << 13u) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return float(n & 0x7fffffffu) / float(0x7fffffff);
}

[shader("vertex")]
CloudVSOut vertexMain(uint vertexId : SV_VulkanVertexID, uint instance : SV_VulkanInstanceID) {
    const float2 corners[6] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, -1), float2(1, 1), float2(-1, 1) };
    float2 k = corners[vertexId];
    uint id = instance * 7u + 11u;
    float h0 = hash1(id), h1 = hash1(id + 1u), h2 = hash1(id + 2u), h3 = hash1(id + 3u);
    float h4 = hash1(id + 4u), h5 = hash1(id + 5u);

    // viento del oeste algo girado; cada nube a su velocidad (capas a distinta altura)
    float2 wd = normalize(float2(0.94, 0.34));
    float speed = 14.0 * (0.75 + 0.5 * h5);
    float2 base = (float2(h0, h1) - 0.5) * kField + wd * (frame.cameraWorld.w * speed);
    float2 c = hzMod(base + kField * 0.5, kField) - kField * 0.5;  // relativa a la camara

    float size = lerp(1500.0, 4200.0, h2 * h2);
    float mirror = h3 > 0.5 ? -1.0 : 1.0;
    float2 side = float2(-wd.y, wd.x);
    float2 p = c + wd * (k.x * size) + side * (k.y * size * 0.5);  // alargadas en la direccion del viento
    float3 rel = float3(p.x, kAlt + h4 * 700.0, p.y);

    int cell = int(h3 * 2.0 * float(kCells)) % kCells;
    float2 local = float2(k.x * mirror, -k.y) * 0.5 + 0.5;
    CloudVSOut o;
    o.v.uv = (float2(cell % 2, cell / 2) + local) / float2(2.0, float(kCells / 2));
    o.v.rel = rel;
    float edge = max(abs(c.x), abs(c.y)) / kField;
    o.v.fade = 1.0 - smoothstep(0.30, 0.47, edge);
    o.position = mul(float4(rel, 1.0), frame.viewProj);
    o.position.z = 0.0;  // en el plano lejano: lo opaco las tapa, igual que al cielo
    if (frame.gSkyTop.w > 0.5 || frame.skyBand.w <= 0.0) o.position = float4(0.0);  // estilo grafico / sin nubes
    return o;
}

float4 fragmentScene(CloudVaryings i) {
    float4 t = skyClouds.Sample(i.uv);
    float3 dir = normalize(i.rel);
    float a = saturate(t.r * 1.35) * frame.skyBand.w * i.fade * smoothstep(0.0, 0.06, dir.y);
    if (a < 0.004) discard;
    // color de la paleta de la hora: panza azulada -> cara al sol blanca; se tiñen del sol a contraluz
    float mu = max(dot(dir, frame.sunDir.xyz), 0.0) * smoothstep(-0.1, 0.05, frame.sunDir.y);
    float3 col = lerp(frame.cloudShade.rgb, frame.cloudLit.rgb, t.g) + float3(1.0, 0.9, 0.75) * pow(mu, 12.0) * 0.2;
    // perspectiva aerea: las lejanas, pegadas al horizonte, toman el tono del cielo de detras
    col = lerp(col, skyGradient(dir.y), smoothstep(0.22, 0.0, dir.y) * 0.55);
    return float4(displayToScene(col), a);
}

// Sin HDR (como en PS2): la escena se guarda en 8 bits y se recorta en blanco al escribir, asi que
// la exposicion de la hora se aplica aqui y no en el post (common.slang: toSceneTarget)
[shader("fragment")]
float4 fragmentMain(CloudVaryings i) : SV_Target0 {
    return toSceneTarget(fragmentScene(i));
}
