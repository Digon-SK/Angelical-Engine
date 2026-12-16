#pragma once
#include "anim/Animator.h"
#include "anim/CharacterController.h"
#include "core/Config.h"
#include "core/JobSystem.h"
#include "physics/ActiveRagdoll.h"
#include "physics/PhysicsWorld.h"
#include "physics/WaterSim.h"
#include "platform/Input.h"
#include "platform/Window.h"
#include "render/Renderer.h"
#include "render/MeshBuilder.h"
#include "tools/DebugMenu.h"
#include "world/DayNightCycle.h"
#include "world/FoliageSystem.h"
#include "world/TerrainGenerator.h"
#include <memory>
#include <string>

namespace hz {
class Engine;

// Interfaz del juego: el motor llama a estos metodos en el bucle principal
class Application {
public:
    virtual ~Application() = default;
    virtual void onInit(Engine&) {}
    virtual void onUpdate(Engine&, float dt) {}        // logica, input, camara
    virtual void onFixedUpdate(Engine&, float dt) {}   // antes de cada paso de fisica (60 Hz)
    virtual void onRender(Engine&) {}                  // encola mallas para este frame
    virtual void onShutdown(Engine&) {}
    virtual std::string title() const { return "Angelical"; }
};

class Engine : NonCopyable {
public:
    int run(Application& app, int argc, char** argv);

    Config config;
    RenderSettings settings;
    Window window;
    Input input;
    Renderer renderer;
    PhysicsWorld physics;
    WaterSim water;                   // oleaje: columnas de agua de Box3D alrededor de waterFocus
    dvec3 waterFocus{0.0};            // la rejilla de agua sigue a este punto (el jugador)
    DayNightCycle dayNight;
    TimeCycle timeCycle;              // franjas horarias editables (assets/timecyc.json)
    std::string iniPath = "engine.ini";
    std::string timeCyclePath = "assets/timecyc.json";
    bool timeCycleMirror = true;      // al guardar, copia tambien al arbol de fuentes
    DebugMenu debugMenu;              // Ctrl+M
    FoliageSystem foliage;   // vegetacion/props procedurales (el juego define las capas)
    // SLOD de vegetacion: celdas de 512 m con siluetas baratas de bosques hasta varios km
    // (empieza donde acaba la vegetacion detallada; sin colisiones)
    FoliageSystem foliageFar;
    Camera camera;
    std::shared_ptr<TerrainGenerator> terrain;
    std::shared_ptr<const WorldMap> worldMap;  // nulo si se usa terreno procedural
    std::vector<dvec3> physicsFocus;  // puntos donde mantener colision de terreno
    bool drawFoliage = true;          // depuracion: desactiva el envio de vegetacion
    std::vector<std::string> args;    // argumentos de linea de comandos (sin el ejecutable)
    bool hasArg(const std::string& a) const {
        for (const std::string& s : args)
            if (s == a) return true;
        return false;
    }

    float time() const { return m_time; }
    float fps() const { return m_fps; }
    float frameMs() const { return m_frameMs; }
    void quit() { window.requestClose(); }
    // ms de CPU por frame: 0 juego, 1 vegetacion, 2 colision de terreno, 3 fisica, 4 encolado, 5 render
    const float* profile() const { return m_profileMs; }

private:
    void loadTimeCycle();

    float m_time = 0.0f;
    float m_fps = 0.0f;
    float m_frameMs = 0.0f;
    double m_prof[6] = {};
    float m_profileMs[6] = {};
};
} // namespace hz
