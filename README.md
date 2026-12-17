# Angelical Engine

Motor de mundo abierto 3D escrito desde cero en C++23 sobre Vulkan, con terreno procedimental,
física Box3D, active ragdolls, ciclo día/noche y una cadena de post-procesado completa.
Exige Vulkan 1.2 y un conjunto fijo de características (ver [Requisitos de GPU](#requisitos-de-gpu)),
sin caminos alternativos, y escala hasta hardware actual a cientos de FPS. Repositorio privado; lo usa el juego **Kiri** como submódulo
(`angelical/`).

## Contenido
- `engine/`: la biblioteca `hz_engine` (núcleo, plataforma, RHI de Vulkan, render, mundo, animación,
  física y menú de depuración).
- `shaders/`: shaders en [Slang](https://shader-slang.org) que `slangc` compila a SPIR-V en cada build
  (`bin/shaders/*.spv`).
- `CMakeLists.txt`: descarga las dependencias (Vulkan-Headers, volk, VMA, SDL3, glm, Box3D, meshoptimizer,
  libktx, enkiTS y glaze), usa el compilador de shaders del Vulkan SDK y crea `hz_engine` y `hz_shaders`.

Las rutas `tools/`, `assets/` y `docs/` que aparecen en este documento (horneado de texturas y del
mapa, `engine.ini`, `timecyc.json`, capturas) están en el repositorio del juego, no en este. El motor
lee los assets con rutas relativas al ejecutable.

## Compilar
Lo normal es compilarlo dentro del juego (`add_subdirectory(angelical)`). Solo, para comprobar que la
biblioteca y los shaders compilan:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Requisitos: Windows, Visual Studio 2022 (o Build Tools) con "Desktop development with C++" (incluye
CMake y Ninja) y el **Vulkan SDK** (https://vulkan.lunarg.com/sdk/home) con la variable de entorno
`VULKAN_SDK` definida (el instalador la define). Sin el SDK, CMake se detiene: no hay alternativa.

## Requisitos de GPU
Obligatorios, sin caminos alternativos. Al arrancar, cada GPU que no los cumple se descarta con un aviso
que dice qué le falta; si no queda ninguna, el motor no arranca.
- Vulkan 1.2 (loader y driver).
- Extensiones: `VK_KHR_swapchain` y `VK_KHR_fragment_shader_barycentric` (con `fragmentShaderBarycentric`).
- Características: `multiDrawIndirect`, `drawIndirectFirstInstance`, `samplerAnisotropy`,
  `fillModeNonSolid`, `textureCompressionBC`, `depthClamp` y `shaderClipDistance` (reflejo del agua).
- Formatos: `D32_SFLOAT` (profundidad muestreable) y `B10G11R11_UFLOAT` (con mezcla; la escena ya va en 8 bits sRGB).
- La capa de validación (`--validation`) exige tenerla instalada (Vulkan SDK); si falta, el motor no arranca.

## Arquitectura

```
engine/
  Engine.*   bucle principal, paso fijo de física, limitador de FPS
  core/      Types, Log, Config (.ini), Timer, JobSystem (enkiTS), MathUtil
  platform/  Window (SDL3), Input y KeyCodes (hz::Key / hz::MouseButton, mismos valores que GLFW)
  rhi/       Device, Swapchain, Resources (VMA), Pipeline (render passes, layouts, descriptores)
  render/    Renderer, PostProcess, RenderSettings, Camera,
             MeshLibrary (mallas optimizadas con meshoptimizer), MeshBuilder (geometría low-poly
             procedural), MatFX (efectos de material), PrelightShadows (sombras horneadas por hora),
             GroundCache (suelo de biomas horneado alrededor de la cámara), VolumetricClouds, TextureFile (KTX2 con libktx), UiRenderer (HUD con fuente 5x7)
  world/     Noise, TerrainGenerator, TerrainSystem (LOD), WorldMap (mapa horneado), Rivers,
             Landmarks, FoliageSystem (vegetación en streaming por celdas, LOD, viento, colisión),
             DayNightCycle, TimeCycle (timecyc en JSON con glaze)
  anim/      HumanSkeleton (esqueleto compartido animación/ragdoll, FK e inversa), Animator
             (clips por fotogramas clave, mezcla de locomoción, capas con máscara),
             CharacterController (controlador cinemático)
  physics/   PhysicsWorld (Box3D), ActiveRagdoll, WaterSim (oleaje con columnas de Box3D)
  tools/     DebugMenu (menú de depuración, Ctrl+M)
shaders/     Slang → SPIR-V (slangc del Vulkan SDK) en tiempo de compilación
```

### Multinúcleo
- `JobSystem` sobre [enkiTS](https://github.com/dougbinks/enkiTS), con prioridad alta y baja; `wait()` ayuda a
  ejecutar trabajo en vez de bloquear (el hilo principal solo toma trabajos de prioridad alta).
- Box3D usa el mismo pool de hilos (callbacks `enqueueTask/finishTask`).
- Generación de chunks de terreno y de colisionadores de altura en hilos de prioridad baja.
- Culling por frustum en paralelo (`parallelFor`) por vista (cámara + cascadas de sombra).

### Rendimiento (`HZ_GPU_PROF=1`)
`HZ_GPU_PROF=1` escribe en el registro, cada 2 s, el tiempo de GPU por pasada (media y mínimo; el
mínimo es la medida limpia si otro programa comparte la GPU) y el reparto del CPU dentro de
`render` (valla, adquirir, terreno, datos, grabar, enviar, presentar).

Medidas tomadas:
- **Post a resolución interna:** gradación, composición y estelas trabajan a resolución interna, y
  solo la pasada final escala a la ventana (de 0,8 a 0,1 ms).
- **Orden de dibujo:** primero los sólidos, después el terreno (lo tapado por edificios no se
  sombrea) y al final el follaje.
- **Muestreo del terreno:**
  - Lectura estocástica solo de cerca: con más de dos texeles por píxel, una sola lectura.
  - Roca, cortados y nieve solo donde la mezcla puede mostrarlos.
  - La máscara de Edo hace una lectura por capa.
- **Mallas:** relieve *emboss* solo a menos de 60 m. Normal sin invertir matrices por vértice: el
  modelo es giro por escala.
- **Vegetación incremental:** solo se reescanea al mover la cámara más de 4 m. Con la cámara quieta
  cuesta 0 ms de CPU.
- **Ruido por textura:** el ruido de valor del terreno y de las variantes de textura lee una textura
  de ruido de 256×256 (`noiseTex`, binding 13): `tnoise2` hace una sola lectura `textureGather`, y
  `vnoise3` hace dos. Antes eran unas 40 operaciones de ALU por octava. El agua y el cielo siguen con
  el ruido de ALU.
- **Luz por vértice precalculada:** en el modo per-vertex emulado, el vértice ya calcula N·L y el
  brillo. El píxel solo los multiplica por el color del sol, en vez de repetir la luz de los tres
  vértices del triángulo.
- **Variantes sólidas (early-Z):**
  - `terrain_*_solid` y `mesh_*_solid` no llevan `discard`: ni el tramado del fundido de LOD ni el
    recorte de las tarjetas.
  - Sin `discard`, la prueba de profundidad se hace antes de sombrear.
  - Los nodos de terreno de la vista principal se ordenan de cerca a lejos. Los que se están
    fundiendo van al final, con la variante que tiene tramado.
- **Suelo lejano a sus medias** (`render.terrain_far_texels`, 2,5; 0 = apagado; también en el menú
  de depuración, Luz y MatFX → RENDIMIENTO):
  - Lejos, una textura de 64 px ya solo aporta su color medio, que es lo que dan sus últimos mips.
    El renderer convierte "2,5 téxeles por píxel" en una distancia, según la resolución y el campo
    de visión.
  - Desde esa distancia, cada lectura del suelo se funde con la media de su capa, y a 1,6 veces ya
    no se lee.
  - La roca y los cortados tienen una baldosa mayor, así que conservan su textura hasta más lejos.
  - Los nodos enteros más allá de esa distancia usan la variante `terrain_*_far`. En ella la media
    es una constante, así que el compilador quita el muestreo y el shader necesita menos registros.
  - Las manchas de bioma, las variantes, la nieve y la mugre siguen igual.
- **Caché del suelo de biomas** (`engine/render/GroundCache`, `render.ground_cache_res`, 2048):
  - El suelo (hasta 4 biomas mezclados, variantes por manchas, mosaico estocástico) solo depende de
    la posición (x, z) en el mapa. En vez de calcularlo en cada píxel (~20 lecturas), se hornea en
    un *clipmap* centrado en la cámara y el terreno lo lee con 1-2 muestras.
  - Cada nivel tiene 2048×2048 téxeles y cubre el doble que el anterior, hasta la distancia de
    visión. El nivel 0 tiene medio téxel de las texturas de superficie (39 mm con las de 64 px).
    Con las texturas de 64 px son 10 niveles y 160 MB de VRAM.
  - Direccionamiento toroidal: al moverse la cámara solo se hornean las franjas que entran
    (~0,01 ms por frame caminando). Al empezar o tras un salto se hornea todo (~11 ms, una vez).
  - El horneado usa la misma función que antes iba en el píxel (`biomeGround` en `terrain.slang`).
    Las derivadas de pantalla valen el téxel del nivel, así que los mips y el mosaico estocástico
    eligen el detalle de ese nivel. La arena de la orilla, la máscara de Edo, la roca, la nieve y
    la mugre se siguen calculando en el píxel.
  - El shader del terreno baja de 126 a 80 VGPR.
- **Culling en memoria de la CPU:** las listas de dibujo del terreno se ordenan en memoria normal y
  se copian de una vez al buffer indirecto. Con Smart Access Memory ese buffer está en VRAM, y leerlo
  desde la CPU costaba ~1,9 ms por frame.
- **Reflejo del agua como la vista principal:** sus nodos de terreno también se ordenan de cerca a
  lejos y usan las variantes sólida (early-Z) y lejana.
- **Estadísticas de shaders:** `HZ_SHADER_STATS=1`, en GPUs AMD, activa `VK_AMD_shader_info` y
  escribe en el registro los VGPR, SGPR, LDS y scratch de cada pipeline de escena. El terreno usa
  80 VGPR de 256, las mallas 72, el agua 112 y el cielo 95. Con `HZ_GPU_PROF=1`, además, cada
  2 s salen los triángulos e instancias de mallas sólidas y con tarjetas. Si se añade
  `HZ_MESH_STATS=1`, también salen las mallas que más triángulos ponen.
- **Probado y descartado: VRS.** El driver de AMD en Windows anuncia
  `VK_KHR_fragment_shading_rate` (RX 6600), pero ignora tanto la tasa por primitiva como la de
  pipeline: `gl_ShadingRateEXT` siempre vale 0. El código se quitó.

Cifras (RX 6600, 1586×893 al 100 %, calidad alta, 11:00, mínimo de `HZ_GPU_PROF` en tiradas
alternadas; comparación visual en `docs/rendimiento_antes_despues.jpg`). Los shaders anteriores ya
corren con las variantes sólidas y el orden de nodos:

| Vista | Shaders anteriores | Ahora | Terreno | Follaje | Post |
|---|---|---|---|---|---|
| Bosque (`HZ_GEO_VIEW=138.47,35.53,138.46,35.531,2,18`) | 3,90 ms | 3,40 ms (~295 FPS) | 1,44 → 1,20 | 1,74 → 1,43 | 0,30 |
| Callejón (`HZ_EDO_VIEW=240,31,190,30,1.7,14`) | 4,01 ms | 3,19 ms (~315 FPS) | 1,77 → 1,49 | 0,78 → 0,67 | 0,29 |

- El objetivo de 2,5 ms (400 FPS) aún no se alcanzaba en estas dos vistas.
- Lo que quedaba en el terreno era el sombreado del suelo cercano, la mezcla de capas de textura (lo
  resuelve la caché del suelo, más arriba).
- En el follaje queda la superficie que cubren las tarjetas, no los triángulos:
  - las tarjetas a más de 60 m cuestan ~0,5 ms;
  - quitar la mitad de las tarjetas del LOD1, o adelantar el LOD1 a 100 m, solo ahorra 0,1 ms.
- Con otro juego usando la GPU a la vez, las pasadas largas se inflan mucho. Se compara siempre con
  medidas alternadas.

Caché del suelo, culling en memoria de la CPU y reflejo con early-Z (RX 6600, ventana de 1600×900,
11:00 con el reloj parado, FPS medios con la cámara quieta; "antes" es el motor sin estos cambios):

| Vista | Antes | Ahora | Terreno (ms) |
|---|---|---|---|
| Inicio del juego (santuario, detrás del jugador) | ~220 FPS | ~410 FPS | 3,15 → 1,23 |
| Bosque (`HZ_GEO_VIEW=138.47,35.53,138.46,35.531,2,18`) | ~280 FPS | ~420-440 FPS | 1,88 → 1,07 |
| Monte (`HZ_GEO_VIEW=138.60,35.30,138.73,35.36,220`) | ~440 FPS | ~566 FPS | 0,92 → 0,51 |
| Callejón (`HZ_EDO_VIEW=240,31,190,30,1.7,14`) | ~420 FPS | ~520-530 FPS | 0,42 → 0,21 |

Las capturas con el reloj parado coinciden con las de antes (menos del 0,1 % de los píxeles cambian
más de 2/255, salvo el callejón, con un 1 %).

La resolución interna por defecto es el 100 % de la ventana (`render_scale`). `internal_height = 448`
fija las 448 líneas de la consola.

### GPU
- Reversed-Z con plano lejano infinito (precisión de profundidad para distancias de kilómetros).
- Render relativo a la cámara con posición en `double`: sin temblores lejos del origen.
- Terreno: quadtree con LOD continuo, faldones anti-grietas, pool fijo de vértices en VRAM
  (16 bytes por vértice) y **un único `vkCmdDrawIndexedIndirect` por vista**.
  - Densidad de PS2: nodos de 8×8 cuadros, con un vértice cada 8 m en LOD0. Cada nivel dobla el
    lado del nodo, hasta 16 km.
  - **LOD focalizado por error de silueta** (`engine/world/TerrainSystem.cpp`). El detalle no se
    reparte por distancia, sino por cuánto cambiaría la silueta:
    - **Triangulación adaptativa dentro de cada nodo (RTIN):** triángulos rectángulos que solo se
      parten si el punto medio de su hipotenusa se aleja de la recta entre sus extremos. El umbral
      es de 0,05 m en LOD0 y del 6 % de la separación en los demás niveles. Las llanuras quedan con
      2 triángulos por nodo, y las cimas, crestas y cortados conservan sus vértices. La malla no
      tiene grietas. A pleno detalle da la rejilla con diagonales en tablero que usa
      `TerrainGenerator::height`, así que el jugador pisa lo que ve. Cada nodo lleva sus propios
      índices (pool de 768 por slot), y los faldones solo cuelgan de los vértices de borde que la
      malla usa.
    - **Error de cada nodo:** al generarlo se muestrea su malla simplificada en una rejilla hasta
      4 veces más fina y se compara con la superficie real. Un pico que el nivel grueso pierde da
      un error grande.
    - **Selección con presupuesto:** desde las raíces se divide siempre el nodo cuyo error
      proyectado en pantalla es mayor. Se para cuando el error baja de `render.terrain_error_px`
      o se agota `render.terrain_triangles` (24.000 en calidad alta; de 10.000 en Potato a 40.000
      en Ultra). El presupuesto se gasta primero en las siluetas que más cambian, así que las
      montañas ya no encogen ni desaparecen al cambiar de nivel. Una histéresis (70 % del umbral
      y +25 % de prioridad para lo que ya estaba dividido) evita que parpadee en el límite.
    - Siempre a pleno detalle a menos de `render.terrain_near_full` m (96) de la cámara. En las
      regiones de detalle (Edo, `TerrainSystem::addDetailRegion`) manda la distancia
      (`render.lod_factor`).
    - En las vistas de prueba quedan 6.000–15.000 triángulos de terreno en pantalla (antes,
      14.000–17.000). Con `render.wireframe = true` se ve el reparto: denso en las crestas y
      abierto en las laderas lisas.
  - **Fundido con tramado entre niveles:** lo que entra aparece y lo que sale se sigue dibujando
    durante `render.terrain_lod_fade` s (0,6; 0 = corte seco). Al dividir un nodo, el padre (sale)
    y los hijos (entran) empiezan a la vez y se reparten los píxeles con un patrón de Bayer 4×4
    complementario (*screen-door*, `lodDither` en `shaders/terrain.slang`). No deja huecos ni
    dibuja dos veces el mismo píxel. Si un nodo da la vuelta a mitad, el fundido sigue desde
    donde iba.
  - Con triángulos grandes, la luz por vértice marca las caras del relieve, como en la época.
  - Montañas suaves pero irregulares, sin escalones (`cliffRock` en
    `engine/world/TerrainGenerator.cpp`). Las antiguas terrazas apiladas parecían pirámides
    escalonadas y se quitaron.
    - Donde la pendiente del mapa pasa de ~0,3, el contorno del macizo se deforma (*domain warp*
      de ~110 m).
    - Se le suman espolones afilados (~210 m), barrancos en V que bajan por la ladera (~85 m) y
      abultamientos (~120 m).
    - Cuanto más empinada es la ladera, más se rompe: los picos ganan agujas y hombros en lugar
      de quedar como conos lisos.
    - El personaje no puede subir por pendientes de más de ~55° y se desliza a lo largo de la pared.
  - Peñascos: masas de roca redondeadas de 6–16 m en laderas y al pie de los cortados, que se ven
    hasta 2,6 km.
  - `TerrainGenerator::height` devuelve la altura de esa malla (rejilla de 8 m y las mismas
    diagonales), no la del campo continuo. Así jugador, árboles y edificios pisan exactamente lo
    que se ve. `fieldHeight` queda para generar los vértices.
- Mallas instanciadas (cubos, esferas, cápsulas) en un buffer de instancias.
- Pipeline cache en disco, frames en vuelo configurables, Mailbox sin vsync.
- Sin fallbacks: las características de la GPU que usa el motor son obligatorias.

### Máquinas antiguas
Preset `Potato`: render al 60 %, sin sombras ni nubes, bloom clásico a ¼ de resolución, menos
distancia de terreno y menos nodos. Para ganar aún más, se combina con `lighting = 1` (per-vertex).
Los requisitos de GPU no cambian: el preset solo baja la calidad.

## Dirección de arte: "Sexta generación" texturizada (por defecto)
Estilo de los juegos de PS2 y principios de PS3 que sirven de referencia (ICO, Shadow of the
Colossus, GTA San Andreas, Red Dead Redemption). Se toman solo principios técnicos y de estilo.
- **Texturas de baja resolución y comprimidas.** 61 capas de superficie. Las recetas dibujan a 128 px;
  el horneado las reduce a **64×64 px** (Lanczos + enfoque suave) y las comprime en **BC3/DXT5**
  (S3TC, el formato de la época en PC y Xbox), con un byte por texel.
  - El array entero ocupa 0,32 MB de VRAM, frente a 5,3 MB en RGBA8 a 128 px.
  - El compresor está en `tools/bcn.py` (numpy): eje principal y mínimos cuadrados
    para el color, 8 niveles para el alfa (altura o recorte).
  - `python tools/bake_textures.py --size 128` hornea la versión grande.
  - El contenedor es KTX2 (lo carga libktx). BC es obligatorio en la GPU: se suben comprimidas tal cual.
  - Cada textura conserva su paleta indexada de 256 colores (CLUT, como en la consola) antes de
    comprimirse, y tiene mipmaps:
  - suelos: hierba, hierba seca, tierra, arena, arena coralina, barro, musgo, hojarasca, flores,
    ceniza roja con azufre y nieve;
  - rocas: roca con líquenes, estratos, caliza y basalto;
  - vegetación: corteza, hojas y agujas;
  - construcción: ladrillo, madera y tela;
  - 12 variantes de las anteriores para variar el suelo (`VARIANTS` en `tools/bake_textures.py`):
    - hierba tupida;
    - pradera con calvas secas;
    - hierba seca con tierra;
    - suelo pedregoso;
    - arena con guijarros;
    - granito;
    - roca con liquen;
    - pinocha;
    - musgo con hojarasca;
    - barro con hojas;
    - escoria;
    - calle con grava.

    Cada variante reutiliza la receta de su capa con otras fotos de origen, la foto girada, otro
    tinte y otra semilla. Van al final del archivo, así que los índices anteriores no cambian.
  - 4 texturas nuevas, diseñadas a partir del estudio de ICO, Shadow of the Colossus y GTA San
    Andreas. De esos juegos se toman solo principios, no píxeles: rasgos grandes que se leen a
    128 px y poco ruido fino. Son procedurales, con grano de las fotos CC0:
    - roca de vetas curvas (`ROCKFLOW`);
    - pared de cortado en estratos claros con líneas oscuras finas (`CLIFFBAND`);
    - tierra seca agrietada en placas grandes (`CRACKED`);
    - pradera casi lisa (`MEADOW`).
  - Texturizado del terreno rehecho a mano según `docs/guia_texturas.md`.
    Las referencias son juegos de la época, y de ellos se toman solo principios. Cada textura es un
    dibujo procedural de escala media con una paleta pintada de 3 a 5 tonos; la foto CC0 solo aporta
    grano (conjunto `DESIGN`):
    - hierba: zonas de sol y sombra a pinceladas;
    - hierba seca: paja peinada por el viento;
    - tierra: ocre con manchas pardas y guijarros;
    - granito: remolinos, vetas y liquen;
    - basalto: facetas;
    - musgo (koke): cojines;
    - nieve: ondulada;
    - barro: con charcos.
  - 5 suelos propios de bioma, para el Japón de los mitos:
    - nieve que se funde (`SNOWPATCH`);
    - hojarasca de bambú (`BAMBOOLEAF`);
    - alfombra de hojas de arce en otoño (`MAPLELEAF`);
    - pétalos de cerezo sobre la hierba (`PETALGRASS`);
    - arena volcánica negra con escoria (`VOLCANICASH`).

    Las variantes pradera con calvas (`GRASS3`) y suelo pedregoso (`DIRT2`) tienen ahora receta
    propia. En `shaders/terrain.slang` el suelo toma el 70 % del tono de la paleta de la textura;
    el mapa de biomas fija el brillo a gran escala y aporta un 30 % del matiz.

  Los detalles (briznas, guijarros, grietas, juntas) se dibujan grandes y con contraste, para que se
  lean a 128 px y a 448 líneas. Se generan con `tools/bake_textures.py`, que
  escribe `assets/textures/surfaces.ktx2` y una hoja de contacto en
  `docs/texturas_preview.png`.
- **Terreno por bioma.**
  - Cada bioma tiene su textura de suelo. Se mezclan entre los 4 texeles vecinos del mapa con pesos
    bilineales más la altura de la textura, así las transiciones son irregulares y no siguen una
    cuadrícula.
  - El color pintado del mapa fija el tono a gran escala. La textura aporta el detalle y un 40 % de
    su propio color.
  - A lo lejos los mipmaps convergen al color del mapa, que es el mismo de los SLOD.
  - En los taludes hay roca triplanar según el bioma: basalto en volcanes, caliza en el karst y
    Okinawa, estratos en dunas y costa. Por altura hay nieve, y en la orilla, arena.
- **Mallas texturizadas.** `MeshBuilder::surface(capa, baldosa, propio)` asigna la textura de cada
  primitiva. Se proyecta en triplanar en espacio del modelo, así viaja con la instancia y con el
  viento. `propio` decide cuánto manda el color de la textura frente al tono del vértice: la corteza
  y la roca usan sobre todo el color real, y las hojas, el tono de cada especie.
- **Follaje de tarjetas con transparencia.** Todo el follaje son quads con textura recortada (alpha
  test al 50 %), la técnica de la época; no hay copas esféricas:
  - 9 texturas de tarjeta más en el mismo array (30 capas): hojas, agujas, fronda, flor de cerezo,
    hierba, arce, bambú y dos siluetas de árbol entero para el SLOD. Se dibujan a 512 px, se reducen
    a 128 y cada mip reescala su alfa para conservar la cobertura (no se "deshacen" a lo lejos).
  - `cardCrown()` reparte tarjetas por un elipsoide (espiral de Fibonacci con jitter, giro e
    inclinación al azar) más 3 planos cruzados interiores. Sus normales son "de volumen", mezcladas
    desde el centro de la copa, así el Gouraud ilumina la copa como una masa y no como láminas sueltas.
  - Coníferas: ramas tendidas y colgantes de agujas por piso. Palmeras, cícadas y helechos: frondas
    con UV. Hierba, susuki, carrizo, sasa y bambú: tarjetas cruzadas. SLOD: 3 tarjetas cruzadas con
    la silueta, de 12 triángulos.
  - Las tarjetas son de doble cara, llevan UV propia (`MeshVertex::uv`) y el bit 24 de `surface`. La
    sombra también hace alpha test (`fragmentMain` de `mesh.slang` con `SHADOW_PASS`), así las copas proyectan manchas de hojas.
  - **Bordes graduales, como la vegetación de Vice City y San Andreas** (`render.foliage_soft_edge`;
    0 vuelve al recorte duro):
    - En el horneado (`feather_card` en `tools/bake_textures.py`), cada tarjeta recibe alrededor
      del recorte una franja de alfa por debajo de 0,5 que baja poco a poco (desenfoque gaussiano
      de la máscara, ~2,6 téxeles a 128 px).
    - El color de la hoja se extiende a esa franja (convolución normalizada), así el borde no se
      oscurece con el fondo de la textura.
    - En el juego, todo lo que pasaba el recorte duro (alfa ≥ 0,5) sigue opaco: no se pierde ningún
      píxel. La franja se mezcla **hacia fuera** con semitransparencia (`mesh.slang`).
    - De lejos, donde la franja ocupa menos de `foliage_soft_edge` píxeles internos (2 por defecto),
      se ensancha hasta ese mínimo.
    - La pasada opaca dibuja solo el núcleo y escribe profundidad.
    - Al final de la escena, después del cielo y el agua, una segunda pasada (`mesh.slang` con `FOLIAGE_EDGE`)
      mezcla la franja sin escribir profundidad.
    - Esa pasada solo dibuja los triángulos de tarjeta: la librería los guarda al final de cada malla
      (`MeshRange::cardFirstIndex/cardIndexCount`).
- **Luz per-vertex emulada por píxel** (ver Iluminación), resplandor clásico ancho, neblina luminosa,
  sombras levantadas (`ambient_boost`), resolución interna completa y color algo lavado.
- `render.textures = false` vuelve al color de vértice.

## Personajes
- **Personajes con skinning en la GPU** (`Renderer::drawSkinned`): una sola piel lisa y continua de
  pocos polígonos, al modo de ICO. Los huesos de cada personaje van como instancias extra en el mismo
  SSBO y el vértice lleva dos huesos y su peso en el campo `fx`. Los modelos y su atlas los aporta el
  juego.
- **Luz de personaje al estilo de ICO** (`characterLight` en `shading.slang`): sol
  envolvente sin terminador duro, sombras que no los apagan, relleno del cielo sin su tinte azul,
  halo de silueta más fuerte a contraluz y color algo lavado.

## Iluminación
El motor tiene un solo estilo, el de sexta generación (`RenderSettings::applyLook`). Los estilos Moderno,
PS2 estilizado (cel shading y contornos), PS2 clásico y Gráfico (ilustración) se quitaron con su código.
- **Per-vertex emulado por pixel** (el del juego):
  - Cada fragmento recibe los valores sin interpolar de los 3 vértices de su triángulo, mediante
    `VK_KHR_fragment_shader_barycentric` (`pervertexEXT`).
  - Evalúa el mismo modelo de luz que el vertex shader Gouraud (difusa, especular y ambiente
    hemisférico) en cada vértice, y lo interpola con `gl_BaryCoordEXT`. El resultado es idéntico al
    per-vertex: brillos lavados, facetas, luz que "salta" entre vértices. Las caras traseras se
    iluminan con la normal del vértice, igual que en Gouraud.
  - Como todo ocurre en el fragmento, se pueden sumar técnicas por píxel. Hoy son las sombras (con
    aspecto de prelight), las texturas y la niebla; más adelante, luces locales o lo que haga falta.
  - Cuesta casi lo mismo que el per-pixel normal: unos 370 FPS frente a 380 con 40.000 instancias en
    una RX 6600.
  - La extensión es obligatoria: no hay variante con geometry shader ni caída a per-vertex real.
- Per-pixel (Blinn-Phong + Fresnel) y per-vertex (Gouraud) quedan para pasadas internas y pruebas.
- Opcional: *snap* de vértices estilo PSX (`render.psx_vertex_snap`).
- **Sombras prelight según la hora** (por defecto, `engine/render/PrelightShadows`). No hay sombras
  dinámicas ni se dibuja la escena desde el sol. En su lugar, una textura imita la luz horneada de
  los juegos de PS2 y se rehace en segundo plano cuando el sol se mueve.
  - La textura es un mapa de **altura iluminada**: para cada texel guarda a qué altura empieza
    la luz. Se calcula en la CPU (hilos de baja prioridad): se recorre un campo de alturas hacia el
    sol. Ese campo incluye el terreno, los volúmenes de los árboles (cúpulas) y los de los edificios
    de Edo (cajas).
  - El shader solo compara la altura del píxel con la del texel: una lectura, sin pase de sombras.
  - Dos niveles de 384×384 (R16G16F, el segundo canal es la oclusión del prelight de vértice): 2 m por texel alrededor de la cámara (768 m) y 24 m para los
    montes lejanos (9 km). El filtrado lineal deja bordes blandos, como un color de vértice.
  - Se rehace al girar el sol 1° (1,5° el nivel lejano) o al moverse la cámara. La versión nueva se
    funde con la anterior en 1,5 s, así que la sombra "se arrastra" con la hora.
  - Los personajes llevan una sombra de mancha (*blob*) proyectada bajo los pies, como en la época.
  - Ahorro: sin las 3 cascadas, los árboles y Edo se dibujan una vez en vez de cuatro (de 200-430
    draws a 73-133). En 6 vistas de prueba, con 6 instancias a la vez, se pasa de 22-43 FPS con
    cascadas a 46-75 FPS (unos +70 %). Una instancia sola va a ~160 FPS.
  - `render.shadow_maps = true` en `engine.ini` recupera las cascadas (estables, PCF de 1/4/9
    muestras y, con per-vertex emulado, lectura en una rejilla de 1 m, `shadowPrelit`).
- **Prelight de vértice** (estilo "Sexta generación", modos per-vertex y per-vertex emulado). La
  luz de ICO es casi toda horneada en los colores de vértice: muy contrastada y angular, con
  sombras que siguen los triángulos. Aquí cada vértice lleva su prelight y se interpola como
  Gouraud, en lugar de evaluar la sombra por píxel:
  - **Sol** (`prelit.x`): el vertex shader lee el mapa de altura iluminada (`prelightSun` en
    `shaders/common.slang`) en la posición del vértice. Una sombra que cae a mitad de un triángulo
    se reparte entre sus vértices y deja bordes en diagonal, como en PS2.
  - **Oclusión** (`prelit.y`), de tres fuentes que se combinan:
    - Terreno: al generar cada nodo, horizonte en 8 direcciones (a 1 y 2 celdas) respecto al plano
      tangente. Se guarda en el byte alto de `gz` (`TerrainSystem.cpp`). Las laderas lisas no
      se oscurecen; los barrancos, los cauces y los pies de los taludes sí.
    - Mallas: `bakeVertexOcclusion` (`MeshBuilder.cpp`) lanza 24 rayos por vértice al registrar la
      malla, contra la propia geometría (las hojas cuentan menos). Se guarda en los bits 25-31 de
      `surface`. El personaje y la katana no lo llevan (`Renderer::setBakeOcclusion`).
    - Entorno: el mapa de prelight tiene un segundo canal (R16G16F) con la oclusión del cielo a
      ras de suelo, calculada en los mismos hilos que la sombra: horizonte de 12 m alrededor
      (edificios, copas), techo bajo aleros y copas, y 72 m en el nivel lejano para gargantas y
      valles. Oscurece el suelo al pie de los muros y bajo los árboles, y la base de las mallas.
  - La oclusión apaga el ambiente (`render.occlusion`, por defecto 0,85) y parte del sol
    (`render.occlusion_sun`, 0,45).
  - "Sexta generación" sube el sol (`render.sun_boost` = 1,3) y desatura el ambiente
    (`render.ambient_saturation` = 0,45; `ambientBoost` = 1). Las caras al sol quedan claras y la
    penumbra queda gris fría, como el prelight de ICO.
  - `render.debug_prelit = 1` pinta solo el prelight: rojo = sol, verde = cielo libre (amarillo =
    las dos cosas).
  - `HZ_INI=<ruta>` arranca con otro `engine.ini` (útil para comparar ajustes en paralelo).
- **MatFX: efectos de material de la época** (`engine/render/MatFX.h`, `shaders/mesh.slang`). Es la
  idea de las pasadas extra por material de los motores de PS2, reescrita para evaluarse en un solo
  fragment shader. Cada malla elige el efecto con `MeshBuilder::matFX(id)` y el id viaja en el
  vértice. Además, cada capa de textura tiene un efecto por defecto (`MeshBuilder::setLayerMatFX`),
  porque el efecto va con el material.
  - **Reflejo (env map)**: mapa esférico de 64 px (brillo de cielo, acero o barniz, pintados en
    código). Se busca con la normal en espacio de cámara: el brillo resbala por la pieza al girar la
    cámara, como en los coches de la época. También puede usar el vector reflejado. Se suma encima
    de la luz, con la luz del cielo del momento, y se apaga de noche y en la oclusión horneada.
  - **Relieve (bump "emboss")**: la luminancia de la textura se compara con ella misma desplazada
    1,5 téxeles hacia el sol, en el espacio de la malla. Solo actúa con sol directo.
  - **Doble pasada**: segunda textura con su propia baldosa. Modos: modular ×2, mezclar, parches por
    ruido del mundo (musgo, polvo) o sumar.
  - **UV animada**: desplazamiento continuo y vaivén.
  - Qué efecto lleva cada material lo decide el juego al registrar sus mallas y capas.
- **Texturas sucias al estilo de ICO / Shadow of the Colossus**:
  - Al hornearlas (`weather` en `tools/bake_textures.py`): más contraste dentro de la textura,
    manchas irregulares a tres escalas, mugre en juntas y huecos, aristas gastadas más claras,
    churretones verticales en muros y piedra, y verdín. Cada capa tiene su dosis.
  - En el shader (`macroGrime` en `shaders/common.slang`): manchas de humedad y hollín de varios metros
    en el mundo, para que cada edificio y cada ladera salga distinto, y churretones largos en las
    paredes. La ropa queda limpia.
  - En las caras de los cortados del terreno, además, estratos horizontales de roca.
- **Suelo variado**: manchas irregulares de 20 a 80 m en el mundo eligen, para cada bioma, entre su
  textura base y dos variantes (`surfaceVaried` / `triplanarVaried` en `shaders/common.slang`).
  - La roca también cambia: granito y roca con liquen.
  - En el borde de una mancha se mezclan dos capas por altura, así que como mucho se leen dos capas
    por píxel.
  - La variante aporta su dibujo, ±20 % de brillo y un 30 % de su tono sobre la media de la capa
    base, para no romper la paleta del bioma.
- **Paredes de los cortados** (`cliffVaried` en `shaders/common.slang`): en las caras casi verticales,
  la roca usa las texturas de pared (estratos, roca de vetas o estratos pardos, en manchas).
  - Solo se proyectan en los dos planos laterales, con un mosaico de 14 × 6 m: los estratos quedan
    horizontales y estirados a lo largo de la pared.
  - Toman el tono de la roca del bioma: basalto oscuro en los volcanes, caliza blanca en el karst.
- **Texturas estocásticas**: las capas naturales (hierba, tierra, arena, roca, nieve, musgo, barro,
  calle...) se leen con un mosaico hexagonal (Heitz y Neyret, rejilla de Mikkelsen) para que la
  repetición no forme una rejilla visible.
  - Cada hexágono lee la textura con un desplazamiento aleatorio.
  - Los 3 vecinos se mezclan con pesos afilados por el relieve de la textura (canal alfa) y conservan
    el contraste respecto a la media.
  - Sin giro: la luz rasante horneada sigue viniendo del mismo lado.
  - Las capas de patrón regular (tejas, ladrillo, tablas, sillares, tela, hojas) siguen en mosaico
    normal para no romper sus hileras.

## Día / noche
Posición astronómica del sol según latitud y día del año, luna con fases, transmitancia atmosférica
(atardeceres rojizos), estrellas que titilan, niebla exponencial en altura con integral analítica y
exposición guiada por la hora.

### Cielo pintado y niebla
El cielo no busca realismo: es un fondo pintado al estilo de los juegos de N64/PS2 (Ocarina of Time,
ICO). El cielo y las nubes son cosas separadas.
- **Cielo**: solo un degradado de 4 tonos elegidos en colores de pantalla: azul real en el cenit, azul vivo,
  horizonte azul claro y una franja blanquecina pegada al horizonte. Hay 5 paletas según la altura del
  sol (noche azul tinta, crepúsculo, atardecer naranja y violeta, mañana y mediodía) que se mezclan
  entre sí. El shader invierte la exposición (no hay tonemapper), así que el cielo se ve con el
  tono exacto de la paleta, con la saturación algo contenida (72 %). Encima van un resplandor ancho y
  suave alrededor del sol y de la luna, el disco solar, la luna con fases y las estrellas.
- **Nubes**: son objetos aparte, dibujados después del cielo con su propio pipeline
  (`shaders/clouds.slang`).
  - 46 sprites horizontales en una capa a 1,6–2,3 km sobre la cámara. Derivan con el viento del
    oeste, cada una a su velocidad.
  - La capa se repite cada 28 km alrededor de la cámara, como un fondo: caminar no las acerca. Las que
    salen por un lado entran por el otro, con un fundido.
  - Vistas desde abajo, las lejanas se aplastan en jirones sobre el horizonte y toman el tono del
    cielo que tienen detrás.
  - Su color sale de la paleta de la hora (panza azulada, cara al sol blanca). Tapan el sol y las
    estrellas.
  - Las formas están en `assets/textures/clouds.ktx2`: un atlas de 8 nubes de 256×128 con mipmaps.
- **Nubes volumétricas**: raymarching portado del ejemplo `realtime_volumetric_clouds.c` de
  [CGL](https://github.com/Jaysmito101/cgl) (Jaysmito Mukherjee, licencia MIT; a su vez sobre el
  método de Sebastian Lague). Es una capa fija del mundo entre el suelo y el techo: desde abajo se
  ve por debajo y, al subir al monte o volar, se atraviesa.
  - Ruido: al arrancar se generan en CPU, con varios hilos, las dos texturas 3D del compute shader
    del ejemplo. La de forma es de 128³ (Perlin + fbm de Worley) y la de detalle de 64³ (fbm de
    Worley). Único cambio: el Perlin se repite con la textura, para que no haya costura.
  - Densidad, marcha de luz hacia el sol y fase Henyey-Greenstein doble, como en el ejemplo. La caja
    del ejemplo (6 unidades de alto) es aquí la capa, así que 1 unidad = (techo − suelo) / 6 m y sus
    parámetros valen lo mismo.
  - Adaptaciones al motor:
    - la luz es la del sol o la luna del frame;
    - el ambiente del cielo rellena la sombra;
    - la marcha hacia el sol no pasa de 12 unidades, el ancho de la caja del ejemplo;
    - el inicio de la marcha tiene desfase por píxel;
    - se aplica la niebla del horizonte.
  - Diferencias con el ejemplo:
    - el ejemplo trae `u_phaseParams` = (1, 1, 1, 1), que anula la fase. Aquí se usan los valores
      de Lague: (0,83, 0,3, 0,8, 0,15);
    - en el ejemplo, `u_lightAbsorptionTowardsSun` nunca se envía porque el uniform tiene otro
      nombre. Aquí sí se usa, con su valor por defecto, 1.
  - Se calculan a 1/4 de la resolución interna (`vol_cloud_half_res` = 1/2), después de lo opaco y
    con su profundidad: las tapa el monte. Luego se reescalan respetando los bordes y se mezclan
    sobre la imagen de la escena antes del post. Cuestan unos 0,25-0,3 ms de GPU (RX 6600, 1600×900).
  - Código: `engine/render/VolumetricClouds.cpp` y `shaders/vol_clouds.slang`.
  - También se reflejan en el agua (ver Agua).
  - Su color se ajusta por franja en el timecyc (`volCloudLit`, `volCloudShade`: multiplican la luz del sol en su
    cara y el relleno del cielo en su sombra; Ctrl+M › Timecyc › Nubes volumétricas).
  - Las nubes pintadas del cielo (`clouds.slang`, las planas de antes) van apagadas por defecto:
    `render.painted_clouds = true` o Ctrl+M › Efectos › Nubes pintadas las vuelve a encender.
  - Claves en `[render]`, con los nombres y valores del ejemplo: `vol_cloud_scale` (0,3; el ejemplo usa 1,
    pensado para una caja vista de cerca: en el cielo da copos de unos 500 m),
    `vol_cloud_threshold` (0,65), `vol_cloud_density` (64), `vol_cloud_height_factor` (2),
    `vol_cloud_detail_scale` (1), `vol_cloud_absorb_cloud` (1), `vol_cloud_absorb_sun` (1),
    `vol_cloud_steps` (48; el ejemplo usa 100) y `vol_cloud_light_steps` (6; el ejemplo usa 20).
  - **Luz por vértices** (`vol_cloud_vertex_light`, sí): como los modelos de la época, la luz de la
    nube (marcha hacia el sol + ambiente) no se calcula en cada paso del rayo sino en una red de puntos
    fijos de la nube, cada `vol_cloud_light_grid` m (280) en horizontal y 9 niveles en vertical, y se
    interpola entre ellos. Se notan facetas suaves, como un modelo sombreado por vértices; cuesta unos
    0,15 ms en total. `vol_cloud_brightness` (0,45) es el albedo de la nube: escala la luz del sol y
    del cielo (1 = pared blanca al sol).
  - Del motor: `vol_clouds`, `vol_cloud_base` (520 m), `vol_cloud_top` (1350 m),
    `vol_cloud_ambient` (0,5), `vol_cloud_distance` (22 000 m), `vol_cloud_wind` (6 m/s) y
    `vol_cloud_half_res`. Todas están en Ctrl+M › Efectos › Nubes volumétricas.
- **Niebla**: tiene el color del horizonte pintado en el rumbo de cada objeto, así el paisaje lejano se
  funde con el cielo que tiene detrás, sin raya. Suma dos capas:
  - Niebla en altura: densidad 0,00036 y caída 0,0016.
  - Niebla de distancia de dibujo, como en PS2: empieza al 30 % de `render.view_distance` y lo tapa
    todo al 88 %. Así nunca se ve dónde termina el terreno ni cómo se cargan los trozos lejanos,
    aunque se vuele a miles de metros.

  Bajo el horizonte, el fondo es exactamente el color de la niebla. Se ajusta con
  `render.fog_density`, `render.fog_height_falloff` y `render.view_distance` en `engine.ini`.

`tools/bake_sky.py` hornea el atlas de nubes a partir de un cielo de **ambientCG** (DaySkyHDRI057B,
CC0), la misma biblioteca que las texturas. De la foto solo se toma la forma de las nubes:
1. Quita el sol.
2. Separa las nubes del cielo azul (su azul relativo al cielo despejado de la misma fila y a la
   misma distancia del sol).
3. Recorta las 8 nubes sueltas más grandes, cada una con su borde blando y sin vecinas.
4. Les da a todas el mismo desenfoque y guarda densidad y luz, sin su color.

### Ciclo de tiempo (timecyc)
Como el `timecyc` de los sandbox de la época: una tabla de franjas horarias con todos los colores de
la escena; entre franjas se interpola linealmente (con vuelta de medianoche). La posición del sol y
de la luna sigue siendo astronómica; el timecyc solo decide los colores (`engine/world/TimeCycle`).
- Archivo: `assets/timecyc.json` (otra ruta con `world.timecyc` en `engine.ini`), leído y escrito
  con [glaze](https://github.com/stephenberry/glaze) por reflexión del struct `TimeCycleKey`. Cada
  franja de `keys` tiene: `hour` · `sun` (sol/luna, luz directa, lineal; × exposición = color en pantalla) · `ambientSky` ·
  `ambientGround` · `fog` · `exposure` · `fogDensity` (×) · `sky` (cielo pintado: `top`, `mid`,
  `horizon`, `band`, `cloudLit`, `cloudShade`; sRGB) · `filterTint` (filtro PS2, × `post.vc_tint`)
  · `filterAmount` (× `post.vc_glow`) · `trails` (× `post.trail_persistence`) · `water` (color del
  agua: `deep` honda, `tint` de lo sumergido, `reflection` del reflejo; sRGB; si falta, el de fábrica).
  · `sunSize` (tamaño del disco del sol, × el de fábrica; si falta, 1). El sol no se dibuja en el reflejo
  plano del agua: su reflejo son los brillos del agua, que se ensanchan con él.
  Los colores son `[r, g, b]`. `"enabled": false` lo desactiva. Se admiten comentarios `//` al leer (al guardar
  desde el juego se pierden); una clave desconocida o un valor mal escrito se rechaza con la línea
  y columna del error en la consola.
- El formato anterior (`timecyc.dat`, una línea de 38 números por franja) se migra solo: si no hay
  `.json`, se lee el `.dat` y se escribe el `.json` a su lado. Un `.json` que ya existe nunca se
  sobrescribe al arrancar.
- Si no existe, el juego genera 24 franjas (una por hora) con los valores del cielo físico, que se
  ven igual que antes. Se edita y se guarda en el juego con el menú de depuración.

### Menú de depuración (Ctrl+M)
`engine/tools/DebugMenu`. Mientras está abierto el juego no recibe teclado ni ratón.
- **Teclas**: flechas arriba/abajo eligen la fila; izquierda/derecha cambian el valor (mantener
  repite; Mayús ×10, Alt ×0,1); Intro o Espacio ejecutan acciones y alternan sí/no; RePág/AvPág
  (o Tab) cambian de página; **Ctrl+S guarda todo**; Ctrl+M o Esc cierran.
- **Efectos**: modo de bloom, filtro PS2 (cantidad, tinte, desplazamiento), bloom moderno y
  clásico, trails (persistencia y tinte), exposición, contraste, saturación, brillo, gamma,
  gradación fría, viñeta, grano, aberración cromática, nitidez y FXAA.
- **Luz y MatFX**: sol ×, ambiente ×, color del ambiente, oclusión, densidad de niebla y las
  escalas globales de MatFX (reflejo, relieve, doble pasada: `render.matfx_env/bump/dual`) y el
  borde suave del follaje (`render.foliage_soft_edge`).
- **Timecyc**: elegir la franja (el reloj se para en su hora, así se ve exactamente esa fila),
  cambiar su hora, añadir una franja en la hora del juego, borrarla, copiar la anterior o
  restaurarla desde el cielo físico, y editar todos sus colores, también los del agua (con una acción
  para copiar el agua de una franja a todas y otra para volver a la de fábrica). Cada color tiene una fila de
  intensidad (escala los tres canales) y una por canal. Al cerrar el menú el reloj vuelve a correr.
- **Guardar**: los efectos se escriben en el `engine.ini` cargado cambiando solo esas claves (los
  comentarios y el resto del archivo se respetan); el timecyc, en `assets/timecyc.json`. Ambos se
  copian también al árbol de fuentes (`engine.ini` y `assets/timecyc.json` de la raíz), porque CMake
  vuelve a copiar esos archivos a `build/bin` al configurar y pisaría lo guardado.
  Ojo: las claves guardadas en `engine.ini` mandan sobre lo que fija el estilo (`applyLook`).
- "Descartar cambios" recarga el archivo correspondiente.

## Post-procesado
- Bloom **moderno**: cadena de 6 mips, downsample de 13 muestras con media de Karis, upsample con filtro tienda.
- Bloom **clásico**: umbral de brillo a ¼ de resolución + desenfoque gaussiano separable.
- Blur gaussiano y Kawase, profundidad de campo.
- **Sin HDR ni tonemapper**, como en PS2: la escena se pinta en `R8G8B8A8_SRGB` (`caps.hdrFormat`, el
  nombre se queda por historia) y cada shader de escena escribe `toSceneTarget(c)` = color × exposición
  de la hora (`frame.skyHorizon.w`), así que lo que pasa de blanco se corta al escribir, en 8 bits.
  El post no tiene exposición ni curva: solo satura. `displayToScene` deshace la exposición para los
  colores que se eligen en pantalla (cielo pintado). La exposición del timecyc está ajustada para eso
  (mediodía 0,074).
- **Gradación de ICO** (`post.bloom = 4`, la de "Sexta generación"). Sale de estudiar el ejecutable
  de ICO (PS2) y sus ajustes por escenario; no hay código suyo:
  - **difusión**: la imagen se mezcla con una copia desenfocada y tintada (`post.ico_diffusion` =
    40/128, `post.ico_tint_r/g/b` = 139/136/132 ÷ 128), el "Post Effect 1" de sus escenarios de
    exterior;
  - **ganancia por canal** (`post.ico_gain_r/g/b` = 149/149/140 ÷ 128, su "HighLight Color"): la
    imagen se vuelve a dibujar multiplicada por ese color y se recorta en blanco;
  - su realimentación del fotograma anterior (Feedback 2, 64/128) son los trails a 0,25;
  - no toca saturación ni gamma: ICO no lo hace. Menú Ctrl+M › Efectos › ICO.
- Gamma, contraste, saturación y brillo.
- **YCbCr**: matrices BT.601/709/2020, ganancia/offset de luma, ganancia de croma, desplazamientos Cb/Cr,
  rango limitado (16–235) y submuestreo de croma 4:2:0.
- Viñeta, aberración cromática, grano, posterizado, dithering Bayer, contornos por profundidad, FXAA, nitidez.
- **Filtro de color PS2 / "bloom VC"** (`post.bloom = 3`, por defecto en "Sexta generación"; F3
  lo alterna con los otros bloom). Imita el resplandor de los sandbox de PS2 de 2002, sin copiar
  su código: se leyó reVC solo como referencia.
  - No hay umbral ni desenfoque gaussiano. La imagen, ya en color de pantalla, se suma a sí misma
    tintada con un color frío y desplazada en diagonal medio píxel cada vez, hasta 2 píxeles de una
    imagen de 448 líneas.
  - La suma se hace dos veces, saturando hacia blanco entre una y otra, como un blend aditivo de 8
    bits repetido. La penumbra toma el tinte, las luces se queman y "chorrean" hacia abajo a la
    derecha. La saturación tiene hombro (`softSat`: igual hasta 0,75 y luego se acerca a 1 sin
    cortar). Con el corte duro, un cielo rojizo con el filtro fuerte del amanecer se volvía un plano
    rojo puro que aparecía y desaparecía según cuánto cielo entraba en pantalla.
  - Claves: `post.vc_glow` (cantidad, 0,12), `post.vc_tint_r/g/b` y `post.vc_offset` (píxeles).
    El timecyc puede variar el tinte y la cantidad según la hora.
- **Trails** (`post.trails`, por defecto en "Sexta generación"; tecla Y). Es la realimentación de
  la imagen anterior, el "motion blur" de la época, en dos pasadas:
  - `trailsMain` (`shaders/post.slang`) guarda una **historia**: la media exponencial de la imagen en el tiempo
    (una copia en su sitio y otra desplazada en diagonal). El peso se da por frame de 30 Hz
    (`persistencia ^ (dt · 30)`), así decae igual por segundo a 30, 144 o 400 FPS.
  - La historia va en RGBA16F y en ping-pong. En 8 bits, con muchos FPS la corrección de cada frame
    era menor que un nivel y la estela se quedaba pegada (fantasma que no se borraba).
  - La historia se lee **reproyectada**: cada píxel se lleva, con su profundidad y el movimiento de
    la cámara, a donde estaba en el frame anterior (`Renderer::updateFrameData`, matriz en doble
    precisión). Girar o mover la cámara ya no arrastra el paisaje; dejan estela lo que se mueve y
    las luces. `post.trails_reproject` (1) baja hasta 0 para volver al emborronado de cámara de la
    época. Un salto de más de 50 m reinicia la estela.
  - `trailsCompositeMain` (`shaders/post.slang`) suma la estela, que es la diferencia entre historia e imagen,
    tintada **una sola vez**. Las claras se imponen y las oscuras velan a medias.
  - Antes, el tinte se aplicaba dentro de la realimentación y se acumulaba cada frame: con el tinte
    naranja el rojo de una imagen quieta subía ×1,02 a 30 FPS, ×1,18 a 200 y ×1,40 a 369 FPS. El
    color cambiaba con los FPS y con la escala de render. Ahora una imagen quieta sale idéntica.
  - Claves: `post.trail_persistence` (0,22), `post.trail_tint_r/g/b` y `post.trails_reproject`
    (menú Ctrl+M › Efectos › Trails › "Seguir a la cámara").
- **Gradación lúgubre y fría** (`moodGrade` en `shaders/composite.slang`), activa en "PS2 clásico"
  (en "Sexta generación" `post.mood` = 0: manda la gradación de ICO). Toma el aire apagado de ICO / Shadow of the Colossus, pero
  hacia el frío:
  - la penumbra pierde color, y los colores muy vivos (cielo cobalto, verde lima) se comprimen
    más que los ya apagados;
  - *split toning*: sombras azul pizarra, medios tonos gris acero y luces blanco frío;
  - gamma de medios tonos de 1,2, que oscurece sin hundir las luces;
  - negros levantados hacia un gris azulado lechoso y luces algo comprimidas.
  - A eso se suman menos exposición, tinte Cb/Cr frío (antes era cálido), viñeta más fuerte y
    algo de grano.
  - Claves en `engine.ini`: `post.mood` (0-1), `post.mood_cool`, `post.mood_fade`,
    `post.mood_gamma` y `post.mood_desat`.

## Agua (la del estanque del molino de ICO)
`shaders/water.slang` repite la cuenta con la que ICO pinta el estanque del molino; las olas las calcula
Box3D (`engine/physics/WaterSim`). Vale para toda el agua: mar, lagos, ríos, fosos y estanques.

**Dibujo.** Dos pasadas de la misma malla, en celdas de 0,5 m, mezcladas en el espacio de la pantalla (gamma):
1. Lo que hay debajo: la escena ya dibujada sin el agua, copiada a media resolución (`m_refrColor`),
   desplazada en cada vértice por la altura de la ola (altura × 0,3 / profundidad de vista) y
   multiplicada por un tinte.
2. El reflejo: la escena reflejada a media resolución y con un 0,8 de zoom, desplazada según la normal de la
   ola y sumada a la mitad.

- Los desvíos se calculan en las esquinas de cada triángulo y se interpolan en recta: por eso lo reflejado
  se quiebra en zigzag en vez de ondularse.
- El fondo del estanque de ICO es casi negro. Aquí el suelo mojado se oscurece y se funde con la hondura
  hacia el color del agua honda; un cuerpo sumergido conserva su color (`refractDepth` distingue uno de otro).
- El reflejo lleva las nubes pintadas (`clouds.slang`) y las volumétricas: tras la pasada del reflejo, la
  misma nube (misma red de luz y viento, preparada una vez por fotograma en `VolumetricClouds::prepare`) se
  marcha desde la cámara reflejada, bajo el plano del agua, a un cuarto de la resolución del reflejo, y se funde
  sobre su imagen con su profundidad (`recordReflection`). Cuesta unos 0,2 ms.
- **Colores**: los tres (agua honda, tinte de lo sumergido y del reflejo) salen del timecyc, por franja
  horaria. De fábrica son los de ICO.
- **Reflejo plano**: `Renderer::chooseReflectionPlane` elige el agua más cercana al jugador (hasta 40 m); si
  no la hay, la más cercana por debajo de la cámara o el mar. Solo hay un plano por fotograma: el agua a
  otro nivel refleja el cielo. La matriz de espejo va delante de `viewProj` en un FrameUBO propio
  (`reflectInfo.x` = 1), lo de debajo del agua se recorta con `SV_ClipDistance` y el viewport va sin
  invertir, así sirven los mismos pipelines. `render.water_reflections = 0` lo quita y
  `render.water_reflection_scale` cambia su resolución.
- **Efectos** (`water_fx.slang`, sprites que suman luz): abanicos de arcos de las brazadas, corona y
  penacho de las caídas y gotas.

**Oleaje con Box3D** (`WaterSim`). El agua son columnas: cuerpos dinámicos que solo pueden subir y bajar,
unidos a sus vecinas por fuerzas. Hay dos rejillas de 64 × 64, cada una en su propio mundo de Box3D, que
siguen al jugador:
- **Cercana** (0,5 m por columna, 32 m de lado): el temblor continuo de ICO y las ondas de lo que se mueve
  en el agua. `push` la empuja con cada parte del cuerpo (el juego la llama desde `Samurai::stirWater`), `impact` es el golpe de una
  caída y `floatBox` hace flotar las cajas y las empuja de vuelta.
- **Mar de fondo** (4 m por columna, 256 m de lado): tres trenes de olas (58, 34 y 23 m) que empuja el
  viento; en lo somero el fondo los apaga. Va a la mitad de pasos, interpolado.
- El medio está ajustado para que las ondas de una caída se parezcan a las de ICO en amplitud (±30 %) y
  velocidad del frente (1,8 m/s). ICO las saca de una fórmula; aquí salen de la física, así que rebotan en
  las orillas y se cruzan.
- El personaje y las cajas suben y bajan con la superficie (`WaterSim::offset`).
- **Física solo cerca**: las columnas a más de `physics.water_radius` (12 m) del jugador en la rejilla
  cercana, o de `physics.water_swell_radius` (80 m) en el mar de fondo, y las de tierra, se desactivan en
  Box3D (`WaterSim::updateSim`) y siguen solas el temblor de ICO o la ola de mar abierto (apagada en lo
  somero), sin ondas ni rebotes. Un margen amortiguado dentro del radio se come las ondas que llegan al
  borde, y la columna que entra en el radio arranca con el movimiento que llevaba: no se ve el corte. Con
  el jugador en el mar quedan con física unas 2200 de 4650 columnas con agua y el paso baja de 0,8 a 0,5 ms.
- **El sol reflejado** (`sunReflection` en `water.slang`): su forma es la del sol. En agua lisa (con el mar de
  fondo) la imagen del sol y de un círculo del cielo alrededor de él es redonda, como en un espejo, y ese círculo
  (`GLINT_RADIUS`, 0,2 rad) es el contorno del reflejo. Las ondas solo desvían el rayo reflejado dentro de él
  (`GLINT_SPREAD`), igual en todas direcciones, y deciden qué trozos dan en el sol: el dibujo de dentro, no la
  forma. Ese dibujo sale de las normales del agua: las pendientes de las esquinas de la rejilla de 0,5 m, leídas
  en suave en un punto que un ruido arrastra hasta ~1 m (`glintGridSlope`, sin filas ni rombos) y sumadas a su
  copia girada 90° (el temblor se inclina más hacia un lado: sin eso el reflejo salía curvado, como un plátano,
  mirando desde arriba). De lejos, donde una celda ya no cabe en un píxel, el mismo dibujo se lee a más escala
  (dos potencias de 2 fundidas, cada celda mide al menos `GLINT_MIN_PX` píxeles) y sigue hecho de trozos hasta el
  horizonte. La malla, la normal y el reflejo del agua no cambian. Alrededor queda un resplandor suave y redondo.
  No hay sol donde no llega: la sombra horneada (montes, edificios) y las manchas de los personajes lo apagan,
  igual que el cielo cubierto. Su luz pasa de blanco a propósito para que la recoja el
  **destello** del post (`post.glare`, `glare_intensity` 0,08, `glare_threshold` 0,97: solo lo que ya satura, no el agua clara;
  un solo desenfoque corto, para que el halo quede pegado al brillo; y el filtro PS2 no corre lo quemado a los
  píxeles de al lado, así el reflejo no se funde en una mancha con el agua clara): con el filtro PS2 o la
  imagen de ICO, lo que llega a blanco se toma a 1/4 de resolución (el píxel más claro de cada bloque de
  4 × 4, así un brillo de un píxel no se pierde), se desenfoca y se suma a la imagen antes del filtro, que
  lo tinta y lo extiende, y de ahí entra en los trails. Los bloom clásico y moderno ya lo hacen con su umbral.
- Coste (RX 6600, 1600×900): 0,7 ms de CPU por paso de física (60 por segundo) en un foso y
  1,1 ms en el mar (sin el radio); en la GPU, 0,2–0,5 ms el agua y 0,2–0,8 ms el reflejo. `HZ_GPU_PROF=1` lo escribe en el log
  ("CPU agua").

- **Bajo el agua**: el motor mira cada fotograma si la cámara está por debajo de la superficie
  (`WaterSim::surfaceAt` → `Renderer::setCameraWaterSurface`, `frame.underwater`). Mide la superficie tal como se
  dibuja: la ola interpolada como en la GPU, los triángulos de la malla cercana y el mar de fondo suavizado como
  `wsSwell`. Con otra cuenta, a ras de la superficie, el efecto y la imagen no coincidían y parpadeaba. Entonces
  todo se ve a través del agua. Está montado en la niebla (`applyUnderwater` en `common.slang`, la usan el
  terreno, los modelos, el cielo, las nubes y el agua):
  - Lo sumergido se tiñe con `waterTint`.
  - Con la distancia se cierra hacia el tono del agua tal como se ve desde arriba en el timecyc: lo hondo
    (`waterDeep`) por `waterTint` más el cielo por `waterReflect`. Es más claro hacia la superficie y más oscuro
    cuanto más honda va la cámara (`kUnderwaterDensity` 0,14/m: ~7 m claros, casi nada a 20 m).
  - Solo cuenta el tramo del rayo por debajo de la superficie: lo de arriba se cierra hasta ella.
  - La superficie vista desde abajo (`water.slang`) es la ventana de Snell: en un cono de ~48,6° alrededor de la
    vertical se ve lo de arriba (la copia de la escena sin agua) movido por las ondas. Fuera está la reflexión
    total: la superficie es un espejo de lo que hay bajo el agua (el fondo, lo sumergido), leído de la misma copia
    en la dirección reflejada y cerrado con el agua del tramo de más. Antes era un color liso: la superficie salía
    como una banda oscura cortada en seco en el horizonte. Las mismas ondas que rompen el sol reflejado rizan el
    espejo y el filo de la ventana.
  - Las estelas, coronas y gotas (`water_fx.slang`) son de la cara de arriba: con la cámara dentro no se dibujan.
  - El agua se dibuja sin recorte por el plano cercano (depth clamp): con la cámara a milímetros de la superficie,
    el agua de delante caía dentro de los 0,1 m del plano cercano y por el hueco se veía el cielo desde abajo o el
    fondo seco desde arriba.
  - En el post (`composite.slang`) la imagen se mece con dos ondas cruzadas y flotan motas (`waterMotes`): polvo
    quieto en el agua, anclado al mundo con una deriva lenta, buscado en 8 capas desde el ojo. Unos píxeles a
    cualquier distancia, tapadas por lo que está delante, perdidas en el agua con la distancia y del color de la
    propia imagen, aclarado. Solo por debajo de la superficie: con la cámara a ras del agua, la mitad de arriba de
    la imagen es aire y ahí no hay motas.
- **Física** (`CharacterController::floatLevel` en el motor; el nado y sus límites los aplica el juego,
  en `Samurai`), con los umbrales de ICO escalados de su chico a 1,75 m:
  - desde 0,24 m de agua se está "en el agua": gotas al correr y ondas; cuanto más hondo, más lento
    (hasta la mitad con el agua por el pecho);
  - desde 1,32 m (sale por debajo de 1,26 m) no se hace pie: el personaje flota con el pecho a ras de
    agua, empujado hacia arriba y frenado por el agua (una caída se hunde y vuelve a salir). Nada a
    braza (1,15 m/s, 1,75 esprintando), sin espada, guardia, saltos ni esquivas;
  - caer al agua honda no hace daño; al caer salpica más cuanto más rápido.
  - El nivel del agua es el de lagos, ríos y parajes (`TerrainGenerator::waterLevel`) y, si no hay, el mar.
- Pruebas: `HZ_PLAYER_AT=lon,lat[,rumbo[,altura]]` pone al jugador en ese punto aunque sea agua; con altura, cae desde ahí.

## Box3D
Versión v0.1.0 en doble precisión. La física corre a 60 Hz fijos con acumulador, y las transformaciones
se interpolan para el render. El terreno se convierte en *heightfields* de 64 m a 1 m de resolución,
generados en hilos alrededor del jugador.

## Active ragdoll
Sigue la idea de [Godot-Active-Ragdolls](https://github.com/R3X-G1L6AME5H/Godot-Active-Ragdolls):
un cuerpo totalmente físico de 13 cápsulas cuyos músculos (muelles de las articulaciones esféricas de
Box3D, con `targetRotation`) persiguen una pose animada, en este caso una animación procedural de
caminar o correr. Además:
- Un torque PD mantiene erguidos la pelvis y el torso.
- Una fuerza de soporte usa un raycast hacia el suelo.
- Hay control de velocidad horizontal.
- Un parámetro de fuerza permite quedar flácido, tambalearse tras un golpe y recuperarse poco a poco.

## Limitaciones conocidas
- No se importan modelos: las mallas se generan por código (`MeshBuilder`). Las texturas se hornean
  fuera del motor y se cargan como KTX2.
- El HUD solo usa una fuente bitmap 5x7 en mayúsculas y quita los acentos.
- La luz de faroles y hogueras es solo emisiva más bloom; aún no hay luces puntuales.
- Con la ventana sin foco, Windows puede limitar la presentación a la frecuencia del monitor (~60 FPS).
- No hay resolución dinámica automática.
- Las animaciones se generan por código (poses clave). Aún no se importan clips ni hay retargeting.
- El skinning es de dos huesos por vértice: en flexiones extremas (codo cerrado, rodilla en el
  salto) la piel se estrecha un poco.
