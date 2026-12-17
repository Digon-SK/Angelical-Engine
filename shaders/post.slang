// Pasadas de post-procesado sencillas (una entrada por pasada, todas sobre fullscreen.slang).
// La composicion final esta en composite.slang.
#include "post_common.slang"

// --- Bloom moderno: downsample de 13 muestras (Jimenez, "Next Generation Post Processing in CoD:AW")
// La primera pasada (prefilter) aplica umbral suave y promedio de Karis contra "fireflies".
float3 s(float2 uv) { return tex0.Sample(uv).rgb; }
float karis(float3 c) { return 1.0 / (1.0 + luminance(c)); }
float4 bloomDownsample(float2 uv, bool prefilter) {
    float2 t = pc.a.xy;
    float3 a = s(uv + t * float2(-2, -2)), b = s(uv + t * float2(0, -2)), c = s(uv + t * float2(2, -2));
    float3 d = s(uv + t * float2(-2, 0)), e = s(uv), f = s(uv + t * float2(2, 0));
    float3 g = s(uv + t * float2(-2, 2)), h = s(uv + t * float2(0, 2)), i = s(uv + t * float2(2, 2));
    float3 j = s(uv + t * float2(-1, -1)), k = s(uv + t * float2(1, -1));
    float3 l = s(uv + t * float2(-1, 1)), m = s(uv + t * float2(1, 1));
    float3 col;
    if (prefilter) {
        float3 g0 = (a + b + d + e) * 0.25, g1 = (b + c + e + f) * 0.25;
        float3 g2 = (d + e + g + h) * 0.25, g3 = (e + f + h + i) * 0.25, g4 = (j + k + l + m) * 0.25;
        float w0 = karis(g0) * 0.125, w1 = karis(g1) * 0.125, w2 = karis(g2) * 0.125, w3 = karis(g3) * 0.125, w4 = karis(g4) * 0.5;
        col = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
        // umbral suave (rodilla): pc.b.x = umbral, pc.b.y = rodilla
        float br = max(col.r, max(col.g, col.b));
        float knee = pc.b.x * pc.b.y;
        float soft = clamp(br - pc.b.x + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-5);
        float contrib = max(soft, br - pc.b.x) / max(br, 1e-5);
        col *= (pc.b.x > 0.0) ? contrib : 1.0;
    } else {
        col = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
    }
    return float4(max(col, float3(0.0)), 1.0);
}
[shader("fragment")]
float4 bloomDownMain([[vk::location(0)]] float2 uv) : SV_Target0 { return bloomDownsample(uv, false); }
[shader("fragment")]
float4 bloomPrefilterMain([[vk::location(0)]] float2 uv) : SV_Target0 { return bloomDownsample(uv, true); }

// --- Bloom moderno: upsample con filtro tienda 3x3, se suma (blend aditivo) al mip superior
[shader("fragment")]
float4 bloomUpMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float2 t = pc.a.xy * pc.a.z;  // z = radio
    float3 c = tex0.Sample(uv).rgb * 4.0;
    c += (tex0.Sample(uv + float2(-t.x, 0)).rgb + tex0.Sample(uv + float2(t.x, 0)).rgb +
          tex0.Sample(uv + float2(0, -t.y)).rgb + tex0.Sample(uv + float2(0, t.y)).rgb) * 2.0;
    c += tex0.Sample(uv + float2(-t.x, -t.y)).rgb + tex0.Sample(uv + float2(t.x, -t.y)).rgb +
         tex0.Sample(uv + float2(-t.x, t.y)).rgb + tex0.Sample(uv + float2(t.x, t.y)).rgb;
    return float4(c / 16.0, 1.0);
}

// --- Gaussiano separable de 9 taps usando filtrado lineal (5 lecturas)
[shader("fragment")]
float4 blurMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float2 dir = pc.a.xy * pc.a.z;  // texel * direccion * radio
    const float w0 = 0.2270270270, w1 = 0.3162162162, w2 = 0.0702702703;
    const float o1 = 1.3846153846, o2 = 3.2307692308;
    float3 c = tex0.Sample(uv).rgb * w0;
    c += tex0.Sample(uv + dir * o1).rgb * w1 + tex0.Sample(uv - dir * o1).rgb * w1;
    c += tex0.Sample(uv + dir * o2).rgb * w2 + tex0.Sample(uv - dir * o2).rgb * w2;
    return float4(c, 1.0);
}

// --- Bloom clasico (estilo 2005-2010): umbral duro de brillo + reduccion a 1/4
[shader("fragment")]
float4 brightMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float2 t = pc.a.xy;
    float3 c = tex0.Sample(uv + t * float2(-1, -1)).rgb + tex0.Sample(uv + t * float2(1, -1)).rgb +
               tex0.Sample(uv + t * float2(-1, 1)).rgb + tex0.Sample(uv + t * float2(1, 1)).rgb;
    c *= 0.25 * pc.b.y;  // b.y = exposicion (el umbral se aplica en espacio expuesto)
    float l = luminance(c);
    c *= max(l - pc.b.x, 0.0) / max(l, 1e-4);
    return float4(min(c, float3(64.0)), 1.0);
}

// --- Destello: cada pixel de 1/4 de resolucion toma el mas brillante de su bloque de 4 x 4 (un brillo de un
// pixel no se pierde en la media) y deja pasar lo que supera el umbral. pc.a.xy = texel de entrada, pc.b.x = umbral
[shader("fragment")]
float4 glareMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float2 t = pc.a.xy;
    int2 base = int2(uv / t) - 2;
    float3 best = float3(0.0);
    float th = pc.b.x;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            float3 c = tex0.Load(int3(base + int2(x, y), 0)).rgb;
            float w = smoothstep(th, 1.0, luminance(c));
            best = max(best, c * w);
        }
    return float4(best, 1.0);
}

// --- Blur de Kawase: 4 lecturas por pasada con offset creciente (muy barato en GPUs antiguas)
[shader("fragment")]
float4 kawaseMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float2 o = pc.a.xy * (pc.a.z + 0.5);
    float3 c = tex0.Sample(uv + float2(-o.x, -o.y)).rgb + tex0.Sample(uv + float2(o.x, -o.y)).rgb +
               tex0.Sample(uv + float2(-o.x, o.y)).rgb + tex0.Sample(uv + float2(o.x, o.y)).rgb;
    return float4(c * 0.25, 1.0);
}

// --- FXAA (calidad media) + enfoque opcional. pc.a.xy = texel, pc.a.z = fxaa activo, pc.a.w = enfoque
float lum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
[shader("fragment")]
float4 fxaaMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float2 t = pc.a.xy;
    float3 rgbM = tex0.Sample(uv).rgb;
    float3 rgbNW = tex0.Sample(uv + float2(-1, -1) * t).rgb;
    float3 rgbNE = tex0.Sample(uv + float2(1, -1) * t).rgb;
    float3 rgbSW = tex0.Sample(uv + float2(-1, 1) * t).rgb;
    float3 rgbSE = tex0.Sample(uv + float2(1, 1) * t).rgb;
    float3 result = rgbM;
    if (pc.a.z > 0.5) {
        float lNW = lum(rgbNW), lNE = lum(rgbNE), lSW = lum(rgbSW), lSE = lum(rgbSE), lM = lum(rgbM);
        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
        float2 dir = float2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
        float reduce = max((lNW + lNE + lSW + lSE) * 0.25 * 0.125, 1.0 / 128.0);
        float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
        dir = clamp(dir * rcpMin, float2(-8.0), float2(8.0)) * t;
        float3 a = 0.5 * (tex0.Sample(uv + dir * (1.0 / 3.0 - 0.5)).rgb + tex0.Sample(uv + dir * (2.0 / 3.0 - 0.5)).rgb);
        float3 b = a * 0.5 + 0.25 * (tex0.Sample(uv + dir * -0.5).rgb + tex0.Sample(uv + dir * 0.5).rgb);
        float lB = lum(b);
        result = (lB < lMin || lB > lMax) ? a : b;
    }
    if (pc.a.w > 0.0) {
        float3 blur = (rgbNW + rgbNE + rgbSW + rgbSE) * 0.25;
        result = clamp(result + (result - blur) * pc.a.w, 0.0, 1.0);
    }
    return float4(result, 1.0);
}

// --- Trails (1/2): historia de la imagen. Las estelas de los sandbox de PS2 eran la imagen anterior
// mezclada sobre la nueva; aqui la "imagen anterior" es una media exponencial en el tiempo:
//   historia = mezcla(imagen actual, historia del frame pasado, keep)
// con keep = persistencia ^ (dt * 30): decae igual por segundo a cualquier FPS. Se guarda en
// RGBA16F para que con muchos FPS (cambios de menos de un nivel de 8 bits por frame) la historia
// siga convergiendo y no quede un fantasma pegado.
// La historia se lee reproyectada: cada pixel se lleva con su profundidad a donde estaba en el
// frame anterior (matriz trailsUBO.reproject), asi que girar o mover la camara no arrastra el
// paisaje; solo dejan estela lo que se mueve en el mundo y las luces. pc.a.w mezcla con la lectura
// sin reproyectar (0 = emborronado de camara de la epoca).
// pc.a.xy = desplazamiento diagonal de la copia (uv, ya por frame), pc.a.z = keep
// tex0 = imagen actual (LDR), tex1 = historia anterior, tex3 = profundidad (Z invertida)
struct TrailsUBO {
    float4 p[13];
    float4x4 reproject;
};
[[vk::binding(0, 1)]] ConstantBuffer<TrailsUBO> trailsUBO;

[shader("fragment")]
float4 trailsMain([[vk::location(0)]] float2 inUV) : SV_Target0 {
    float3 cur = tex0.Sample(inUV).rgb;
    float keep = pc.a.z;
    if (keep <= 0.0) return float4(cur, 1.0);
    // pantalla (uv con origen arriba) -> NDC de la escena (viewport invertido: y = +1 arriba)
    float depth = tex3.Sample(inUV).r;
    float4 q = mul(float4(inUV.x * 2.0 - 1.0, 1.0 - inUV.y * 2.0, depth, 1.0), trailsUBO.reproject);
    float2 prevUV = inUV;
    if (q.w > 1e-6) prevUV = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5);
    else keep = 0.0;
    float2 uv = lerp(inUV, prevUV, pc.a.w);
    // lo que antes estaba fuera de la pantalla no tiene historia
    if (any(uv < 0.0) || any(uv > 1.0)) keep = 0.0;
    float3 prev = tex1.Sample(uv).rgb;
    float3 prevShift = tex1.Sample(uv - pc.a.xy).rgb;
    float3 hist = (prev + prevShift) * 0.5;
    return float4(lerp(cur, hist, keep), 1.0);
}

// --- Trails (2/2): la estela es la diferencia entre la historia (media en el tiempo) y la imagen
// actual. Se tinta una sola vez aqui, fuera de la realimentacion: una imagen quieta (historia =
// imagen) sale exactamente igual a cualquier FPS y resolucion. Las estelas claras se imponen
// (rastros de luz); las oscuras solo velan a medias.
// tex0 = imagen actual, tex1 = historia nueva; pc.a.x = 1 activado, pc.b.rgb = tinte de la estela
[shader("fragment")]
float4 trailsCompositeMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    float3 cur = tex0.Sample(uv).rgb;
    float3 d = tex1.Sample(uv).rgb - cur;
    float3 trail = (max(d, 0.0) + 0.5 * min(d, 0.0)) * pc.b.rgb * pc.a.x;
    return float4(clamp(cur + trail, 0.0, 1.0), 1.0);
}
