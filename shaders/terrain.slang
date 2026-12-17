// Terreno: nodos de la rejilla de alturas (vertex) y materiales por bioma (fragment)
#include "shading.slang"

struct TerrainVertex {
    [[vk::location(0)]] uint2 grid;        // R16G16_UINT
    [[vk::location(1)]] float height;
    [[vk::location(2)]] float2 normalOct;  // R16G16_SNORM
    [[vk::location(3)]] float4 material;   // R8G8B8A8_UNORM
};

struct TerrainNode {
    float4 originSpacing;  // origen relativo a camara (xyz), w = separacion entre vertices
    float4 params;         // x = profundidad de faldon, y = lod, z = progreso del fundido, w = +1 entra / -1 sale
};
[[vk::binding(2, 0)]] StructuredBuffer<TerrainNode> nodes;

// Posicion del vertice relativa a la camara (los faldones bajan params.x)
float3 terrainPosition(TerrainVertex i, TerrainNode node, out bool skirt) {
    skirt = (i.grid.x & 0x8000u) != 0u;
    float2 g = float2(float(i.grid.x & 0x7FFFu), float(i.grid.y & 0xFFu));  // byte alto de y = oclusion
    float3 rel = node.originSpacing.xyz + float3(g.x * node.originSpacing.w, i.height, g.y * node.originSpacing.w);
    if (skirt) rel.y -= node.params.x;
    return rel;
}

#ifdef SHADOW_PASS
struct ShadowPush { float4x4 lightViewProj; };
[[vk::push_constant]] ConstantBuffer<ShadowPush> pc;

[shader("vertex")]
float4 vertexMain(TerrainVertex i, uint instance : SV_VulkanInstanceID) : SV_Position {
    bool skirt;
    float3 rel = terrainPosition(i, nodes[instance], skirt);
    return mul(float4(rel, 1.0), pc.lightViewProj);
}
#else
[shader("vertex")]
SurfaceVSOut vertexMain(TerrainVertex i, uint instance : SV_VulkanInstanceID) {
    TerrainNode node = nodes[instance];
    bool skirt;
    float3 rel = terrainPosition(i, node, skirt);

    float3 N = decodeOct(i.normalOct);
    SurfaceVSOut o;
    o.v.relPos = rel;
    o.v.normal = N;
    o.v.material = i.material;
    o.v.vDiffuse = float3(0.0);
    o.v.vSpecular = float3(0.0);
    o.v.surf = float4(0.0);
    o.v.localPos = float3(node.params.w, node.params.z, 0.0);  // el terreno no usa localPos: fundido entre LODs
    o.v.localNormal = float3(0.0, 1.0, 0.0);
    // prelight del vertice: sol (sombra horneada por hora) y oclusion ambiental horneada al generar el nodo
    float3 top = rel + float3(0.0, skirt ? node.params.x : 0.0, 0.0);
    float occ = float(i.grid.y >> 8) / 255.0;                 // concavidad del relieve (horneada en el nodo)
    occ = 1.0 - (1.0 - occ) * (1.0 - prelightSky(top));      // + edificios, copas y valles alrededor
    o.v.prelit = float2(prelightSun(top, N), occ);
    float4 viewPos = mul(float4(rel, 1.0), frame.view);
    o.v.viewDepth = -viewPos.z;
    if (frame.lighting.x == LIGHT_PER_VERTEX) {
        float3 V = normalize(-rel);
        LightResult l = evalDirectional(N, V, frame.lightDir.xyz, frame.lightColor.rgb, 0.85, frame.lightingParams.y * 0.3);
        o.v.vDiffuse = l.diffuse;
        o.v.vSpecular = l.specular;
    } else if (frame.lighting.x == LIGHT_VERTEX_EMULATED) {
        // per-vertex emulado (shading.slang): N.L y brillo del vertice sin el color del sol, con la
        // rugosidad que el fragment da a la mezcla de materiales (y al suelo mojado)
        float4 m = i.material;
        float grass = max(1.0 - m.r - m.g - m.b, 0.0);
        float rough = grass * 0.92 + m.r * 0.7 + m.g * 0.4 + m.b * 0.95;
        float wet = saturate((frame.ambientGround.w + 0.5 - (rel.y + frame.cameraWorld.y)) * 0.5);
        rough = lerp(rough, 0.3, wet);
        LightResult l = evalDirectional(N, normalize(-rel), frame.lightDir.xyz, float3(1.0), rough, frame.lightingParams.y);
        o.v.vDiffuse = float3(l.diffuse.x, l.specular.x, 0.0);
    }
    o.position = psxSnap(mul(float4(rel, 1.0), frame.viewProj));
    o.clip = reflectClip(rel);
    return o;
}
#endif

// Materiales del terreno: texturas de superficie por bioma (estilo sexta generacion) o, sin
// ellas, materiales procedurales (cero ancho de banda de memoria)
// Fundido entre niveles de detalle con tramado (screen-door): el nodo que entra ocupa los pixeles
// del patron de Bayer por debajo del progreso y el que sale el resto. Complementarios: sin huecos.
// Variante TERRAIN_SOLID (nodos que no estan fundiendose, la gran mayoria): sin 'discard' en el
// shader, la GPU puede hacer la prueba de profundidad ANTES de sombrear (early-Z) y el suelo tapado
// por lomas y edificios no se sombrea. Solo los nodos en fundido usan la variante con tramado.
void lodDither() {
#ifndef TERRAIN_SOLID
    float dir = vin.localPos.x, t = vin.localPos.y;
    if (abs(dir) < 0.5) return;
    const float bayer[16] = {0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0};
    int2 p = int2(gFragCoord.xy) & 3;
    float d = (bayer[p.y * 4 + p.x] + 0.5) / 16.0;
    if (dir > 0.0 ? d >= t : d < t) discard;
#endif
}

// Suelo de biomas en el punto xz del mapa: una textura por bioma, mezclada entre los 4 texeles
// vecinos del mapa con pesos bilineales + altura de la textura (transiciones irregulares, no
// cuadriculas). El color del mapa fija el tono a gran escala y la textura aporta el detalle
// (cociente con su media). Solo depende de (x, z): no se calcula por pixel, se hornea en la cache
// del suelo (GroundCache, groundBakeMain) y el terreno la lee (groundCacheSample).
float3 biomeGround(float2 xz, out float groundH) {
    const float groundTile = 5.0;
    const float2 guv = xz / groundTile;
    const float3 mapCol = mapColorTex.SampleLevel(mapUV(xz), 0.0).rgb;
    const int biome = mapBiome(xz);
    const float n2 = tnoise2(xz * 0.02);
    // posicion con jitter (rompe la rejilla de 18 m del mapa de biomas)
    float2 jp = xz + (float2(tnoise2(xz * 0.031), tnoise2(xz * 0.031 + 17.3)) - 0.5) * 34.0;
    int2 sz = texSize(mapColorTex);
    float2 tc = mapUV(jp) * float2(sz) - 0.5;
    int2 t0 = int2(floor(tc));
    float2 f = tc - float2(t0);
    int ids[4];
    float wts[4] = {(1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y};
    for (int i = 0; i < 4; ++i) {
        int2 t = clamp(t0 + int2(i & 1, i >> 1), int2(0), sz - 1);
        ids[i] = int(mapColorTex.Load(int3(t, 0)).a * 255.0 + 0.5);
    }
    // fusiona biomas repetidos (lo normal: 1 sola muestra de textura)
    for (int i = 1; i < 4; ++i)
        for (int j = 0; j < i; ++j)
            if (ids[j] == ids[i] && wts[i] > 0.0) { wts[j] += wts[i]; wts[i] = 0.0; }
    float4 smp[4];
    float3 own[4];
    float best = 0.0;
    for (int i = 0; i < 4; ++i) {
        smp[i] = float4(0.0);
        own[i] = float3(0.0);
        if (wts[i] <= 0.0) continue;
        int layer = biomeGroundLayer(ids[i]);
        float3 mean;
        float4 c = surfaceVaried(guv, xz, layer, mean);  // manchas de variantes por el mundo
        // La variante aporta su dibujo (detalle relativo a su media), algo de brillo (+-20 %)
        // y un 30 % de su tono, sobre la media de la capa base: manchas que se leen sin
        // romper la paleta del bioma (el musgo no vuelve fosforito el suelo del bosque)
        {
            const float3 L = float3(0.2126, 0.7152, 0.0722);
            float3 mb = max(surfaceMean(layer), float3(0.02));
            mean = max(mean, float3(0.02));
            float lv = dot(mean, L), lb = dot(mb, L);
            float3 hue = clamp(lerp(float3(1.0), (mean / lv) / (mb / lb), 0.3), float3(0.8), float3(1.25));
            c.rgb = mb * (c.rgb / mean) * clamp(lv / lb, 0.8, 1.2) * hue;
            mean = mb;
        }
        // detalle suavizado (cociente con la media) + color propio de la textura
        smp[i] = float4(lerp(float3(1.0), c.rgb / mean, 0.9), c.a);
        own[i] = c.rgb;
        wts[i] = wts[i] + c.a * 0.45;
        best = max(best, wts[i]);
    }
    float3 acc = float3(0.0), accOwn = float3(0.0);
    float wsum = 0.0, hsum = 0.0;
    for (int i = 0; i < 4; ++i) {
        float w = max(wts[i] - (best - 0.22), 0.0);
        acc += smp[i].rgb * w;
        accOwn += own[i] * w;
        hsum += smp[i].a * w;
        wsum += w;
    }
    float3 detail = clamp(acc / max(wsum, 1e-4), float3(0.0), float3(2.6));
    groundH = hsum / max(wsum, 1e-4);
    float3 base = pow(mapCol, float3(2.2)) * (0.9 + 0.2 * n2);
    // 60 % tono del mapa (bioma, flores, azufre) con detalle + 40 % color propio de la
    // textura igualado en luminancia: suelo "fotografico" y menos saturado, como en la epoca
    float3 ownC = accOwn / max(wsum, 1e-4);
    float lb = dot(base, float3(0.2126, 0.7152, 0.0722));
    float lm = max(dot(surfaceTex.SampleLevel(float3(0.5, 0.5, float(biomeGroundLayer(biome))), 16.0).rgb, float3(0.2126, 0.7152, 0.0722)), 1e-3);
    // Las texturas del terreno llevan su paleta pintada (docs/guia_texturas.md): mandan en
    // el tono (70 %) y el mapa aporta el brillo a gran escala (acotado) y un 30 % de matiz
    return lerp(base * detail, ownC * clamp(lb / lm, 0.7, 1.35), 0.7);
}

#ifdef GROUND_BAKE
// Horneado de la cache del suelo (GroundCache.cpp): un texel por pixel. Las derivadas de pantalla
// valen aqui el texel del nivel, asi que el mosaico estocastico y los mips de las texturas eligen
// el detalle que corresponde a ese nivel (los niveles gruesos convergen solos a las medias).
struct GroundBakePush {
    float4 rect;   // xy = esquina del primer texel relativa a la camara (m), zw = ese texel en la textura
    float4 texel;  // x = metros por texel del nivel
};
[[vk::push_constant]] ConstantBuffer<GroundBakePush> bake;

[shader("fragment")]
float4 groundBakeMain(float4 pos : SV_Position) : SV_Target0 {
    // (relativo a la camara y luego + camara: la misma precision que world en el terreno)
    float2 rel = bake.rect.xy + (pos.xy - bake.rect.zw) * bake.texel.x;
    float2 xz = rel + frame.cameraWorld.xz;
    float h;
    float3 g = biomeGround(xz, h);
    return float4(g, h);
}
#else
// Lectura de la cache del suelo: el nivel sale del tamano del pixel en el suelo (como el mip de una
// textura, con anisotropia 2 como el muestreador de superficie) y de la distancia, porque cada
// nivel solo cubre un cuadrado alrededor de la camara; se funden dos niveles (sin saltos).
[[vk::binding(18, 0)]] Sampler2DArray groundCacheTex;
float2 groundCacheOffset(int L) {
    float4 o = frame.groundCacheOff[L >> 1];
    return (L & 1) != 0 ? o.zw : o.xy;
}
float4 groundCacheSample(float2 rel) {
#ifdef HZ_FRAGMENT
    const float2 dx = ddx(rel), dy = ddy(rel);
#else
    const float2 dx = float2(0.0), dy = float2(0.0);
#endif
    const float la = dot(dx, dx), lb = dot(dy, dy);
    const float fp = sqrt(max(min(la, lb), max(la, lb) * 0.25));
    const float lodF = log2(max(fp * frame.groundCache.w, 1e-8));
    // cobertura: el nivel a cubre hasta 2^a semilados del nivel 0; en su ultimo 20 % se funde con a + 1
    const float x = max(abs(rel.x), abs(rel.y)) * frame.groundCache.z;
    const float a = max(ceil(log2(max(x, 1e-8))), 0.0);
    const float lodC = a + saturate((x * exp2(-a) - 0.8) * 5.0);
    const float maxL = frame.groundCache.y - 1.0;
    const float lod = clamp(max(lodF, lodC), 0.0, maxL);
    const float L0 = floor(lod), t = lod - L0;
    float s = frame.groundCache.x * exp2(-L0);
    float4 c = groundCacheTex.SampleGrad(float3(groundCacheOffset(int(L0)) + rel * s, L0), dx * s, dy * s);
    if (t > 0.0) {
        s *= 0.5;
        float4 c1 = groundCacheTex.SampleGrad(float3(groundCacheOffset(int(L0) + 1) + rel * s, L0 + 1.0), dx * s, dy * s);
        c = lerp(c, c1, t);
    }
    return c;
}
#endif

#ifndef GROUND_BAKE
[shader("fragment")]
float4 fragmentMain(SurfaceFragIn fin) : SV_Target0 {
    loadVaryings(fin);
    lodDither();
    float3 world = vin.relPos + frame.cameraWorld.xyz;
    // Detalle lejano: a la distancia lightInfo.z un pixel ya cubre varios texeles del suelo
    // (render.terrain_far_texels; Renderer.cpp la calcula con la resolucion y el campo de vision) y
    // las texturas minificadas solo aportan su color medio, que es lo que dan sus ultimos mips. Desde
    // ahi cada lectura se funde con la media de su capa y a 1,6 veces esa distancia ya no se lee:
    // manchas de bioma, variantes, roca, nieve y mugre siguen igual, solo se ahorra el muestreo.
    // Los nodos enteros mas alla usan la variante TERRAIN_FAR, que da exactamente lo mismo.
    // (la roca y los cortados, de baldosa mayor, conservan su textura hasta mas lejos: farKTile)
    gFarDist = length(vin.relPos);
#ifndef TERRAIN_FAR
    if (frame.lightInfo.z > 0.0) gFarK = smoothstep(frame.lightInfo.z, frame.lightInfo.z * 1.6, gFarDist);
#endif
    float4 m = vin.material;
    float rock = m.r, snow = m.g, sand = m.b, moist = m.a;
    float grass = max(1.0 - rock - snow - sand, 0.0);

    // detalle que se desvanece con la distancia (evita aliasing a lo lejos)
    float fade = saturate(1.0 - vin.viewDepth / 900.0);
    float n1 = lerp(0.5, tnoise2(world.xz * 0.35), fade);
    float n2 = tnoise2(world.xz * 0.02);
    float n3 = lerp(0.5, tnoise2(world.xz * 1.7 + world.y * 0.5), fade * fade);

    float3 grassDry = float3(0.21, 0.22, 0.09), grassLush = float3(0.06, 0.17, 0.035);
    float3 grassCol = lerp(grassDry, grassLush, saturate(moist * 1.3 - 0.1 + (n2 - 0.5) * 0.4)) * (0.75 + 0.5 * n1);
    float3 rockCol = lerp(float3(0.24, 0.22, 0.20), float3(0.42, 0.39, 0.35), n3) * (0.85 + 0.3 * n2);
    float3 snowCol = float3(0.90, 0.93, 0.97) * (0.95 + 0.05 * n1);
    float3 sandCol = float3(0.74, 0.67, 0.48) * (0.9 + 0.2 * n1);

    float3 albedo = grassCol * grass + rockCol * rock + snowCol * snow + sandCol * sand;

    // Mapa del mundo: el suelo toma el color pintado del bioma (playas, dunas, flores, azufre...)
    bool hasMap = frame.worldMap2.y > 0.5;
    float3 mapCol = float3(0.5);
    int biome = 1;
    if (hasMap) {
        mapCol = mapColorTex.SampleLevel(mapUV(world.xz), 0.0).rgb;
        biome = mapBiome(world.xz);
        float3 gm = pow(mapCol, float3(2.2)) * (0.82 + 0.36 * n1) * (0.9 + 0.2 * n2);
        // roca por bioma: basalto oscuro en volcanes, caliza blanca en el karst
        if (biome == 6 || biome == 20) rockCol = lerp(float3(0.07, 0.06, 0.06), float3(0.16, 0.13, 0.12), n3);
        else if (biome == 13) rockCol = lerp(float3(0.55, 0.55, 0.50), float3(0.72, 0.72, 0.66), n3);
        albedo = gm * grass + rockCol * rock + snowCol * snow;
    }

    // ---- Texturas de superficie (estilo sexta generacion) ----
    // Suelo: una textura por bioma, mezclada entre los 4 texeles vecinos del mapa con pesos
    // bilineales + altura de la textura (transiciones irregulares, no cuadriculas). El color del
    // mapa fija el tono a gran escala y la textura aporta el detalle (cociente con su media):
    // a lo lejos el mip mas pequeno vale la media y el suelo converge al color del mapa / SLOD.
    if (texturesOn()) {
        const float groundTile = 5.0, rockTile = 9.0;
        float2 guv = world.xz / groundTile;
        float3 ground;
        float groundH;
        int rockLayer = TEX_ROCK;
        if (hasMap) {
            // suelo de biomas: horneado alrededor de la camara (GroundCache, ver biomeGround)
            {
                float4 gc = groundCacheSample(vin.relPos.xz);
                ground = gc.rgb;
                groundH = gc.a;
            }
            // orilla del mar: arena (coralina en el sur subtropical)
            float sea = 1.0 - smoothstep(1.2, 4.0, world.y);
            if (sea > 0.0 && biome != 9 && biome != 14) {
                int sl = (biome == 8) ? TEX_CORAL : TEX_SAND;
                float4 sc = surfaceSample(guv * 0.8, sl);
                float k = smoothstep(0.35, 0.65, sea + (sc.a - groundH) * 0.4);
                ground = lerp(ground, sc.rgb * (biome == 8 ? 1.0 : 0.95), k);
            }
            // Mascara de suelo del paraje (Edo, game/EdoCity.cpp): hierba en manchas sobre la tierra de la
            // ciudad (meseta, taludes, orillas), caminos pisados con el borde roto, roderas y carcavas en las
            // cuestas, y suelo humedo junto al agua. Un solo texel por pixel (2 m, filtrado bilineal).
            if (frame.groundMask.z > 0.0) {
                float2 muv = (world.xz - frame.groundMask.xy) * frame.groundMask.zw;
                if (muv.x > 0.0 && muv.y > 0.0 && muv.x < 1.0 && muv.y < 1.0) {
                    float4 gm = groundMaskTex.SampleLevel(muv, 0.0);
                    // camino: el perfil (0 borde, 1 eje) contra ruido da un borde mordido por la hierba
                    float edgeN = tnoise2(world.xz * 0.55) * 0.6 + tnoise2(world.xz * 1.9 + 3.1) * 0.4;
                    float pk = smoothstep(0.06, 0.2, gm.r + (edgeN - 0.5) * 0.3);
                    // hierba en manchas de 5-30 m; nunca sobre el camino
                    float patches = tnoise2(world.xz * 0.045 + 11.0) * 0.55 + tnoise2(world.xz * 0.19 + 7.1) * 0.3 + edgeN * 0.15;
                    // (una sola lectura por capa: las manchas de ruido ya rompen la repeticion; la hierba
                    // solo se lee donde puede llegar a verse)
                    float gPre = gm.g + (patches - 0.5) * 0.8;
                    bool grassMay = gm.g > 0.01 && pk < 1.0 && gPre + 0.3 > 0.45;
                    float4 gs = grassMay ? surfaceSampleTiled(guv * 0.9, TEX_GRASS) : float4(0.0);
                    float gk = grassMay ? smoothstep(0.45, 0.6, gPre + (gs.a - groundH) * 0.3) * (1.0 - pk) : 0.0;
                    // humedo: suelo oscuro y mas verde (orillas de canales, estanques, la ciudad baja)
                    float wet2 = gm.b * smoothstep(0.3, 0.6, patches + 0.2);
                    float3 grassC = gs.rgb * lerp(float3(0.95), float3(0.8, 0.92, 0.75), wet2);
                    ground = lerp(ground, grassC, gk);
                    if (pk > 0.0) {
                        // tierra pisada; en las cuestas, piedras al descubierto y carcavas cuesta abajo
                        float3 Nt = normalize(vin.normal);
                        float steep = 1.0 - smoothstep(0.86, 0.97, Nt.y);
                        float4 dp = surfaceSampleTiled(guv * 1.3, TEX_DIRT2);
                        float4 cr = steep > 0.0 || dp.a < 0.5 ? surfaceSampleTiled(guv * 1.6 + 0.37, TEX_CRACKED) : float4(dp.rgb, 0.5);
                        float3 pc = lerp(dp.rgb, cr.rgb, clamp(steep * 0.8 + (cr.a - 0.5) * 0.4, 0.0, 1.0)) * 0.95;
                        float2 dh = normalize(Nt.xz + float2(1e-4));
                        float across = dot(world.xz, float2(-dh.y, dh.x)), down = dot(world.xz, dh);
                        float gully = smoothstep(0.62, 0.8, tnoise2(float2(across * 1.3, down * 0.07)));
                        pc *= 1.0 - 0.35 * gully * steep;
                        // roderas: el perfil cruza 0,55 a ambos lados del eje (solo caminos de mas de 2,5 m)
                        float wide = smoothstep(0.15, 0.2, gm.a);
                        float rut = 1.0 - smoothstep(0.0, 0.07, abs(gm.r - 0.55));
                        pc *= 1.0 - 0.38 * rut * wide * (0.6 + 0.4 * edgeN);
                        ground = lerp(ground, pc, pk);
                        groundH = lerp(groundH, dp.a * 0.6, pk);
                    }
                    ground *= lerp(1.0, 0.72, gm.b * (1.0 - gk) * 0.8);
                }
            }
            if (biome == 6 || biome == 20) rockLayer = TEX_BASALT;
            else if (biome == 13 || biome == 8) rockLayer = TEX_LIMESTONE;
            else if (biome == 12 || biome == 18) rockLayer = TEX_STRATA;
        } else {
            float4 gc = surfaceSample(guv, TEX_GRASS);
            ground = lerp(grassCol, grassCol * gc.rgb / surfaceMean(TEX_GRASS), 0.85);
            float4 sc = surfaceSample(guv, TEX_SAND);
            ground = lerp(ground, sc.rgb, sand);
            groundH = gc.a;
        }
        // roca triplanar con la normal geometrica (taludes y acantilados sin estiramiento)
        float3 Ng = normalize(vin.normal);
        // Solo si la mezcla de abajo puede mostrarla: rk > 0 exige rock + (rc.a - groundH) * 0.6 > 0.42
        // y rc.a <= 1 (en el suelo llano con hierba alta no hay roca que leer: se ahorra la triplanar)
        const bool rockVisible = rock + (0.95 - groundH) * 0.6 > 0.42;
        // roca con variantes (granito, liquen) en manchas; en los cortados la mancha sigue la altura
        float4 rc = rockVisible ? triplanarVaried(world, Ng, rockLayer, rockTile, world.xz * 0.8 + float2(world.y * 0.6, 113.0)) : float4(0.0);
        // paredes casi verticales: estratos claros y roca de vetas (texturas de cortado), estirados a
        // lo largo de la pared y con el tono de la roca del bioma (basalto oscuro, caliza blanca...)
        float wall = 1.0 - smoothstep(0.38, 0.72, Ng.y);
        if (rockVisible && wall > 0.0 && rock > 0.2) {
            float3 cm;
            float4 cf = cliffVaried(world, Ng, float2(14.0, 6.0), world.xz * 0.6 + float2(world.y * 0.4, 57.0), cm);
            float3 tone = clamp(surfaceMean(rockLayer) / max(cm, float3(0.02)), float3(0.3), float3(2.0));
            cf.rgb *= lerp(float3(1.0), tone, 0.55);
            rc = lerp(rc, cf, wall);
        }
        // nieve: sw > 0 exige snow + (sn.a - 0.5) * 0.45 > 0.40 (sn.a <= 1)
        float4 sn = snow > 0.17 ? surfaceSample(world.xz / 8.0, TEX_SNOW) : float4(0.0);
        // transiciones como las texturas de mezcla de la epoca: borde irregular que sigue el relieve
        // de las texturas (la hierba "cuelga" sobre la roca) y una linea de sombra donde se tocan
        float rk = rockVisible ? smoothstep(0.42, 0.58, rock + (rc.a - groundH) * 0.6) : 0.0;
        float sw = smoothstep(0.40, 0.60, snow + (sn.a - 0.5) * 0.45);
        albedo = lerp(lerp(ground, rc.rgb, rk), sn.rgb, sw);
        albedo *= 1.0 - 0.35 * (rk * (1.0 - rk) * 4.0) * (1.0 - sw);
        // mugre a gran escala: suave en el suelo, fuerte en la roca (churretones en los cortados)
        albedo = macroGrime(albedo, world, Ng, lerp(0.45, 1.0, rk) * (1.0 - sw * 0.7));
        // estratos horizontales en las caras de los cortados (bandas claras y oscuras de roca)
        float face = rk * (1.0 - smoothstep(0.35, 0.75, Ng.y)) * (1.0 - sw);
        if (face > 0.0) {
            float a = (world.x + world.z) * 0.02;
            float sb = vnoise3(float3(a, world.y * 0.55, 9.3)) * 0.65 + vnoise3(float3(a * 3.0, world.y * 2.1, 2.7)) * 0.35;
            albedo *= lerp(1.0, 0.80 + 0.35 * sb, face);  // la textura de pared ya trae estratos
        }
    }

    float roughness = grass * 0.92 + rock * 0.7 + snow * 0.4 + sand * 0.95;

    // rios lejanos: fuera de la rejilla de agua de los rios (water.slang, modo 3) el fondo del cauce se
    // tine del color del agua, para que los rios se sigan leyendo desde la montana
    if (hasMap) {
        float2 rc = abs(vin.relPos.xz);
        float far_ = smoothstep(RIVER_WINDOW_HALF * 0.8, RIVER_WINDOW_HALF * 0.96, max(rc.x, rc.y));
        if (far_ > 0.0 && mapIsRiver(world.xz)) {
            float lv = mapWaterLevelSmooth(world.xz);
            float wt = far_ * smoothstep(lv + 0.6, lv - 0.1, mapTerrainHeight(world.xz));
            float3 riverCol = lerp(float3(0.035, 0.08, 0.075), float3(0.04, 0.14, 0.15), smoothstep(120.0, 320.0, lv));
            albedo = lerp(albedo, riverCol, wt);
            roughness = lerp(roughness, 0.12, wt);
        }
    }

    // suelo humedo bajo el nivel del mar
    float wet = saturate((frame.ambientGround.w + 0.5 - world.y) * 0.5);
    albedo *= lerp(1.0, 0.55, wet);
    roughness = lerp(roughness, 0.3, wet);

    // sin HDR: exposicion al escribir en la escena de 8 bits (common.slang: toSceneTarget)
    return toSceneTarget(float4(shadeSurface(albedo, roughness, float3(0.0)), 1.0));
}
#endif
