// Superficie del agua que calcula Box3D (engine/physics/WaterSim.h): columnas de 0,5 m alrededor del jugador,
// mar de fondo de 4 m y efectos. Debe coincidir con WaterSim::frame
#pragma once

[[vk::binding(15, 0)]] StructuredBuffer<float4> waterSim;
#define WS_N 64
#define WS_NEAR 4
#define WS_SWELL (WS_NEAR + WS_N * WS_N / 2)
#define WS_FX (WS_SWELL + WS_N * WS_N / 4)
#define WS_CELL 0.5
#define WS_HSCALE 0.3  // metros por unidad de altura de ICO

bool wsNearOn() { return waterSim[0].w > 0.5; }
bool wsInNear(int2 c) {
    int2 o = int2(waterSim[0].xy);
    return wsNearOn() && all(c >= o) && all(c < o + WS_N);
}
// x = desplazamiento (m), y = nivel en reposo (-1000: aqui no hay agua), z = hondura (m)
float3 wsNearColumn(int2 c) {
    int s = (c.y & (WS_N - 1)) * WS_N + (c.x & (WS_N - 1));
    float4 v = waterSim[WS_NEAR + (s >> 1)];
    float2 p = (s & 1) != 0 ? v.zw : v.xy;
    uint u = asuint(p.x);
    return float3((float(u & 65535u) / 65535.0 - 0.5) * 8.0, p.y, float(u >> 16) * (16.0 / 65535.0));
}
// Temblor continuo de ICO, para el agua que queda fuera de la rejilla (m)
float wsAmbient(int2 c) {
    int ph = ((c.x * 28 + c.y) * 50000) & 65535;
    return WS_HSCALE * 0.05 * sin((float(ph) / 65536.0 + waterSim[1].y) * 6.2831853);
}
// Altura de una esquina de la rejilla de 0,5 m en las unidades de ICO (h)
float wsCorner(int2 c) {
    if (wsInNear(c)) {
        float3 v = wsNearColumn(c);
        if (v.y > -999.0) return v.x / WS_HSCALE;
    }
    return wsAmbient(c) / WS_HSCALE;
}
// true si la celda la dibuja la malla cercana (sus cuatro esquinas tienen agua); level = su nivel
bool wsCellCovered(int2 c, int margin, out float level) {
    level = -1000.0;
    int2 o = int2(waterSim[0].xy);
    if (!wsNearOn() || any(c < o + margin) || any(c + 1 >= o + WS_N - margin)) return false;
    float a = wsNearColumn(c).y, b = wsNearColumn(c + int2(1, 0)).y, d = wsNearColumn(c + int2(0, 1)).y, e = wsNearColumn(c + int2(1, 1)).y;
    level = a;
    return min(min(a, b), min(d, e)) > -999.0;
}

float wsSwellAt(int2 c) {
    int s = (c.y & (WS_N - 1)) * WS_N + (c.x & (WS_N - 1));
    return waterSim[WS_SWELL + (s >> 2)][s & 3];
}
// Mar de fondo: xy = pendiente, z = altura (m). Se apaga hacia el borde de su ventana de 256 m
float3 wsSwell(float2 xz) {
    if (waterSim[2].w < 0.5) return float3(0.0);
    float cell = waterSim[3].x;
    float2 p = xz / cell;
    int2 o = int2(waterSim[2].xy), c = int2(floor(p));
    if (any(c < o) || any(c + 1 >= o + WS_N)) return float3(0.0);
    float2 f = p - float2(c), u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f) / cell;
    float a = wsSwellAt(c), b = wsSwellAt(c + int2(1, 0)), d = wsSwellAt(c + int2(0, 1)), e = wsSwellAt(c + int2(1, 1));
    float2 q = abs(p - float2(o) - float(WS_N) * 0.5) / (float(WS_N) * 0.5);
    float fade = 1.0 - smoothstep(0.7, 0.97, max(q.x, q.y));
    return float3(du.x * lerp(b - a, e - d, u.y), du.y * lerp(d - a, e - b, u.x), lerp(lerp(a, b, u.x), lerp(d, e, u.x), u.y)) * fade;
}
