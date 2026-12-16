#version 450
#extension GL_GOOGLE_include_directive : require
#include "shading.glsl"

// Materiales del terreno: texturas de superficie por bioma (estilo sexta generacion) o, sin
// ellas, materiales procedurales (cero ancho de banda de memoria)
// Fundido entre niveles de detalle con tramado (screen-door): el nodo que entra ocupa los pixeles
// del patron de Bayer por debajo del progreso y el que sale el resto. Complementarios: sin huecos.
// Variante TERRAIN_SOLID (nodos que no estan fundiendose, la gran mayoria): sin 'discard' en el
// shader, la GPU puede hacer la prueba de profundidad ANTES de sombrear (early-Z) y el suelo tapado
// por lomas y edificios no se sombrea. Solo los nodos en fundido usan la variante con tramado.
void lodDither() {
#ifdef TERRAIN_SOLID
    return;
#endif
    float dir = vin.localPos.x, t = vin.localPos.y;
    if (abs(dir) < 0.5) return;
    const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    ivec2 p = ivec2(gl_FragCoord.xy) & 3;
    float d = (bayer[p.y * 4 + p.x] + 0.5) / 16.0;
    if (dir > 0.0 ? d >= t : d < t) discard;
}

void main() {
    loadVaryings();
    lodDither();
    vec3 world = vin.relPos + frame.cameraWorld.xyz;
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
    vec4 m = vin.material;
    float rock = m.r, snow = m.g, sand = m.b, moist = m.a;
    float grass = max(1.0 - rock - snow - sand, 0.0);

    // detalle que se desvanece con la distancia (evita aliasing a lo lejos)
    float fade = saturate(1.0 - vin.viewDepth / 900.0);
    float n1 = mix(0.5, tnoise2(world.xz * 0.35), fade);
    float n2 = tnoise2(world.xz * 0.02);
    float n3 = mix(0.5, tnoise2(world.xz * 1.7 + world.y * 0.5), fade * fade);

    vec3 grassDry = vec3(0.21, 0.22, 0.09), grassLush = vec3(0.06, 0.17, 0.035);
    vec3 grassCol = mix(grassDry, grassLush, saturate(moist * 1.3 - 0.1 + (n2 - 0.5) * 0.4)) * (0.75 + 0.5 * n1);
    vec3 rockCol = mix(vec3(0.24, 0.22, 0.20), vec3(0.42, 0.39, 0.35), n3) * (0.85 + 0.3 * n2);
    vec3 snowCol = vec3(0.90, 0.93, 0.97) * (0.95 + 0.05 * n1);
    vec3 sandCol = vec3(0.74, 0.67, 0.48) * (0.9 + 0.2 * n1);

    vec3 albedo = grassCol * grass + rockCol * rock + snowCol * snow + sandCol * sand;

    // Mapa del mundo: el suelo toma el color pintado del bioma (playas, dunas, flores, azufre...)
    bool hasMap = frame.worldMap2.y > 0.5;
    vec3 mapCol = vec3(0.5);
    int biome = 1;
    if (hasMap) {
        mapCol = textureLod(mapColorTex, mapUV(world.xz), 0.0).rgb;
        biome = mapBiome(world.xz);
        vec3 gm = pow(mapCol, vec3(2.2)) * (0.82 + 0.36 * n1) * (0.9 + 0.2 * n2);
        // roca por bioma: basalto oscuro en volcanes, caliza blanca en el karst
        if (biome == 6 || biome == 20) rockCol = mix(vec3(0.07, 0.06, 0.06), vec3(0.16, 0.13, 0.12), n3);
        else if (biome == 13) rockCol = mix(vec3(0.55, 0.55, 0.50), vec3(0.72, 0.72, 0.66), n3);
        albedo = gm * grass + rockCol * rock + snowCol * snow;
    }

    // ---- Texturas de superficie (estilo sexta generacion) ----
    // Suelo: una textura por bioma, mezclada entre los 4 texeles vecinos del mapa con pesos
    // bilineales + altura de la textura (transiciones irregulares, no cuadriculas). El color del
    // mapa fija el tono a gran escala y la textura aporta el detalle (cociente con su media):
    // a lo lejos el mip mas pequeno vale la media y el suelo converge al color del mapa / SLOD.
    if (texturesOn() && frame.lighting.x != LIGHT_GRAPHIC) {
        const float groundTile = 5.0, rockTile = 9.0;
        vec2 guv = world.xz / groundTile;
        vec3 ground;
        float groundH;
        int rockLayer = TEX_ROCK;
        if (hasMap) {
            // posicion con jitter (rompe la rejilla de 18 m del mapa de biomas)
            vec2 jp = world.xz + (vec2(tnoise2(world.xz * 0.031), tnoise2(world.xz * 0.031 + 17.3)) - 0.5) * 34.0;
            ivec2 sz = textureSize(mapColorTex, 0);
            vec2 tc = mapUV(jp) * vec2(sz) - 0.5;
            ivec2 t0 = ivec2(floor(tc));
            vec2 f = tc - vec2(t0);
            int ids[4];
            float wts[4] = float[4]((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
            for (int i = 0; i < 4; ++i) {
                ivec2 t = clamp(t0 + ivec2(i & 1, i >> 1), ivec2(0), sz - 1);
                ids[i] = int(texelFetch(mapColorTex, t, 0).a * 255.0 + 0.5);
            }
            // fusiona biomas repetidos (lo normal: 1 sola muestra de textura)
            for (int i = 1; i < 4; ++i)
                for (int j = 0; j < i; ++j)
                    if (ids[j] == ids[i] && wts[i] > 0.0) { wts[j] += wts[i]; wts[i] = 0.0; }
            vec4 smp[4];
            vec3 own[4];
            float best = 0.0;
            for (int i = 0; i < 4; ++i) {
                smp[i] = vec4(0.0);
                own[i] = vec3(0.0);
                if (wts[i] <= 0.0) continue;
                int layer = biomeGroundLayer(ids[i]);
                vec3 mean;
                vec4 c = surfaceVaried(guv, world.xz, layer, mean);  // manchas de variantes por el mundo
                // La variante aporta su dibujo (detalle relativo a su media), algo de brillo (+-20 %)
                // y un 30 % de su tono, sobre la media de la capa base: manchas que se leen sin
                // romper la paleta del bioma (el musgo no vuelve fosforito el suelo del bosque)
                {
                    const vec3 L = vec3(0.2126, 0.7152, 0.0722);
                    vec3 mb = max(surfaceMean(layer), vec3(0.02));
                    mean = max(mean, vec3(0.02));
                    float lv = dot(mean, L), lb = dot(mb, L);
                    vec3 hue = clamp(mix(vec3(1.0), (mean / lv) / (mb / lb), 0.3), vec3(0.8), vec3(1.25));
                    c.rgb = mb * (c.rgb / mean) * clamp(lv / lb, 0.8, 1.2) * hue;
                    mean = mb;
                }
                // detalle suavizado (cociente con la media) + color propio de la textura
                smp[i] = vec4(mix(vec3(1.0), c.rgb / mean, 0.9), c.a);
                own[i] = c.rgb;
                wts[i] = wts[i] + c.a * 0.45;
                best = max(best, wts[i]);
            }
            vec3 acc = vec3(0.0), accOwn = vec3(0.0);
            float wsum = 0.0, hsum = 0.0;
            for (int i = 0; i < 4; ++i) {
                float w = max(wts[i] - (best - 0.22), 0.0);
                acc += smp[i].rgb * w;
                accOwn += own[i] * w;
                hsum += smp[i].a * w;
                wsum += w;
            }
            vec3 detail = clamp(acc / max(wsum, 1e-4), vec3(0.0), vec3(2.6));
            groundH = hsum / max(wsum, 1e-4);
            vec3 base = pow(mapCol, vec3(2.2)) * (0.9 + 0.2 * n2);
            // 60 % tono del mapa (bioma, flores, azufre) con detalle + 40 % color propio de la
            // textura igualado en luminancia: suelo "fotografico" y menos saturado, como en la epoca
            vec3 ownC = accOwn / max(wsum, 1e-4);
            float lb = dot(base, vec3(0.2126, 0.7152, 0.0722));
            float lm = max(dot(textureLod(surfaceTex, vec3(0.5, 0.5, float(biomeGroundLayer(biome))), 16.0).rgb, vec3(0.2126, 0.7152, 0.0722)), 1e-3);
            // Las texturas del terreno llevan su paleta pintada (docs/guia_texturas.md): mandan en
            // el tono (70 %) y el mapa aporta el brillo a gran escala (acotado) y un 30 % de matiz
            ground = mix(base * detail, ownC * clamp(lb / lm, 0.7, 1.35), 0.7);
            // orilla del mar: arena (coralina en el sur subtropical)
            float sea = 1.0 - smoothstep(1.2, 4.0, world.y);
            if (sea > 0.0 && biome != 9 && biome != 14) {
                int sl = (biome == 8) ? TEX_CORAL : TEX_SAND;
                vec4 sc = surfaceSample(guv * 0.8, sl);
                float k = smoothstep(0.35, 0.65, sea + (sc.a - groundH) * 0.4);
                ground = mix(ground, sc.rgb * (biome == 8 ? 1.0 : 0.95), k);
            }
            // Mascara de suelo del paraje (Edo, game/EdoCity.cpp): hierba en manchas sobre la tierra de la
            // ciudad (meseta, taludes, orillas), caminos pisados con el borde roto, roderas y carcavas en las
            // cuestas, y suelo humedo junto al agua. Un solo texel por pixel (2 m, filtrado bilineal).
            if (frame.groundMask.z > 0.0) {
                vec2 muv = (world.xz - frame.groundMask.xy) * frame.groundMask.zw;
                if (muv.x > 0.0 && muv.y > 0.0 && muv.x < 1.0 && muv.y < 1.0) {
                    vec4 gm = textureLod(groundMaskTex, muv, 0.0);
                    // camino: el perfil (0 borde, 1 eje) contra ruido da un borde mordido por la hierba
                    float edgeN = tnoise2(world.xz * 0.55) * 0.6 + tnoise2(world.xz * 1.9 + 3.1) * 0.4;
                    float pk = smoothstep(0.06, 0.2, gm.r + (edgeN - 0.5) * 0.3);
                    // hierba en manchas de 5-30 m; nunca sobre el camino
                    float patches = tnoise2(world.xz * 0.045 + 11.0) * 0.55 + tnoise2(world.xz * 0.19 + 7.1) * 0.3 + edgeN * 0.15;
                    // (una sola lectura por capa: las manchas de ruido ya rompen la repeticion; la hierba
                    // solo se lee donde puede llegar a verse)
                    float gPre = gm.g + (patches - 0.5) * 0.8;
                    bool grassMay = gm.g > 0.01 && pk < 1.0 && gPre + 0.3 > 0.45;
                    vec4 gs = grassMay ? surfaceSampleTiled(guv * 0.9, TEX_GRASS) : vec4(0.0);
                    float gk = grassMay ? smoothstep(0.45, 0.6, gPre + (gs.a - groundH) * 0.3) * (1.0 - pk) : 0.0;
                    // humedo: suelo oscuro y mas verde (orillas de canales, estanques, la ciudad baja)
                    float wet2 = gm.b * smoothstep(0.3, 0.6, patches + 0.2);
                    vec3 grassC = gs.rgb * mix(vec3(0.95), vec3(0.8, 0.92, 0.75), wet2);
                    ground = mix(ground, grassC, gk);
                    if (pk > 0.0) {
                        // tierra pisada; en las cuestas, piedras al descubierto y carcavas cuesta abajo
                        vec3 Nt = normalize(vin.normal);
                        float steep = 1.0 - smoothstep(0.86, 0.97, Nt.y);
                        vec4 dp = surfaceSampleTiled(guv * 1.3, TEX_DIRT2);
                        vec4 cr = steep > 0.0 || dp.a < 0.5 ? surfaceSampleTiled(guv * 1.6 + 0.37, TEX_CRACKED) : vec4(dp.rgb, 0.5);
                        vec3 pc = mix(dp.rgb, cr.rgb, clamp(steep * 0.8 + (cr.a - 0.5) * 0.4, 0.0, 1.0)) * 0.95;
                        vec2 dh = normalize(Nt.xz + vec2(1e-4));
                        float across = dot(world.xz, vec2(-dh.y, dh.x)), down = dot(world.xz, dh);
                        float gully = smoothstep(0.62, 0.8, tnoise2(vec2(across * 1.3, down * 0.07)));
                        pc *= 1.0 - 0.35 * gully * steep;
                        // roderas: el perfil cruza 0,55 a ambos lados del eje (solo caminos de mas de 2,5 m)
                        float wide = smoothstep(0.15, 0.2, gm.a);
                        float rut = 1.0 - smoothstep(0.0, 0.07, abs(gm.r - 0.55));
                        pc *= 1.0 - 0.38 * rut * wide * (0.6 + 0.4 * edgeN);
                        ground = mix(ground, pc, pk);
                        groundH = mix(groundH, dp.a * 0.6, pk);
                    }
                    ground *= mix(1.0, 0.72, gm.b * (1.0 - gk) * 0.8);
                }
            }
            if (biome == 6 || biome == 20) rockLayer = TEX_BASALT;
            else if (biome == 13 || biome == 8) rockLayer = TEX_LIMESTONE;
            else if (biome == 12 || biome == 18) rockLayer = TEX_STRATA;
        } else {
            vec4 gc = surfaceSample(guv, TEX_GRASS);
            ground = mix(grassCol, grassCol * gc.rgb / surfaceMean(TEX_GRASS), 0.85);
            vec4 sc = surfaceSample(guv, TEX_SAND);
            ground = mix(ground, sc.rgb, sand);
            groundH = gc.a;
        }
        // roca triplanar con la normal geometrica (taludes y acantilados sin estiramiento)
        vec3 Ng = normalize(vin.normal);
        // Solo si la mezcla de abajo puede mostrarla: rk > 0 exige rock + (rc.a - groundH) * 0.6 > 0.42
        // y rc.a <= 1 (en el suelo llano con hierba alta no hay roca que leer: se ahorra la triplanar)
        const bool rockVisible = rock + (0.95 - groundH) * 0.6 > 0.42;
        // roca con variantes (granito, liquen) en manchas; en los cortados la mancha sigue la altura
        vec4 rc = rockVisible ? triplanarVaried(world, Ng, rockLayer, rockTile, world.xz * 0.8 + vec2(world.y * 0.6, 113.0)) : vec4(0.0);
        // paredes casi verticales: estratos claros y roca de vetas (texturas de cortado), estirados a
        // lo largo de la pared y con el tono de la roca del bioma (basalto oscuro, caliza blanca...)
        float wall = 1.0 - smoothstep(0.38, 0.72, Ng.y);
        if (rockVisible && wall > 0.0 && rock > 0.2) {
            vec3 cm;
            vec4 cf = cliffVaried(world, Ng, vec2(14.0, 6.0), world.xz * 0.6 + vec2(world.y * 0.4, 57.0), cm);
            vec3 tone = clamp(surfaceMean(rockLayer) / max(cm, vec3(0.02)), vec3(0.3), vec3(2.0));
            cf.rgb *= mix(vec3(1.0), tone, 0.55);
            rc = mix(rc, cf, wall);
        }
        // nieve: sw > 0 exige snow + (sn.a - 0.5) * 0.45 > 0.40 (sn.a <= 1)
        vec4 sn = snow > 0.17 ? surfaceSample(world.xz / 8.0, TEX_SNOW) : vec4(0.0);
        // transiciones como las texturas de mezcla de la epoca: borde irregular que sigue el relieve
        // de las texturas (la hierba "cuelga" sobre la roca) y una linea de sombra donde se tocan
        float rk = rockVisible ? smoothstep(0.42, 0.58, rock + (rc.a - groundH) * 0.6) : 0.0;
        float sw = smoothstep(0.40, 0.60, snow + (sn.a - 0.5) * 0.45);
        albedo = mix(mix(ground, rc.rgb, rk), sn.rgb, sw);
        albedo *= 1.0 - 0.35 * (rk * (1.0 - rk) * 4.0) * (1.0 - sw);
        // mugre a gran escala: suave en el suelo, fuerte en la roca (churretones en los cortados)
        albedo = macroGrime(albedo, world, Ng, mix(0.45, 1.0, rk) * (1.0 - sw * 0.7));
        // estratos horizontales en las caras de los cortados (bandas claras y oscuras de roca)
        float face = rk * (1.0 - smoothstep(0.35, 0.75, Ng.y)) * (1.0 - sw);
        if (face > 0.0) {
            float a = (world.x + world.z) * 0.02;
            float sb = vnoise3(vec3(a, world.y * 0.55, 9.3)) * 0.65 + vnoise3(vec3(a * 3.0, world.y * 2.1, 2.7)) * 0.35;
            albedo *= mix(1.0, 0.80 + 0.35 * sb, face);  // la textura de pared ya trae estratos
        }
    }

    if (frame.lighting.x == LIGHT_GRAPHIC) {
        // Fondo pintado: manchas grandes de color plano (bordes limpios) en vez de ruido
        // continuo, roca lavanda, arena calida y un salpicado de spray fino encima.
        float big = tnoise2(world.xz * 0.012) * 0.65 + tnoise2(world.xz * 0.045) * 0.35;
        float aa = 0.012;
        float p1 = smoothstep(0.42 - aa, 0.42 + aa, big), p2 = smoothstep(0.60 - aa, 0.60 + aa, big);
        vec3 moss = vec3(0.50, 0.68, 0.38), yellow = vec3(0.70, 0.74, 0.40), teal = vec3(0.34, 0.56, 0.44);
        vec3 g = mix(mix(teal, moss, p1), yellow, p2);
        g = mix(g, teal, smoothstep(0.6, 0.85, moist) * 0.4);  // zonas humedas mas frias
        vec3 r = mix(vec3(0.47, 0.43, 0.55), vec3(0.62, 0.57, 0.66), step(0.5, tnoise2(world.xz * 0.08 + world.y * 0.05)));
        vec3 sd = vec3(0.90, 0.80, 0.62), sn = vec3(0.96, 0.95, 0.99);
        // fronteras de material tambien limpias (cortes, no degradados)
        float rk = smoothstep(0.45, 0.55, rock), sw = smoothstep(0.45, 0.55, snow), sa = smoothstep(0.4, 0.5, sand);
        if (hasMap) {
            // el color del bioma manda; las manchas planas solo lo modulan
            g = mapCol * mix(0.9, 1.1, p1) * mix(1.0, 1.06, p2);
            if (biome == 6 || biome == 20) r = mix(vec3(0.24, 0.20, 0.26), vec3(0.34, 0.29, 0.36), step(0.5, n3));
            else if (biome == 13) r = vec3(0.86, 0.84, 0.80);
        }
        vec3 c = mix(mix(mix(g, sd, sa), r, rk), sn, sw);
        // spray: motas claras y oscuras que se desvanecen con la distancia
        float near = saturate(1.0 - vin.viewDepth / 70.0);
        // dos capas finas con densidades no multiplos (sin rejilla visible) y cobertura baja que
        // varia en manchas: unas zonas salpicadas y otras limpias, como un spray a mano
        float splat = tnoise2(world.xz * 0.15);
        float lightDots = sprayDots(world + vec3(0.37, 0.0, 0.11), vec3(0, 1, 0), 0.06 * smoothstep(0.35, 0.7, splat), 23.0);
        float darkDots = sprayDots(world, vec3(0, 1, 0), 0.07 * smoothstep(0.45, 0.8, 1.0 - splat) + 0.02, 17.0);
        c *= 1.0 + near * (lightDots * 0.18 - darkDots * 0.22);
        albedo = pow(c, vec3(2.2));
    }
    float roughness = grass * 0.92 + rock * 0.7 + snow * 0.4 + sand * 0.95;

    // rios lejanos: fuera de la rejilla de agua de los rios (water.vert, modo 3) el fondo del cauce se
    // tine del color del agua, para que los rios se sigan leyendo desde la montana
    if (hasMap) {
        vec2 rc = abs(vin.relPos.xz);
        float far_ = smoothstep(RIVER_WINDOW_HALF * 0.8, RIVER_WINDOW_HALF * 0.96, max(rc.x, rc.y));
        if (far_ > 0.0 && mapIsRiver(world.xz)) {
            float lv = mapWaterLevelSmooth(world.xz);
            float wt = far_ * smoothstep(lv + 0.6, lv - 0.1, mapTerrainHeight(world.xz));
            vec3 riverCol = mix(vec3(0.035, 0.08, 0.075), vec3(0.04, 0.14, 0.15), smoothstep(120.0, 320.0, lv));
            albedo = mix(albedo, riverCol, wt);
            roughness = mix(roughness, 0.12, wt);
        }
    }

    // suelo humedo bajo el nivel del mar
    float wet = saturate((frame.ambientGround.w + 0.5 - world.y) * 0.5);
    albedo *= mix(1.0, 0.55, wet);
    roughness = mix(roughness, 0.3, wet);

    outColor = vec4(shadeSurface(albedo, roughness, vec3(0.0)), 1.0);
}
