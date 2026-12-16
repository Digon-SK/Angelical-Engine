// Composicion final (sobre fullscreen.slang): gradacion y filtros de epoca. Sin HDR: la escena llega
// en 8 bits ya expuesta y recortada en blanco (common.slang: toSceneTarget), como en PS2
#include "post_common.slang"
// tex0 = escena (8 bits), tex1 = bloom, tex2 = escena desenfocada, tex3 = profundidad
struct CompositeUBO {
    float4 p0;  // - (1: la escena ya llega expuesta), gamma, contraste, saturacion
    float4 p1;  // brillo, intensidad bloom moderno, modo bloom, blur global
    float4 p2;  // dof activo, distancia de foco, rango, near
    float4 p3;  // vineta, aberracion cromatica, grano, tiempo
    float4 p4;  // -, posterizado, dithering, contornos
    float4 p5;  // ycbcr activo, matriz, ganancia luma, offset luma
    float4 p6;  // ganancia croma, offset Cb, offset Cr, rango limitado
    float4 p7;  // submuestreo croma, grosor contorno, -, intensidad bloom clasico
    float4 p8;  // mood: intensidad, frio, lechoso, desaturacion en penumbra
    float4 p9;  // mood: gamma de medios tonos
    float4 p10; // filtro de color PS2: rgb = tinte, a = cantidad
    float4 p11; // filtro de color PS2: xy = desplazamiento diagonal (uv)
    float4 screen;  // tamano de salida (xy), texel de entrada (zw)
    float4x4 reproject;  // (de los trails)
    float4 p12;  // ICO: ganancia rgb ("HighLight Color"/128), w = difusion (alfa 40/128)
    float4 p13;  // ICO: tinte de la copia desenfocada ((139,136,132)/128)
};
[[vk::binding(0, 1)]] ConstantBuffer<CompositeUBO> u;


// --- YCbCr ---
float2 kCoeffs() {
    int m = int(u.p5.y);
    if (m == 0) return float2(0.299, 0.114);    // BT.601 (SD)
    if (m == 2) return float2(0.2627, 0.0593);  // BT.2020 (UHD)
    return float2(0.2126, 0.0722);              // BT.709 (HD)
}
float3 rgbToYCbCr(float3 c, float2 k) {
    float y = k.x * c.r + (1.0 - k.x - k.y) * c.g + k.y * c.b;
    return float3(y, (c.b - y) / (2.0 * (1.0 - k.y)), (c.r - y) / (2.0 * (1.0 - k.x)));
}
float3 yCbCrToRgb(float3 v, float2 k) {
    float r = v.x + 2.0 * (1.0 - k.x) * v.z;
    float b = v.x + 2.0 * (1.0 - k.y) * v.y;
    float g = (v.x - k.x * r - k.y * b) / (1.0 - k.x - k.y);
    return float3(r, g, b);
}

float linearDepth(float d) { return u.p2.w / max(d, 1e-7); }  // Z invertida infinita

float3 sceneColor(float2 uv) {
    float3 c;
    float ca = u.p3.y;
    if (ca > 0.0) {
        float2 dir = (uv - 0.5) * ca * 0.02;
        c = float3(tex0.Sample(uv + dir).r, tex0.Sample(uv).g, tex0.Sample(uv - dir).b);
    } else {
        c = tex0.Sample(uv).rgb;
    }
    // desenfoque global / profundidad de campo
    float blur = u.p1.w;
    if (u.p2.x > 0.5) {
        float z = linearDepth(tex3.Sample(uv).r);
        blur = max(blur, saturate(abs(z - u.p2.y) / u.p2.z));
    }
    if (blur > 0.0) c = lerp(c, tex2.Sample(uv).rgb, blur);
    int bloomMode = int(u.p1.z);
    if (bloomMode == 2) c = lerp(c, tex1.Sample(uv).rgb, u.p1.y);
    else if (bloomMode == 1) c += tex1.Sample(uv).rgb * u.p7.w / max(u.p0.x, 1e-4);
    return c;
}

// escena lineal -> display (sin YCbCr)
float3 toDisplay(float3 c) {
    c = saturate(c);
    // contraste alrededor del gris medio, saturacion, brillo
    float l = luminance(c);
    c = lerp(float3(l), c, u.p0.w);
    c = max((c - 0.18) * u.p0.z + 0.18 + u.p1.x, 0.0);
    return pow(c, float3(1.0 / u.p0.y));  // codificacion gamma configurable
}

// Gradacion "lugubre y fria" (sobre color de display). Imita el aire de ICO / Shadow of the
// Colossus pero hacia el frio: la penumbra pierde color y se vuelve azul pizarra, las luces
// quedan palidas (blanco frio, no amarillo), los negros se levantan hacia un gris azulado lechoso
// y los medios tonos se oscurecen. El cielo y lo quemado por el bloom siguen brillando.
float3 moodGrade(float3 c) {
    float k = u.p8.x;
    if (k <= 0.0) return c;
    float3 o = c;
    float l = luminance(c);
    // menos color en la penumbra (la luz del sol conserva algo mas)
    float sat = 1.0 - u.p8.w * (1.0 - smoothstep(0.08, 0.6, l));
    // y los colores muy vivos (cielo cobalto, verde lima) se comprimen mas que los ya apagados
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    sat /= 1.0 + chroma * 1.3;
    c = lerp(float3(l), c, sat);
    // split toning frio: sombras azul pizarra, medios gris acero, luces blanco frio
    float3 tShadow = float3(0.78, 0.90, 1.10), tMid = float3(0.93, 0.98, 1.03), tHigh = float3(0.97, 0.99, 1.02);
    float3 tint = lerp(tShadow, tMid, smoothstep(0.02, 0.35, l));
    tint = lerp(tint, tHigh, smoothstep(0.45, 0.9, l));
    c *= lerp(float3(1.0), tint, u.p8.y);
    // medios tonos mas oscuros (gamma) sin hundir las luces
    c = pow(max(c, 0.0), float3(u.p9.x));
    // aspecto lechoso: suelo gris azulado y techo algo comprimido
    float3 floorC = float3(0.030, 0.040, 0.058), ceilC = float3(0.94, 0.96, 0.98);
    c = lerp(c, floorC + c * (ceilC - floorC), u.p8.z);
    return lerp(o, c, k);
}

// pc.a.z = 1: tex0 ya es la imagen gradada (pasada de gradacion previa, una vez por pixel)
float3 gradedColor(float2 uv) { return pc.a.z > 0.5 ? tex0.Sample(uv).rgb : moodGrade(toDisplay(sceneColor(uv))); }

// Filtro de color de la era PS2 ("bloom" de los sandbox de 2002): no hay umbral ni desenfoque
// gaussiano. La imagen ya en color de pantalla se suma a si misma, tintada con el color de la
// hora y desplazada unos pixeles en diagonal varias veces, y el resultado se satura a blanco.
// Todo se aclara un poco (la penumbra toma el tinte), las luces se queman y "chorrean" hacia
// abajo a la derecha en un halo corto y direccional. Implementacion propia de la idea.
// Saturacion con hombro: igual hasta 0,75 y luego se acerca a 1 sin cortar. El corte duro de la
// suma de 8 bits convertia un cielo rojizo (filtro fuerte del amanecer) en un plano rojo puro que
// aparecia y desaparecia segun cuanto cielo entraba en pantalla; asi las luces se siguen quemando
// pero el degradado del cielo y las nubes se conservan.
float3 softSat(float3 x) {
    const float k = 0.75;
    return lerp(x, k + (1.0 - k) * (1.0 - exp(-(x - k) / (1.0 - k))), step(k, x));
}
float3 colourFilter(float2 uv, float3 c) {
    float2 o = u.p11.xy;
    float3 halo = float3(0.0);
    float wsum = 0.0;
    for (int k = 1; k <= 4; ++k) {
        float w = 1.25 - 0.25 * float(k);  // las copias mas lejanas pesan menos
        halo += gradedColor(uv - o * (0.5 * float(k))) * w;  // de medio en medio pixel hasta el desplazamiento
        wsum += w;
    }
    halo = lerp(c, halo / wsum, 0.6);
    float3 add = halo * u.p10.rgb * u.p10.w;
    // dos sumas con saturacion intermedia, como el blend aditivo de 8 bits repetido
    c = softSat(c + add);
    return softSat(c + add * c);
}

// Imagen de ICO (PS2), reconstruida de su ejecutable: todo en color de pantalla de 8 bits como lo
// hace la GS. 1) "Post Effect 1": sprite con la copia desenfocada de la imagen, MODULATE por el
// tinte (139,136,132)/128 y mezcla (Cs-Cd)*As+Cd con As = 40/128: difusion blanda que lava el
// contraste y hace brillar el cielo y las paredes al sol. 2) "HighLight Color": la imagen se
// redibuja sobre si misma con MODULATE (R,G,B)/128 y la GS recorta en 255: ganancia por canal que
// quema las luces sin hombro (no hay tonemapper). Los dos productos se recortan como en 8 bits.
float3 icoGrade(float2 uv, float3 c) {
    float3 soft = saturate(moodGrade(toDisplay(tex2.Sample(uv).rgb)) * u.p13.rgb);
    c = lerp(c, soft, u.p12.w);
    return saturate(c * u.p12.rgb);
}

float3 displayColor(float2 uv) {
    float3 c = gradedColor(uv);
    int m = int(u.p1.z);
    return m == 3 ? colourFilter(uv, c) : m == 4 ? icoGrade(uv, c) : c;
}

[shader("fragment")]
float4 fragmentMain([[vk::location(0)]] float2 uv, float4 fragCoord : SV_Position) : SV_Target0 {
    if (pc.a.w > 0.5) {  // pasada de gradacion: solo tonemap + mood
        return float4(clamp(gradedColor(uv), 0.0, 1.0), 1.0);
    }
    float3 c = displayColor(uv);

    // contornos por discontinuidad de profundidad (complemento del cel shading)
    if (u.p4.w > 0.5) {
        float2 t = u.screen.zw * u.p7.y;
        float d0 = linearDepth(tex3.Sample(uv).r);
        float d1 = linearDepth(tex3.Sample(uv + float2(t.x, 0)).r);
        float d2 = linearDepth(tex3.Sample(uv + float2(0, t.y)).r);
        float d3 = linearDepth(tex3.Sample(uv - float2(t.x, 0)).r);
        float d4 = linearDepth(tex3.Sample(uv - float2(0, t.y)).r);
        float edge = abs(d1 + d2 + d3 + d4 - 4.0 * d0) / max(d0, 1.0);
        c *= 1.0 - smoothstep(0.08, 0.25, edge) * step(d0, 2000.0);
    }

    // Graduacion de color en espacio YCbCr (sobre R'G'B' codificado, como en video)
    if (u.p5.x > 0.5) {
        float2 k = kCoeffs();
        float3 ycc = rgbToYCbCr(c, k);
        if (u.p7.x > 0.5) {
            // submuestreo de croma 4:2:0: la croma se comparte en bloques de 2x2 pixeles
            float2 px = floor(uv * u.screen.xy / 2.0) * 2.0;
            float2 chroma = float2(0.0);
            for (int i = 0; i < 4; ++i) {
                float2 o = float2(i & 1, i >> 1) + 0.5;
                chroma += rgbToYCbCr(displayColor((px + o) / u.screen.xy), k).yz;
            }
            ycc.yz = chroma * 0.25;
        }
        ycc.x = ycc.x * u.p5.z + u.p5.w;
        ycc.yz = ycc.yz * u.p6.x + float2(u.p6.y, u.p6.z);
        if (u.p6.w > 0.5) {
            // rango limitado (TV 16-235 / 16-240) mostrado sin expandir: look "lavado" de video
            ycc.x = (16.0 + 219.0 * ycc.x) / 255.0;
            ycc.yz = ycc.yz * (224.0 / 255.0);
        }
        c = yCbCrToRgb(ycc, k);
    }

    // vineta
    float2 v = uv - 0.5;
    c *= 1.0 - u.p3.x * smoothstep(0.2, 0.9, dot(v, v) * 2.2);
    // grano de pelicula
    if (u.p3.z > 0.0 && u.p7.z < 0.5) {
        float n = frac(sin(dot(uv * u.screen.xy + u.p3.w * 61.7, float2(12.9898, 78.233))) * 43758.5453);
        c += (n - 0.5) * u.p3.z;
    }
    // papel: fibras y manchas estaticas fijadas a la pantalla (no parpadean)
    if (u.p7.z > 0.5) {
        float2 px = uv * u.screen.xy;
        float fib = frac(sin(dot(floor(px), float2(12.9898, 78.233))) * 43758.5453);
        float2 cell = floor(px / 9.0);
        float2 f = frac(px / 9.0);
        f = f * f * (3.0 - 2.0 * f);
        float h00 = frac(sin(dot(cell, float2(127.1, 311.7))) * 43758.5453);
        float h10 = frac(sin(dot(cell + float2(1, 0), float2(127.1, 311.7))) * 43758.5453);
        float h01 = frac(sin(dot(cell + float2(0, 1), float2(127.1, 311.7))) * 43758.5453);
        float h11 = frac(sin(dot(cell + float2(1, 1), float2(127.1, 311.7))) * 43758.5453);
        float blot = lerp(lerp(h00, h10, f.x), lerp(h01, h11, f.x), f.y);
        c *= 1.0 - 0.035 * blot - 0.03 * (fib - 0.5);
    }
    // posterizado (look retro)
    if (u.p4.y > 1.5) c = floor(c * u.p4.y + 0.5) / u.p4.y;
    // dithering ordenado (Bayer 4x4) contra bandas en 8 bits
    if (u.p4.z > 0.5) {
        int2 p = int2(fragCoord.xy) & 3;
        const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        c += (bayer[p.y * 4 + p.x] / 16.0 - 0.5) / 255.0;
    }
    return float4(clamp(c, 0.0, 1.0), 1.0);
}
