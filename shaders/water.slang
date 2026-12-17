#include "sky_common.slang"
#include "water_sim.slang"

// Agua del estanque del molino de ICO (PS2, 2001; src/pool.c), con el oleaje de Box3D (engine/physics/WaterSim.h).
//  modo 0 (mar): malla polar centrada en la camara, anillos cada vez mas separados con la distancia
//  modo 1 (lago): rejilla regular sobre la caja del lago, a su propio nivel
//  modo 2 (agua de paraje): como un lago, sin recorte del mapa
//  modo 3 (rios): rejilla cuadrada centrada en la camara; cada vertice toma el nivel del agua del mapa
//                (bilineal: el agua baja con el rio). Solo se ve en los texeles marcados como rio
//                (fragmentMain) y donde el cauce esta por debajo del nivel; las orillas la tapan.
//  modo 4 (cerca del jugador): una celda por columna de agua de Box3D, con su altura. Tapa a los demas modos.
struct WaterPush {
    float4 params;  // x = radio (mar) o celdas por lado (lago), y = modo, z = nivel del agua, w = anillos
    float4 box;     // lago: x,z minimo, x,z maximo (mundo)
    float4 misc;    // x = segmentos angulares, z = profundidad (modo 2)
    float4 tint;    // modo 2 (agua de paraje): color en lo somero
};
[[vk::push_constant]] ConstantBuffer<WaterPush> pc;

struct WaterVaryings {
    [[vk::location(0)]] float3 rel;
    [[vk::location(1)]] float viewDepth;
    [[vk::location(2)]] float4 info;  // x = profundidad, y = fundido del borde, z = nivel, w = modo
    [[vk::location(3)]] float3 tint;
};
struct WaterVSOut {
    float4 position : SV_Position;
    WaterVaryings v;
};

[shader("vertex")]
WaterVSOut vertexMain(uint vertexId : SV_VulkanVertexID) {
    WaterVSOut out_;
    int mode = int(pc.params.y + 0.5);
    float level = pc.params.z;
    float2 xz;
    float lift = 0.0, colDepth = 0.0;
    int quad = vertexId / 6, corner = vertexId % 6;
    const int2 offs[6] = {int2(0, 0), int2(0, 1), int2(1, 0), int2(1, 0), int2(0, 1), int2(1, 1)};
    int2 o = offs[corner];
    if (mode == 0) {
        int segs = int(pc.misc.x), rings = int(pc.params.w);
        int ring = quad / segs + o.y, seg = quad % segs + o.x;
        // radio: progresion potencial (anillos finos cerca, gruesos lejos)
        float u = float(ring) / float(rings);
        float r = pc.params.x * pow(u, 2.6);
        float a = 2.0 * PI * float(seg) / float(segs);
        // centro ajustado a una rejilla: la malla no "nada" al moverse la camara
        float snap = 4.0;
        float2 center = floor(frame.cameraWorld.xz / snap + 0.5) * snap;
        xz = center + float2(cos(a), sin(a)) * r;
    } else if (mode == 3) {
        int cells = int(pc.params.x);
        float spacing = pc.box.x;
        float2 center = floor(frame.cameraWorld.xz / spacing + 0.5) * spacing;
        int2 c = int2(quad % cells, quad / cells) + o;
        xz = center + (float2(c) - float(cells) * 0.5) * spacing;
        level = mapWaterLevelSmooth(xz);
    } else if (mode == 4) {
        int2 cell = int2(waterSim[0].xy) + int2(quad % (WS_N - 1), quad / (WS_N - 1));
        float lv;
        if (!wsCellCovered(cell, 0, lv)) {  // celda sin agua: triangulo degenerado
            out_ = (WaterVSOut)0;
            return out_;
        }
        float3 col = wsNearColumn(cell + o);
        xz = float2(cell + o) * WS_CELL;
        level = col.y;
        lift = col.x;
        colDepth = col.z;
    } else {
        int cells = int(pc.params.x);
        int2 c = int2(quad % cells, quad / cells) + o;
        xz = lerp(pc.box.xy, pc.box.zw, float2(c) / float(cells));
    }

    float2 rel2 = xz - frame.cameraWorld.xz;
    float ground = frame.worldMap2.y > 0.5 ? mapTerrainHeight(xz) : level - 50.0;
    float depth = mode == 2 ? pc.misc.z : mode == 3 ? 2.5 : mode == 4 ? colDepth : level - ground;
    if (mode == 0 || (mode == 4 && abs(level - frame.ambientGround.w) < 0.02)) lift += wsSwell(xz).z;  // mar de fondo

    float3 rel = float3(rel2.x, level + lift - frame.cameraWorld.y, rel2.y);
    out_.v.rel = rel;
    out_.v.viewDepth = -(mul(float4(rel, 1.0), frame.view)).z;
    out_.v.info = float4(depth, 1.0, level, float(mode));
    if (mode == 3) {  // y = fundido en el borde de la rejilla (ahi sigue el tinte lejano del terreno)
        float half_ = float(int(pc.params.x)) * 0.5 * pc.box.x;
        float r = max(abs(rel2.x), abs(rel2.y));
        out_.v.info.y = 1.0 - smoothstep(half_ * 0.8, half_ * 0.96, r);
    }
    out_.v.tint = pc.tint.rgb;
    if (mode == 3) {  // corriente: hacia donde baja el nivel, mas rapida cuanto mas pendiente
        float e = 9.0;
        float2 g = float2(mapWaterLevelSmooth(xz + float2(e, 0.0)) - mapWaterLevelSmooth(xz - float2(e, 0.0)),
                      mapWaterLevelSmooth(xz + float2(0.0, e)) - mapWaterLevelSmooth(xz - float2(0.0, e))) / (2.0 * e);
        float sl = length(g);
        // en los bordes de la franja el nivel bilineal se hunde: ahi no hay corriente que valga
        float2 dir = sl > 1e-4 && sl < 0.5 ? -g / sl : float2(0.0);
        out_.v.tint = float3(dir, clamp(sl, 0.0, 0.25));
    }
    out_.position = mul(float4(rel, 1.0), frame.viewProj);
    return out_;
}


// --- El agua de ICO ----------------------------------------------------------------------------------------
// ICO pinta el estanque con dos pasadas de la misma malla de 25 x 28 vertices (celdas de 50 unidades = 0,5 m):
//   1. el framebuffer ya dibujado (el fondo del estanque) copiado a una textura a media resolucion, movido en cada
//      vertice y multiplicado por el tinte 0x60 0x68 0x78 (sobre 0x80)
//   2. la escena reflejada (modelos copiados boca abajo bajo el agua) en otra textura a media resolucion, sumada
//      por 0x40/0x80 = 0,5
// Las coordenadas de textura se calculan por vertice y se interpolan en recta dentro de cada triangulo: de ahi
// que las piedras reflejadas se quiebren en zigzag en vez de ondularse. Aqui se hace la misma cuenta en las tres
// esquinas del triangulo en el que cae el pixel, asi vale igual para la malla cercana y para el agua lejana.
// La mezcla va en el espacio de la pantalla (gamma), como en el GS.
[[vk::binding(14, 0)]] Sampler2D reflectTex;  // escena reflejada, ya con la exposicion, a 0,8 de zoom (ICO: 204 de 255)
[[vk::binding(16, 0)]] Sampler2D refractTex;  // escena sin el agua, a media resolucion
[[vk::binding(17, 0)]] Sampler2D refractDepth; // su profundidad

// los tintes (en ICO, 0x60 0x68 0x78 y 0x40 sobre 0x80) los da el timecyc: frame.waterTint y frame.waterReflect
#define ICO_REFLECT_ZOOM 0.8

float3 toScreen(float3 c) { return pow(saturate(c), float3(1.0 / 2.2)); }

// Desvio de las dos texturas en una esquina de la rejilla. p = esquina relativa a la camara
void icoCorner(int2 c, float3 p, float2 slope, inout float2 refr, inout float2 refl, inout float2 nrm, float weight) {
    float h = wsCorner(c);
    float4 clip = mul(float4(p, 1.0), frame.viewProj);
    float w = max(clip.w, 0.35);
    // pasada 1: UV = posicion en pantalla + (h * 30) / profundidad, igual en u y en v
    refr += weight * (h * WS_HSCALE / w);
    // pasada 2: el rayo reflejado en la normal (0,1 h, 1, 0,1 h), vuelto a poner boca abajo, se proyecta una unidad
    // (1 cm) mas alla de la superficie y la diferencia en pantalla se multiplica por 1000
    float3 n = float3(h * 0.1 - slope.x, 1.0, h * 0.1 - slope.y);
    float3 d = normalize(p);
    float3 r = d - 2.0 * dot(d, n) * n;
    r.y = -r.y;
    float4 dc = mul(float4(r * 0.01, 0.0), frame.viewProj);
    float2 shift = 1000.0 * (dc.xy - clip.xy / w * dc.w) / max(w + dc.w, 0.3);
    // con la superficie plana r = d: el punto se aleja por el mismo pixel y no hay desvio
    refl += weight * shift;
    nrm += weight * n.xz;
}

// El sol reflejado en el agua. Su forma es la del sol: en agua lisa (con el mar de fondo) la imagen del sol y de un
// circulo del cielo alrededor de el es redonda, como en un espejo, y ese circulo es el contorno del reflejo. Las
// ondas solo desvian el rayo reflejado dentro de el, igual en todas direcciones, y deciden que trozos dan en el sol:
// el dibujo de dentro, no la forma. Ese dibujo sale de las normales del agua: cada esquina de la rejilla de 0,5 m
// (Box3D cerca, temblor de ICO fuera) toma la pendiente de sus vecinas y se interpola en suave en un punto que un
// ruido arrastra (sin filas ni rombos). De lejos se lee a mas escala (ver la llamada) y sigue hecho de trozos hasta
// el horizonte. Devuelve luz lineal de la escena sin exposicion, que pasa de blanco y alimenta el destello (bloom).
// No hay sol donde no llega (sombra horneada, personajes).
#define GLINT_SPREAD 3.5     // rad que desvia el rayo reflejado cada unidad de pendiente de la rejilla (el dibujo)
#define GLINT_RADIUS 0.2     // rad: alcance de las ondas alrededor del sol, el radio del circulo del reflejo
#define GLINT_MIN_PX 4.0     // pixeles que mide como poco una celda de la rejilla en el dibujo del sol

// pendiente (m/m) de la superficie en una esquina de la rejilla, de sus cuatro vecinas
float2 wsSlope(int2 c) {
    float hx = wsCorner(c + int2(1, 0)) - wsCorner(c - int2(1, 0));
    float hz = wsCorner(c + int2(0, 1)) - wsCorner(c - int2(0, 1));
    return float2(hx, hz) * (WS_HSCALE / (2.0 * WS_CELL));
}
// Las mismas pendientes de las esquinas, pero leidas sin la forma de la rejilla: interpolacion suave entre las cuatro
// esquinas de la celda (no plana por triangulo, que dibujaba rombos) en un punto que un ruido de dos escalas arrastra
// hasta ~1 m y que fluye con el tiempo. La rejilla se dobla y se estira: los trozos de sol salen alargados, curvos y
// de tamanos distintos, sin filas. Las alturas y la normal del agua (malla y reflejo) no cambian; solo donde se lee
// la pendiente para el sol.
float2 glintGridSlope0(float2 xz) {
    float t = frame.cameraWorld.w;
    float2 w1 = float2(tnoise2(xz * 0.31 + float2(t * 0.07, 3.1)), tnoise2(xz * 0.31 + float2(17.3, -t * 0.06))) - 0.5;
    float2 q = xz + w1 * 2.2;
    float2 w2 = float2(tnoise2(q * 1.05 + float2(41.7, t * 0.15)), tnoise2(q * 1.05 + float2(-t * 0.13, 9.2))) - 0.5;
    float2 g = (q + w2 * 0.75) / WS_CELL;
    int2 c = int2(floor(g));
    float2 f = g - float2(c);
    f = f * f * (3.0 - 2.0 * f);
    float2 a = wsSlope(c), b = wsSlope(c + int2(1, 0)), d = wsSlope(c + int2(0, 1)), e = wsSlope(c + int2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(d, e, f.x), f.y);
}
// Igual en todas direcciones: el temblor y las ondas se inclinan mas hacia un lado que hacia otro, y como el rayo
// reflejado se mueve en el marco de la vista (que gira por la pantalla mirando desde arriba), esa forma alargada
// giraba con el y curvaba el reflejo. Sumando el mismo dibujo girado 90 grados la inclinacion queda igual hacia
// todos lados y el contorno del sol sale redondo.
float2 glintGridSlope(float2 xz) {
    float2 a = glintGridSlope0(xz);
    float2 b = glintGridSlope0(float2(xz.y, -xz.x) + float2(53.1, 17.7));
    return (a + float2(-b.y, b.x)) * 0.7071;
}

float3 sunReflection(float3 rel, float2 wave, float2 swell, float shadow) {
    float3 L = normalize(frame.sunDir.xyz);
    float up = smoothstep(-0.01, 0.05, L.y) * shadow;
    if (up <= 0.0) return float3(0.0);
    float3 V = normalize(-rel);
    // donde cae el reflejo en agua lisa (con el mar de fondo): como en un espejo, la imagen del sol y de un circulo
    // del cielo alrededor de el es redonda. 'off' = cuanto se desvia (rad) el rayo reflejado del sol, en el plano
    // tangente al sol (horizontal / vertical del cielo)
    float3 R0 = reflect(-V, normalize(float3(-swell.x, 1.0, -swell.y)));
    if (dot(R0, L) <= 0.0) return float3(0.0);
    float3 t1 = normalize(cross(float3(0.0, 1.0, 0.0), L) + float3(1e-5, 0.0, 0.0)), t2 = cross(L, t1);
    float2 off = float2(dot(R0, t1), dot(R0, t2));
    float d0 = length(off);
    // las ondas solo mueven el rayo dentro de ese circulo, igual en todas direcciones (sin estirar el sol hacia la
    // camara ni a lo ancho): deciden que trozos de dentro dan en el sol, es decir, el dibujo, no la forma
    float2 along = normalize(rel.xz + float2(1e-5, 0.0)), side = float2(-along.y, along.x);
    float2 dv = float2(dot(wave, side), dot(wave, along)) * GLINT_SPREAD;
    float a = length(off + dv);
    // disco del cielo: radio 0,0148 rad x tamano, + la rugosidad de cada faceta (0,04 rad)
    float r = 0.0148 * max(frame.sunDir.w, 0.05);
    float w2 = r * r * 0.35 + 0.0016;
    float core = exp(-a * a / (2.0 * w2)) * min(1.0, r * r * 0.35 / w2 * 5.0);
    // borde redondo y limpio: mas alla del alcance de las ondas no hay trozos sueltos
    float rad = GLINT_RADIUS + r;
    core *= 1.0 - smoothstep(rad * 0.7, rad, d0);
    // resplandor: la luz que se escapa alrededor, redondo tambien
    float halo = exp(-d0 * d0 / (2.0 * rad * rad * 0.36)) * 0.006;
    float3 F = pow(frame.waterReflect.rgb, float3(2.2)) * 2.0;  // lo que refleja el agua (timecyc)
    float clouds = 1.0 - 0.8 * saturate(frame.fogParams.w);
    return frame.sunColor.rgb * 40.0 * F * (core + halo) * up * clouds;
}

[shader("fragment")]
float4 fragmentMain(WaterVaryings i, float4 fragPos : SV_Position) : SV_Target0 {
    float3 world = i.rel + frame.cameraWorld.xyz;
    int mode = int(i.info.w + 0.5);
    float level = i.info.z;
    bool hasMap = frame.worldMap2.y > 0.5;
    float2 g = world.xz / WS_CELL;
    int2 cell = int2(floor(g));

    if (mode != 4) {
        // cerca del jugador el agua la dibuja la malla de columnas (modo 4)
        float covered;
        // (dos celdas de solape para que el borde ondulado no abra rendijas; el estilo grafico no la usa)
        if (wsCellCovered(cell, 2, covered) && abs(covered - level) < 0.6) discard;
        // recorte con el mapa: el mar no se dibuja sobre los lagos y cada lago solo en su cuenca
        if (hasMap && mode != 2) {
            float wl = frame.worldMap.w + mapHeightTex.SampleLevel(mapUV(world.xz), 0.0).g * frame.worldMap2.x;
            if (mode == 0 && wl > 0.5) discard;
            if (mode == 1 && wl < level - 0.5 * (level + 1000.0)) discard;
            // rios: solo en la franja de su cauce; los lagos no se dibujan sobre el cauce que sale de ellos
            // el borde lo marca el relieve horneado (bilineal, suave): el cauce del mapa queda bajo el nivel y
            // la vega por encima. Asi no depende del detalle de la malla del terreno, que de lejos es gruesa.
            if (mode == 3 && (!mapIsRiver(world.xz) || mapTerrainHeight(world.xz) > level + 0.25)) discard;
            if (mode == 1 && mapIsRiver(world.xz)) discard;
        }
    }

    // profundidad (con el relieve del mapa); en el mar abierto, sin mapa, siempre hondo
    float depth = mode >= 2 ? i.info.x : max(level - (hasMap ? mapTerrainHeight(world.xz) : level - 50.0), 0.0);
    // puerto y canales: fondos excavados que el mapa no conoce
    if (mode == 0 && all(world.xz > frame.calmWater.xy) && all(world.xz < frame.calmWater.zw)) depth = max(depth, 3.0);


    // las tres esquinas del triangulo (diagonal (1,0)-(0,1), como la malla) y sus pesos
    float2 f = g - float2(cell);
    bool upper = f.x + f.y > 1.0;
    int2 c0 = cell + (upper ? int2(1, 1) : int2(0, 0));
    float2 q = upper ? 1.0 - f : f;
    float2 dir = upper ? float2(-WS_CELL) : float2(WS_CELL);
    float3 p0 = float3(i.rel.x - dir.x * q.x, i.rel.y, i.rel.z - dir.y * q.y);
    int step_ = upper ? -1 : 1;
    bool sea = abs(level - frame.ambientGround.w) < 0.02;
    float2 slope = sea ? wsSwell(world.xz).xy : float2(0.0);
    float2 dRefr = float2(0.0), dRefl = float2(0.0), nrm = float2(0.0);
    icoCorner(c0, p0, slope, dRefr, dRefl, nrm, 1.0 - q.x - q.y);
    icoCorner(c0 + int2(step_, 0), p0 + float3(dir.x, 0.0, 0.0), slope, dRefr, dRefl, nrm, q.x);
    icoCorner(c0 + int2(0, step_), p0 + float3(0.0, 0.0, dir.y), slope, dRefr, dRefl, nrm, q.y);

    float2 suv = fragPos.xy * frame.screen.zw;
    float2 ndc = float2(suv.x * 2.0 - 1.0, 1.0 - suv.y * 2.0);

    // la superficie vista desde abajo (camara bajo el agua). Lo de arriba solo se ve por la ventana de Snell, un cono
    // de ~48,6 grados alrededor de la vertical: la copia de la escena sin agua, movida por las ondas igual que el fondo
    // visto desde arriba (y ya cerrada con el agua que hay hasta la superficie: applyUnderwater). Fuera del cono la
    // superficie es un espejo del agua (reflexion total): el color del agua, un poco mas claro con la luz que baja,
    // con un borde brillante en el filo de la ventana
    if (frame.underwater.x > 0.5 && i.rel.y > 0.0) {
        float3 V = normalize(i.rel);
        // las ondas del agua (el mismo dibujo que rompe el sol reflejado): rizan el filo de la ventana y el brillo
        float2 wv = glintGridSlope(world.xz) * 4.5;
        float3 n = normalize(float3(nrm.x * 2.0 - wv.x, 1.0, nrm.y * 2.0 - wv.y));
        float cw = dot(V, n);
        float win = smoothstep(0.6, 0.7, cw);
        float2 auv = clamp(suv - dRefr * 1.5 - wv * 0.03, float2(0.001), float2(0.999));
        float3 above = refractTex.SampleLevel(auv, 0.0).rgb;
        float ex = max(sceneExposure(), 1e-4);
        // reflexion total: la superficie es un espejo de lo que hay bajo el agua (el fondo, lo sumergido). Se lee de la
        // copia de la escena en la direccion reflejada (la camara esta cerca del espejo: basta la direccion) y se
        // cierra con el agua del tramo de mas, hasta la superficie; fuera de la imagen, el color del agua
        float3 R = reflect(V, n);
        float3 fogR = underwaterColor(R) * ex;
        float3 tir = fogR;
        float4 rc = mul(float4(R, 0.0), frame.viewProj);
        if (rc.w > 1e-4) {
            float2 ruv = rc.xy / rc.w * 0.5 + 0.5;
            float edge = smoothstep(0.0, 0.06, min(min(ruv.x, ruv.y), min(1.0 - ruv.x, 1.0 - ruv.y)));
            float3 mir = refractTex.SampleLevel(clamp(ruv, float2(0.001), float2(0.999)), 0.0).rgb;
            tir = lerp(fogR, mir, edge);
        }
        tir = lerp(tir, fogR, 1.0 - exp(-length(i.rel) * frame.underwater.z));
        float rim = smoothstep(0.5, 0.64, cw) * (1.0 - win);
        float3 outc = lerp(tir, above * (1.0 + dot(wv, float2(0.8, 0.6)) * 1.5), win) + rim * underwaterColor(float3(0.0, 1.0, 0.0)) * ex * 0.6;
        float a = i.info.y;
        return float4(outc * a, a);
    }

    // pasada 1: el fondo. En ICO es una poza pintada casi negra; aqui el fondo del mapa se oscurece con la hondura
    float2 buv = clamp(suv + dRefr, float2(0.001), float2(0.999));
    float3 bottom = toScreen(refractTex.SampleLevel(buv, 0.0).rgb);
    // hondura de lo que se ve en ese punto (el fondo, o un cuerpo cerca de la superficie, que queda claro)
    float zb = refractDepth.Load(int3(int2(buv * frame.screen.xy), 0)).r;
    float far = zb > 1e-7 ? frame.proj[3][2] / (zb + frame.proj[2][2]) : 1e6;  // distancia en profundidad de vista
    float groundDepth = depth;
    depth = max((far / max(i.viewDepth, 0.05) - 1.0) * max(-i.rel.y, 0.05), 0.0);
    // el suelo mojado es oscuro (arena y tierra claras sumadas al reflejo se irian a blanco); un cuerpo sumergido,
    // que esta por encima del suelo, conserva su color como Ico bajo el agua
    float soil = smoothstep(0.6, 0.15, groundDepth - depth);
    float3 light = toScreen((frame.ambientSky.rgb + frame.lightColor.rgb * 0.25) * sceneExposure());
    float3 deep = frame.waterDeep.rgb * max(light.r, max(light.g, light.b));
    bottom *= lerp(1.0, 0.42, soil * smoothstep(0.0, 0.35, depth)) * lerp(1.0, 0.7, smoothstep(0.0, 1.5, depth));
    bottom = lerp(bottom, deep, smoothstep(0.4, 4.0, depth));

    // pasada 2: el reflejo. El agua a otro nivel que el plano reflejado usa el cielo en esa direccion
    float3 mirror;
    float off = abs(level - frame.reflectInfo.y);
    if (frame.reflectInfo.z > 0.5 && off < 1.2) {
        float2 ruv = 0.5 + (ndc + dRefl) * (0.5 * ICO_REFLECT_ZOOM);
        mirror = toScreen(reflectTex.SampleLevel(clamp(ruv, float2(0.001), float2(0.999)), 0.0).rgb);
    } else {
        float3 R = reflect(normalize(i.rel), normalize(float3(nrm.x, 1.0, nrm.y)));
        R.y = max(abs(R.y), 0.01);
        mirror = toScreen(skyColor(R, false) * sceneExposure());
    }
    float3 col = bottom * frame.waterTint.rgb + frame.waterReflect.rgb * mirror;

    if (mode == 3) {  // aguas bravas en los tramos empinados de los rios: vetas blancas a lo largo de la corriente
        float t = frame.cameraWorld.w;
        float2 fd = i.tint.xy;
        float2 fp = float2(dot(world.xz, float2(-fd.y, fd.x)) * 0.9, dot(world.xz, fd) * 0.25 - t * (1.0 + i.tint.z * 25.0));
        float streak = tnoise2(fp) * 0.6 + tnoise2(fp * 2.3) * 0.4;
        float foam = smoothstep(0.04, 0.12, i.tint.z) * smoothstep(0.45, 0.8, streak) * 0.8 * saturate(1.0 - i.viewDepth / 1500.0);
        col = lerp(col, light * 0.95, foam);
    }

    // el sol reflejado: las pendientes de las ondas en las esquinas (sin la forma de la rejilla), mas el mar de fondo.
    // De lejos una celda de 0,5 m ya no cabe en un pixel: en vez de alisar el agua (el sol se volvia una mancha) se
    // lee el mismo dibujo de ondas a mas escala, para que cada trozo siga midiendo unos pixeles y el camino del sol
    // siga roto hasta el horizonte. Dos escalas vecinas (potencias de 2) fundidas: sin saltos al acercarse.
    float pixAng = 2.0 / (abs(frame.proj[1][1]) * frame.screen.y);
    float footprint = i.viewDepth * pixAng / sqrt(max(abs(normalize(i.rel).y), 0.02));
    float lv = log2(max(footprint * GLINT_MIN_PX / WS_CELL, 1.0));
    float s0 = exp2(floor(lv)), tl = frac(lv);
    float2 wave = glintGridSlope(world.xz / s0);
    if (tl > 0.0) wave = lerp(wave, glintGridSlope(world.xz / (s0 * 2.0) + 37.0), tl);
    float sunLit = prelightShadow(i.rel, float3(0.0, 1.0, 0.0));
    // el mar de fondo entra con su inclinacion real (x1,5), sin la exageracion del rizo: exagerado ponia el sol en
    // islas enteras de ola de decenas de metros
    float3 glints = sunReflection(i.rel, wave, slope * 1.5, sunLit);

    // niebla: la misma del resto de la escena, en lineal
    float ex = max(sceneExposure(), 1e-4);
    float3 outc = applyFog(pow(saturate(col), float3(2.2)) / ex + glints, i.rel) * ex;
    float a = i.info.y;  // borde de la rejilla de los rios
    return float4(outc * a, a);
}
