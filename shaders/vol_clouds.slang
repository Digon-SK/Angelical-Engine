// Nubes volumetricas (engine/render/VolumetricClouds.cpp), con fullscreen.slang. Portadas del
// ejemplo "realtime_volumetric_clouds" de CGL (CLOUDS_FRAGMENT_SHADER_SOURCE):
//   Copyright (c) 2023 Jaysmito Mukherjee, licencia MIT (ver VolumetricClouds.h).
//   marchMain:     raymarching de la capa de nubes a baja resolucion, cortado por la profundidad de
//                  la escena. Sale rgb = luz dispersada (premultiplicada), a = opacidad.
//   compositeMain: reescalado a la resolucion interna que respeta los bordes de profundidad (el monte
//                  no se "mancha" de nube) y mezcla sobre la imagen HDR.
// Todo el calculo va en unidades del ejemplo (1 unidad = (techo - suelo) / 6 m), para que sus
// parametros signifiquen lo mismo.
#include "common.slang"

[[vk::binding(0, 1)]] Sampler2D sceneDepth;
[[vk::binding(1, 1)]] Sampler2D lowClouds;
[[vk::binding(2, 1)]] Sampler3D shapeNoise;   // u_shapeNoise  (128^3; r guardado /2)
[[vk::binding(3, 1)]] Sampler3D detailNoise;  // u_detailNoise (64^3)
[[vk::binding(4, 1)]] Sampler2D lightGrid;    // red de luz: kGridY niveles de kGridX x kGridZ, uno al lado del otro

struct CloudPush {
    float4 a;  // suelo (m), techo (m), metros por unidad, distancia maxima (m)
    float4 b;  // u_scale, u_threshold, u_densityFactor, u_heightFactor
    float4 c;  // u_detailScale, u_lightAbsorptionThroughCloud, u_lightAbsorptionTowardsSun, ambiente
    float4 d;  // deriva del viento xz (unidades), u_numSteps, u_numLightSteps
    float4 e;  // tamano de la imagen de nubes (xy) y su inversa (zw)
    float4 f;  // u_phaseParams
    float4 g;  // red de luz: origen xz (unidades, en el mundo), paso (unidades), 1 = luz por vertices
    float4 h;  // x = brillo (albedo de la nube)
};
[[vk::push_constant]] ConstantBuffer<CloudPush> pc;

float remap01(float v, float low, float high) { return (v - low) / (high - low); }

// --- sampleDensity del ejemplo (pos en unidades; la deriva hace de u_offset + animacion) ---------
float sampleDensity(float3 pos) {
    float3 shapeAnimOffset = float3(pc.d.x, 0.0, pc.d.y);
    float3 detailAnimOffset = shapeAnimOffset * 1.3;
    float3 uvw = (pos + shapeAnimOffset) * pc.b.x;

    float baseU = pc.a.x / pc.a.z;
    float heightPercent = (pos.y - baseU) / 6.0;
    const float gMin = 0.4, gMax = 0.6;
    float heightGrad = saturate(remap01(heightPercent, 0.0, gMin)) * saturate(remap01(heightPercent, 1.0, gMax));
    heightGrad = pow(heightGrad, pc.b.w);

    float4 shape = shapeNoise.SampleLevel(uvw * 0.03, 0.0);
    shape.r *= 2.0;
    float density = dot(shape, float4(0.25)) * heightGrad;  // u_shapeNoiseWeights = (1,1,1,1)
    density = max(0.0, density - pc.b.y);

    if (density > 0.0) {
        float3 detailuvw = (pos + detailAnimOffset) * pc.c.x;
        float detail = dot(detailNoise.SampleLevel(detailuvw * 0.03, 0.0), float4(0.25));  // u_detailNoiseWeights = (1,1,1,1)
        float oneMinusDetail = 1.0 - detail;
        density = density * oneMinusDetail * oneMinusDetail * oneMinusDetail;
    }
    return density * pc.b.z;
}

// Henyey-Greenstein
float hg(float a, float g) {
    float g2 = g * g;
    float denom = pow(1.0 + g2 - 2.0 * g * a, 1.5) * 4.0 * 3.14159;
    return (1.0 - g2) / denom;
}

float phase(float cosAngle) {
    float blend = 0.5;
    float hgBlend = hg(cosAngle, pc.f.x) * (1.0 - blend) + hg(cosAngle, -pc.f.y) * blend;
    return pc.f.z + hgBlend * pc.f.w;
}

// tramo de un rayo dentro de la capa (la caja del ejemplo, sin paredes): (distancia hasta ella, dentro)
float2 raySlabDst(float3 ro, float3 rd, float baseU, float topU) {
    if (abs(rd.y) < 1e-6) return (ro.y > baseU && ro.y < topU) ? float2(0.0, 1e9) : float2(0.0, 0.0);
    float ta = (baseU - ro.y) / rd.y, tb = (topU - ro.y) / rd.y;
    float dstA = min(ta, tb), dstB = max(ta, tb);
    float dstToBox = max(0.0, dstA);
    return float2(dstToBox, max(0.0, dstB - dstToBox));
}

float3 lightDirection() { return frame.sunDir.y > -0.05 ? frame.sunDir.xyz : frame.moonDir.xyz; }  // de noche, la luna

float lightmarch(float3 pos, float3 dirToLight) {
    float baseU = pc.a.x / pc.a.z;
    float2 dst = raySlabDst(pos, dirToLight, baseU, baseU + 6.0);
    // la caja del ejemplo mide 12 de ancho: la marcha hacia el sol no pasa de ahi (con el sol bajo
    // la capa infinita daria tramos enormes)
    float dstInsideBox = min(dst.y, 12.0);
    int n = int(pc.d.w);
    float dstStep = dstInsideBox / float(n);
    float totalDensity = 0.0;
    for (int i = 0; i < n; i++) {
        float3 rayPos = pos + dirToLight * (dst.x + dstStep * float(i));
        totalDensity += sampleDensity(rayPos) * dstStep;
    }
    return exp(-totalDensity * pc.c.z);
}

// --- Luz por vertices ------------------------------------------------------------------------------
// Como el prelight de los modelos: la luz (transmitancia hacia el sol) solo se calcula en los
// vertices de una red fija en la nube (gridMain) y en cada muestra se interpola por tetraedros: la
// celda se parte en 6 tetraedros (Kuhn: segun el orden de las coordenadas locales) y la luz es la
// mezcla baricentrica de sus 4 vertices, lo mismo que un triangulo con 3. Sale lineal a trozos:
// facetas y degradados rectos que siguen las aristas de la red.
static const int kGridX = 160, kGridY = 9, kGridZ = 160;  // VolumetricClouds.cpp

float gridVertex(int3 v) {
    v = clamp(v, int3(0), int3(kGridX - 1, kGridY - 1, kGridZ - 1));
    float2 texel = float2(float(v.y * kGridX + v.x) + 0.5, float(v.z) + 0.5);
    return lightGrid.SampleLevel(texel / float2(kGridX * kGridY, kGridZ), 0.0).r;
}

float vertexLight(float3 pos) {
    float baseU = pc.a.x / pc.a.z;
    float3 gp = float3((pos.x - pc.g.x) / pc.g.z, (pos.y - baseU) / 6.0 * float(kGridY - 1), (pos.z - pc.g.y) / pc.g.z);
    float3 cell = floor(gp);
    float3 f = gp - cell;
    int3 c0 = int3(cell);
    // orden de los ejes de mayor a menor coordenada local: el camino 000 -> 111 por las aristas
    int3 e1, e2;
    float f1, f2, f3;
    if (f.x >= f.y) {
        if (f.y >= f.z)      { e1 = int3(1, 0, 0); e2 = int3(1, 1, 0); f1 = f.x; f2 = f.y; f3 = f.z; }
        else if (f.x >= f.z) { e1 = int3(1, 0, 0); e2 = int3(1, 0, 1); f1 = f.x; f2 = f.z; f3 = f.y; }
        else                 { e1 = int3(0, 0, 1); e2 = int3(1, 0, 1); f1 = f.z; f2 = f.x; f3 = f.y; }
    } else {
        if (f.x >= f.z)      { e1 = int3(0, 1, 0); e2 = int3(1, 1, 0); f1 = f.y; f2 = f.x; f3 = f.z; }
        else if (f.y >= f.z) { e1 = int3(0, 1, 0); e2 = int3(0, 1, 1); f1 = f.y; f2 = f.z; f3 = f.x; }
        else                 { e1 = int3(0, 0, 1); e2 = int3(0, 1, 1); f1 = f.z; f2 = f.y; f3 = f.x; }
    }
    float v0 = gridVertex(c0), v1 = gridVertex(c0 + e1), v2 = gridVertex(c0 + e2), v3 = gridVertex(c0 + int3(1, 1, 1));
    // baricentricas del tetraedro (v0, v1, v2, v3)
    return v0 * (1.0 - f1) + v1 * (f1 - f2) + v2 * (f2 - f3) + v3 * f3;
}

// Rellena la red: un pixel por vertice (nivel y en tiras horizontales)
[shader("fragment")]
float gridMain(float4 fragCoord : SV_Position) : SV_Target0 {
    int px = int(fragCoord.x), iz = int(fragCoord.y);
    int iy = px / kGridX, ix = px - iy * kGridX;
    float baseU = pc.a.x / pc.a.z;
    float3 pos = float3(pc.g.x + float(ix) * pc.g.z, baseU + float(iy) * 6.0 / float(kGridY - 1), pc.g.y + float(iz) * pc.g.z);
    return lightmarch(pos, lightDirection());
}

// ruido de gradiente intercalado (Jimenez): desfase del inicio de la marcha por pixel (con pocos
// pasos el ejemplo haria bandas)
float ign(float2 px) { return frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715)))); }

// NDC de la escena para un uv de pantalla. La escena se dibuja con el viewport invertido en vertical
// (altura negativa, Renderer.cpp): arriba de la imagen es y = +1. Estas pasadas usan un viewport
// normal, asi que hay que darle la vuelta a la y para usar invViewProj.
// El reflejo del agua (pc.h.y = 1) va con viewport sin invertir (imagen boca abajo): ahi arriba es y = -1. Su
// invViewProj lleva el espejo: devuelve los puntos reales (sobre el agua) vistos desde la camara reflejada, que esta
// bajo el plano del agua a la misma distancia que la de verdad; los rayos salen de ella.
float2 sceneNdc(float2 uv) { return float2(uv.x * 2.0 - 1.0, pc.h.y > 0.5 ? uv.y * 2.0 - 1.0 : 1.0 - uv.y * 2.0); }
float3 viewOrigin() { return pc.h.y > 0.5 ? float3(0.0, 2.0 * (frame.reflectInfo.y - frame.cameraWorld.y), 0.0) : float3(0.0); }

float3 rayDir(float2 ndc) {
    float4 p = mul(float4(ndc, 1.0, 1.0), frame.invViewProj);
    return normalize(p.xyz / p.w - viewOrigin());
}
// distancia a la camara del punto de la escena en ese pixel (infinita si es cielo)
float sceneDistance(float2 uv, float2 ndc) {
    float d = sceneDepth.SampleLevel(uv, 0.0).r;
    if (d <= 0.0) return 1e9;  // Z invertida: 0 = plano lejano
    float4 p = mul(float4(ndc, d, 1.0), frame.invViewProj);
    return length(p.xyz / p.w - viewOrigin());
}

[shader("fragment")]
float4 marchMain([[vk::location(0)]] float2 uv, float4 fragCoord : SV_Position) : SV_Target0 {
    if (frame.skyBand.w <= 0.0) return float4(0.0);  // sin nubes
    float unit = pc.a.z;
    float2 ndc = sceneNdc(uv);
    float3 rayOrigin = (frame.cameraWorld.xyz + viewOrigin()) / unit;
    float3 rayDirection = rayDir(ndc);

    float baseU = pc.a.x / unit;
    float2 dst = raySlabDst(rayOrigin, rayDirection, baseU, baseU + 6.0);
    float dstToBox = dst.x;
    float dstInsideBox = min(dst.y, max(pc.a.w / unit - dstToBox, 0.0));
    float depth = sceneDistance(uv, ndc) / unit;

    int numSteps = int(pc.d.z);
    float dstStep = dstInsideBox / float(numSteps);
    float dstLimit = min(depth - dstToBox, dstInsideBox);
    if (dstLimit <= 0.0) return float4(0.0);

    float3 dirToLight = lightDirection();
    float phaseValue = phase(dot(rayDirection, dirToLight));
    float transmittance = 1.0;
    float lightEnergy = 0.0;
    float dWeighted = 0.0;
    float dstTraveled = dstStep * ign(fragCoord.xy);
    for (int i = 0; i < numSteps && dstTraveled < dstLimit; ++i) {
        float3 rayPos = rayOrigin + rayDirection * (dstToBox + dstTraveled);
        float density = sampleDensity(rayPos);
        if (density > 0.0) {
            float lightTransmittance = pc.g.w > 0.5 ? vertexLight(rayPos) : lightmarch(rayPos, dirToLight);
            lightEnergy += density * dstStep * transmittance * lightTransmittance * phaseValue;
            float before = transmittance;
            transmittance *= exp(-density * dstStep * pc.c.y);
            dWeighted += (before - transmittance) * (dstToBox + dstTraveled);
            if (transmittance < 0.01) break;
        }
        dstTraveled += dstStep;
    }
    float alpha = 1.0 - transmittance;
    if (alpha <= 1e-4) return float4(0.0);

    // color = fondo * transmitancia + energia * u_lightColor (el fondo lo pone la mezcla). Luz =
    // la del sol/luna del frame; el ambiente del cielo rellena la sombra (el ejemplo no lo tiene)
    // (x brillo: con la radiancia del sol tal cual la nube sale como una pared blanca al sol y se
    // satura, sin que se vea su sombra)
    // (los dos terminos llevan su color del timecyc: cara al sol y sombra)
    float3 col = (lightEnergy * frame.lightColor.rgb * frame.volCloudLit.rgb + alpha * frame.ambientSky.rgb * pc.c.w * frame.volCloudShade.rgb) * pc.h.x;
    // niebla del horizonte a la distancia media de la nube, como el resto del paisaje
    float tc = dWeighted / alpha * unit;
    float3 c = applyFog(col / alpha, rayDirection * tc);
    alpha *= 1.0 - smoothstep(pc.a.w * 0.7, pc.a.w, tc);  // sin corte en la distancia maxima
    alpha *= frame.skyBand.w;
    return float4(c * alpha, alpha);
}

[shader("fragment")]
float4 compositeMain([[vk::location(0)]] float2 uv) : SV_Target0 {
    // reescalado bilateral (tienda de 3x3 texeles de baja resolucion: borra el tramado del desfase
    // de la marcha): 4 lecturas bilineales a +-0,5 texel, pesadas ademas por lo parecida que es la
    // profundidad de su centro a la de este pixel
    float d0 = sceneDistance(uv, sceneNdc(uv));
    float4 acc = float4(0.0);
    float wsum = 0.0;
    for (int k = 0; k < 4; ++k) {
        float2 o = float2(k & 1, k >> 1) - 0.5;
        float2 cuv = uv + o * pc.e.zw;
        float dk = sceneDistance(cuv, sceneNdc(cuv));
        float rel = abs(log(max(dk, 0.1) / max(d0, 0.1)));
        float w = exp(-rel * 6.0) + 1e-4;
        acc += lowClouds.SampleLevel(cuv, 0.0) * w;
        wsum += w;
    }
    float4 c = acc / max(wsum, 1e-5);
    if (c.a < 0.002) discard;
    return toSceneTarget(float4(c.rgb / c.a, c.a));
}
