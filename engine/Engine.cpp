#include "Engine.h"
#include "core/Timer.h"
#include <SDL3/SDL_messagebox.h>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#endif

namespace hz {

static std::filesystem::path executableDir(char** argv) {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n > 0) return std::filesystem::path(buf).parent_path();
#endif
    return std::filesystem::absolute(argv[0]).parent_path();
}

// Espera precisa hasta 'target': sleep grueso + espera activa final (limitador de FPS estable)
static void preciseWaitUntil(std::chrono::steady_clock::time_point target) {
    using namespace std::chrono;
    while (true) {
        auto now = steady_clock::now();
        if (now >= target) return;
        auto remaining = target - now;
        if (remaining > milliseconds(2)) std::this_thread::sleep_for(remaining - milliseconds(1));
        else std::this_thread::yield();
    }
}

// Carga el timecyc (JSON). Un timecyc.dat del formato anterior se migra una sola vez: si su
// .json hermano no existe, se lee el .dat y se escribe el .json, que pasa a ser el que se usa y
// se guarda. Un .json que existe nunca se sobrescribe al arrancar (aunque tenga un error).
void Engine::loadTimeCycle() {
    namespace fs = std::filesystem;
    const fs::path configured(timeCyclePath);
    const bool isJson = configured.extension() == ".json";
    fs::path json = configured;
    if (!isJson) json.replace_extension(".json");
    timeCyclePath = json.string();
    std::error_code ec;
    if (fs::exists(json, ec)) {
        if (!timeCycle.load(timeCyclePath)) DebugMenu::generateTimeCycle(*this);
        return;
    }
    fs::path legacy = configured;
    if (isJson) legacy.replace_extension(".dat");
    if (timeCycle.load(legacy.string())) {
        const bool ok = timeCycle.save(timeCyclePath);
        HZ_INFO("Timecyc: %s migrado a %s (%s)", legacy.string().c_str(), timeCyclePath.c_str(), ok ? "ok" : "ERROR al escribir");
        return;
    }
    DebugMenu::generateTimeCycle(*this);
}

int Engine::run(Application& app, int argc, char** argv) {
    std::filesystem::current_path(executableDir(argv));  // shaders/ y engine.ini junto al ejecutable
#if defined(_WIN32)
    timeBeginPeriod(1);
    SetConsoleOutputCP(CP_UTF8);
#endif
    // HZ_INI: otra configuracion (pruebas y capturas sin tocar el engine.ini del jugador)
    const char* ini = std::getenv("HZ_INI");
    if (ini && *ini) iniPath = ini;
    config.load(iniPath);
    settings.load(config);
    bool validation = config.getBool("debug.validation", false);
#ifdef HZ_VALIDATION_DEFAULT
    validation = true;
#endif
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
        if (std::strcmp(argv[i], "--validation") == 0) validation = true;
        if (std::strcmp(argv[i], "--potato") == 0) settings.applyPreset(QualityPreset::Potato);
        if (std::strcmp(argv[i], "--ultra") == 0) settings.applyPreset(QualityPreset::Ultra);
    }

    JobSystem::get().init(u32(std::max(0, config.getInt("engine.worker_threads", 0))));
    // Fallo al arrancar: los hilos del JobSystem deben pararse antes de salir (un std::thread
    // activo al destruirse aborta el proceso). Fuera de las pruebas automaticas se avisa con un
    // dialogo: sin consola, el jugador no veria el registro.
    auto fail = [&](const char* msg) {
        HZ_ERROR("%s", msg);
        if (!std::getenv("HZ_NO_INPUT"))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, app.title().c_str(), msg, window.handle());
        window.destroy();
        JobSystem::get().shutdown();
#if defined(_WIN32)
        timeEndPeriod(1);
#endif
        return 1;
    };

    WindowDesc wd;
    wd.title = app.title();
    wd.width = u32(config.getInt("window.width", 1600));
    wd.height = u32(config.getInt("window.height", 900));
    wd.fullscreen = config.getBool("window.fullscreen", false);
    if (!window.create(wd)) return fail("No se pudo crear la ventana.");
    if (!std::getenv("HZ_NO_INPUT")) input.attach(window);  // capturas automaticas: sin teclado ni raton

    TerrainParams tp;
    tp.seed = u32(config.getInt("world.seed", int(tp.seed)));
    tp.mountainHeight = config.getFloat("world.mountain_height", tp.mountainHeight);
    terrain = std::make_shared<TerrainGenerator>(tp);
    {
        // Mapa del mundo horneado (tools/japan_map.py); sin el, terreno procedural infinito
        auto map = std::make_shared<WorldMap>();
        const std::string mapPath = config.getString("world.map", "assets/world/japan.hzmap");
        if (!mapPath.empty() && map->load(mapPath)) {
            terrain->setWorldMap(map);
            worldMap = map;
        }
    }

    if (!renderer.init(window, settings, terrain, validation)) {
        return fail("No se pudo inicializar Vulkan: la GPU o el driver no cumplen los requisitos del motor "
                    "(Vulkan 1.2 y las caracteristicas obligatorias). El registro indica que falta.");
    }
    physics.init(terrain);
    water.init(terrain);
    // el agua solo tiene fisica cerca del jugador (m): la ventana cercana mide 32 m y la del mar de fondo 256 m
    water.setRadii(config.getFloat("physics.water_radius", 12.0f), config.getFloat("physics.water_swell_radius", 80.0f));
    foliage.init(terrain, tp.seed);
    foliageFar.init(terrain, tp.seed ^ 0x5bd1e995u, 512.0f);
    // arboles, rocas y gigantes hacen sombra en el prelight horneado
    renderer.prelight().addProvider([this](double x0, double z0, double x1, double z1, std::vector<ShadowOccluder>& out) {
        foliage.collectOccluders(x0, z0, x1, z1, renderer.meshes(), out);
        foliageFar.collectOccluders(x0, z0, x1, z1, renderer.meshes(), out);
    });
    dayNight.timeOfDay = config.getFloat("world.start_hour", 9.5f);
    if (const char* hr = std::getenv("HZ_HOUR")) dayNight.timeOfDay = float(std::atof(hr));  // pruebas: hora de inicio
    dayNight.timeScale = config.getFloat("world.time_scale", 60.0f);
    dayNight.latitudeDeg = config.getFloat("world.latitude", 35.0f);
    // Ciclo de tiempo: assets/timecyc.json (o world.timecyc / HZ_TIMECYC); sin archivo, una franja por
    // hora con los valores del cielo fisico (se guarda desde el menu Ctrl+M)
    timeCyclePath = config.getString("world.timecyc", timeCyclePath);
    if (const char* tc = std::getenv("HZ_TIMECYC"); tc && *tc) {
        timeCyclePath = tc;
        timeCycleMirror = false;
    }
    loadTimeCycle();
    dayNight.timeCycle = &timeCycle;
    HZ_INFO("Timecyc: %zu franjas (%s)%s", timeCycle.keys.size(), timeCyclePath.c_str(), timeCycle.enabled ? "" : " desactivado");
    camera.fovY = glm::radians(settings.fovDegrees);

    app.onInit(*this);
    debugMenu.init(*this);

    Timer frameTimer, titleTimer;
    u32 frames = 0;
    auto frameStart = std::chrono::steady_clock::now();
    while (!window.shouldClose()) {
        float dt = float(frameTimer.seconds());
        frameTimer.reset();
        dt = std::min(dt, 0.1f);
        static const float s_slow = std::getenv("HZ_SLOWMO") ? float(std::atof(std::getenv("HZ_SLOWMO"))) : 1.0f;  // pruebas: camara lenta
        dt *= s_slow;
        m_time += dt;
        frameStart = std::chrono::steady_clock::now();

        input.beginFrame();
        window.pollEvents();

        // Desglose de tiempos de CPU (medias en la ventana del titulo)
        auto lap = [t0 = std::chrono::steady_clock::now()]() mutable {
            auto now = std::chrono::steady_clock::now();
            double ms = std::chrono::duration<double, std::milli>(now - t0).count();
            t0 = now;
            return ms;
        };
        debugMenu.update(*this, dt);
        app.onUpdate(*this, dt);
        dayNight.update(dt);
        m_prof[0] += lap();
        static const float kFoliageDistance[] = {0.45f, 0.65f, 0.85f, 1.0f, 1.35f};
        foliage.distanceScale = kFoliageDistance[int(settings.preset)];
        foliage.update(camera.position, &physics, physicsFocus);
        foliageFar.distanceScale = foliage.distanceScale;
        foliageFar.update(camera.position, &physics, physicsFocus);  // colisiones de los gigantes
        m_prof[1] += lap();
        physics.updateTerrainColliders(physicsFocus);
        m_prof[2] += lap();
        physics.update(dt, [&](float h) {
            app.onFixedUpdate(*this, h);
            if (settings.water) water.step(h, waterFocus);
        });
        water.frame(physics.paused ? 0.0f : dt, physics.alpha());
        renderer.setWaterData(water.gpuData());
        if (static const bool prof = std::getenv("HZ_GPU_PROF") != nullptr; prof && settings.water) {
            static double acc = 0.0, peak = 0.0, since = 0.0;
            static int n = 0;
            acc += water.stats().stepMs, peak = std::max(peak, double(water.stats().stepMs)), since += dt, ++n;
            if (since > 2.0) {
                HZ_INFO("CPU agua (Box3D): %.3f ms por paso, maximo %.3f, %u columnas con fisica de %u con agua", acc / n, peak,
                        water.stats().columns, water.stats().wetColumns);
                acc = peak = since = 0.0, n = 0;
            }
        }
        m_prof[3] += lap();
        app.onRender(*this);
        debugMenu.draw(*this);
        if (drawFoliage) {
            // con sombras prelight no hace falta dibujar nada fuera de la vista
            const float sd = settings.shadows && settings.shadowMaps ? settings.shadowDistance * 0.6f : 0.0f;
            foliage.submit(renderer, camera, sd);
            foliageFar.submit(renderer, camera, sd);
        }
        m_prof[4] += lap();

        renderer.setCameraWaterSurface(settings.water ? water.surfaceAt(camera.position.x, camera.position.z) : -1000.0f);
        const bool rendered = renderer.render(camera, dayNight.state(), m_time);
        if (renderer.screenshotDone()) window.requestClose();  // HZ_SCREENSHOT: captura y sale
        m_prof[5] += lap();
        if (!rendered) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));  // minimizada
        }

        if (settings.maxFps > 0) {
            auto target = frameStart + std::chrono::nanoseconds(i64(1e9 / double(settings.maxFps)));
            preciseWaitUntil(target);
        }

        frames++;
        m_frameMs = dt * 1000.0f;
        if (titleTimer.seconds() > 0.5) {
            m_fps = float(frames / titleTimer.seconds());
            for (int k = 0; k < 6; ++k) {
                m_profileMs[k] = float(m_prof[k] / std::max(1u, frames));
                m_prof[k] = 0.0;
            }
            frames = 0;
            titleTimer.reset();
            const RenderStats& rs = renderer.stats();
            const TerrainStats& ts = renderer.terrain().stats();
            char title[512];
            std::snprintf(title, sizeof(title),
                          "%s | %.0f FPS (%.2f ms) | CPU juego %.1f veg %.1f terr %.1f fis %.1f enc %.1f render %.1f | %ux%u | Terreno %u nodos %uk tri (%u/%u, %u pend.) | Veg. %u inst | %u draws | %02d:%02d | %s | %s",
                          app.title().c_str(), m_fps, 1000.0f / std::max(m_fps, 1.0f), m_profileMs[0], m_profileMs[1],
                          m_profileMs[2], m_profileMs[3], m_profileMs[4], m_profileMs[5], rs.internalWidth, rs.internalHeight,
                          rs.terrainNodesDrawn, rs.terrainTriangles / 1000u, ts.resident, ts.capacity, ts.pending, foliage.stats().drawnInstances + foliageFar.stats().drawnInstances, rs.drawCalls,
                          int(dayNight.timeOfDay), int(std::fmod(dayNight.timeOfDay, 1.0f) * 60.0f), toString(settings.lighting), toString(settings.preset));
            window.setTitle(title);
        }
    }

    app.onShutdown(*this);
    foliage.shutdown(&physics);
    foliageFar.shutdown(&physics);
    water.shutdown();
    physics.shutdown();
    renderer.shutdown();
    window.destroy();
    JobSystem::get().shutdown();
#if defined(_WIN32)
    timeEndPeriod(1);
#endif
    return 0;
}
} // namespace hz
