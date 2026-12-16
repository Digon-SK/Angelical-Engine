// Cielo pintado (solo degradado; las nubes van aparte), sol, luna con fases y estrellas
#pragma once
#include "common.slang"

static const float3 betaR = float3(5.8e-6, 13.5e-6, 33.1e-6);
static const float betaM = 21e-6;

float opticalAirMass(float cosZenith) {
    float c = max(cosZenith, 0.0);
    return 1.0 / (c + 0.15 * pow(93.885 - degrees(acos(c)), -1.253));
}

float3 atmosphere(float3 dir, float3 sunDir, float3 sunRadiance) {
    float mu = dot(dir, sunDir);
    float rayleighPhase = 3.0 / (16.0 * PI) * (1.0 + mu * mu);
    float g = 0.76;
    float miePhase = (1.0 - g * g) / (4.0 * PI * pow(1.0 + g * g - 2.0 * g * mu, 1.5));
    float massView = opticalAirMass(dir.y);
    float3 tau = (betaR * 8000.0 + betaM * 1200.0) * massView;
    float3 extinction = exp(-tau);
    float3 scatter = (betaR * 8000.0 * rayleighPhase + betaM * 1200.0 * miePhase);
    float3 inscatter = sunRadiance * scatter / (betaR * 8000.0 + betaM * 1200.0) * (1.0 - extinction);
    return inscatter * 3.0;
}

float stars(float3 dir, float time) {
    float3 p = dir * 420.0;
    float3 cell = floor(p);
    float h = hash13(cell);
    if (h < 0.985) return 0.0;
    float3 center = cell + float3(hash13(cell + 1.3), hash13(cell + 2.7), hash13(cell + 4.1));
    float d = length(p - center);
    float twinkle = 0.6 + 0.4 * sin(time * (2.0 + h * 6.0) + h * 100.0);
    return smoothstep(0.35, 0.0, d) * (h - 0.985) * 70.0 * twinkle;
}

float cloudDensity(float2 p, float coverage) {
    float n = 0.0, amp = 0.5;
    for (int i = 0; i < 5; ++i) {
        n += amp * valueNoise(p);
        p = p * 2.03 + float2(1.7, 9.2);
        amp *= 0.5;
    }
    return smoothstep(1.0 - coverage, 1.0 - coverage + 0.35, n);
}

// Cielo del estilo grafico: degradado plano (cielo alto -> horizonte), sol y luna como discos
// lisos con halo en anillos, nubes como manchas recortadas de dos tonos.
float3 graphicSky(float3 dir, bool drawDiscs) {
    float3 top = frame.gSkyTop.rgb, hor = frame.gHorizon.rgb;
    float h = max(dir.y, 0.0);
    float3 col = lerp(hor, top, smoothstep(0.0, 0.6, pow(h, 0.8)));
    if (dir.y < 0.0) col = lerp(hor, frame.fogColor.rgb, saturate(-dir.y * 6.0));
    float night = frame.sunColor.w;
    float time = frame.cameraWorld.w;
    if (drawDiscs) {
        if (night > 0.001) {
            float a = time * 0.002;
            float3 sd = float3(cos(a) * dir.x - sin(a) * dir.z, dir.y, sin(a) * dir.x + cos(a) * dir.z);
            col += float3(0.9, 0.9, 1.0) * step(0.5, stars(sd, time)) * 0.6 * night * smoothstep(0.0, 0.15, dir.y);
        }
        float3 sunDir = frame.sunDir.xyz;
        float sunCos = dot(dir, sunDir);
        float3 sunCol = lerp(frame.gLight.rgb, float3(1.0), 0.55);
        float aa = 0.00004;
        col = lerp(col, lerp(col, sunCol, 0.22), smoothstep(0.9965 - aa, 0.9965 + aa, sunCos) * (1.0 - night));  // halo
        col = lerp(col, sunCol, smoothstep(0.99935 - aa, 0.99935 + aa, sunCos) * (1.0 - night));       // disco
        float moonCos = dot(dir, frame.moonDir.xyz);
        col = lerp(col, float3(0.95, 0.93, 0.85), smoothstep(0.9993 - aa, 0.9993 + aa, moonCos) * night);
    }
    if (frame.fogParams.z > 0.5 && dir.y > 0.01) {
        float2 cp = (dir.xz / dir.y) * 1.2 + frame.cameraWorld.xz * 0.0005 + float2(time * 0.003, 0.0);
        float c = cloudDensity(cp, frame.fogParams.w * 0.8);
        float cs = cloudDensity(cp + float2(0.0, 0.06), frame.fogParams.w * 0.8);  // base algo desplazada = sombra
        float fade = smoothstep(0.02, 0.15, dir.y);
        float3 lit = lerp(hor, lerp(frame.gLight.rgb, float3(1.0), 0.4), 0.55);
        float3 shade = lerp(hor, top, 0.25) * 0.92;
        float inCloud = step(0.5, c) * fade;
        float3 cloud = lerp(lit, shade, step(0.5, cs) * (1.0 - step(0.75, c)));
        col = lerp(col, cloud, inCloud);
    }
    return col / max(frame.ambientSky.w, 1e-3);
}

// El cielo es solo el degradado pintado con el resplandor del sol y la luna (las nubes son objetos
// aparte: shaders/clouds.slang)
float3 paintedSky(float3 dir) {
    return skyGradient(max(dir.y, 0.0)) + skyGlow(dir);
}

float3 skyColor(float3 dir, bool drawDiscs) {
    if (frame.gSkyTop.w > 0.5) return graphicSky(dir, drawDiscs);
    float3 sunDir = frame.sunDir.xyz;
    float3 moonDir = frame.moonDir.xyz;
    float3 col = displayToScene(paintedSky(dir));
    float night = frame.sunColor.w;

    if (drawDiscs) {
        float time = frame.cameraWorld.w;
        // estrellas (rotan lentamente con el cielo)
        if (night > 0.001) {
            float a = time * 0.002;
            float3 sd = float3(cos(a) * dir.x - sin(a) * dir.z, dir.y, sin(a) * dir.x + cos(a) * dir.z);
            col += float3(stars(sd, time)) * night * smoothstep(0.0, 0.15, dir.y);
        }
        // disco solar con oscurecimiento de borde
        float sunCos = dot(dir, sunDir);
        float sunDisc = smoothstep(0.99985, 0.99993, sunCos);
        col += frame.sunColor.rgb * sunDisc * 40.0;
        // luna con fase (terminador aproximado)
        float moonCos = dot(dir, moonDir);
        if (moonCos > 0.9995) {
            float3 right = normalize(cross(moonDir, float3(0, 1, 0)));
            float3 up = cross(right, moonDir);
            float2 local = float2(dot(dir - moonDir, right), dot(dir - moonDir, up)) / 0.0316;
            float r2 = dot(local, local);
            if (r2 < 1.0) {
                float3 n = float3(local, sqrt(1.0 - r2));
                float phase = frame.moonDir.w * 2.0 * PI;
                float3 lightOnMoon = float3(sin(phase), 0.0, -cos(phase));
                float lit = smoothstep(-0.05, 0.1, dot(n, lightOnMoon));
                float crater = 0.85 + 0.15 * valueNoise(local * 6.0);
                float mask = smoothstep(1.0, 0.9, r2);
                // la cara oscura solo tapa estrellas de noche; de dia la atmosfera esta delante
                col = lerp(col, col * 0.15, mask * night);
                col += float3(0.9, 0.92, 1.0) * (lit * 1.6 * crater) * mask * lerp(0.35, 1.0, night);
            }
        }
        col += float3(0.5, 0.55, 0.7) * pow(max(moonCos, 0.0), 300.0) * 0.4 * night;
    }

    return col;
}
